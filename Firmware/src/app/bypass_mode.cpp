// バイパスモード (run_bypass_mode) の実装。LINE-IN → ADC → MCU → DAC → LINE-OUT / ヘッドフォンを 192kHz / 24bit で通す。
#include <cstdio>

#include "../board.hpp"
#include "../chips/mcp4651.hpp"
#include "../io/i2s_in.hpp"
#include "../io/i2s_out.hpp"
#include "../sound/sound.hpp"
#include "../util/overlay.hpp"
#include "boot_request.hpp"
#include "modes.hpp"

namespace app {

namespace {

constexpr std::uint32_t kRingFrames = 1024;  // I2S3 受信リング (192kHz で約 5.3ms)。2 のべき乗
constexpr std::uint32_t kRingMask = kRingFrames - 1;
// 送信の 1 面を埋めるとき、受信の書き込み位置からこのフレーム数だけ手前から読む (1 面 + 余裕 64 フレーム)。
// TX / RX は同じ BCLK / WS (TAC5212) で動くので、この差は動作中ずっと一定に保たれる
constexpr std::uint32_t kTargetFrames = io::I2sOut::kFramesPerHalf + 64;
constexpr std::uint32_t kSlackFrames = 64;  // 書き込み位置にこれ以上近づいたら読み出し位置を合わせ直す
static_assert((kRingFrames & kRingMask) == 0, "kRingFrames は 2 のべき乗");
static_assert(kTargetFrames + kSlackFrames < kRingFrames, "リングが小さすぎる");

constexpr std::uint8_t kVolumeStep = 2;           // UP / DOWN 1 回で変える音量 (%)
constexpr std::uint32_t kRepeatDelayMs = 400;     // 押し続けたとき、連続変更を始めるまでの時間 (ms)
constexpr std::uint32_t kRepeatIntervalMs = 80;   // 連続変更の間隔 (ms)
constexpr std::uint32_t kSaveDelayMs = 2000;      // 音量の操作が止まってから設定ログへ保存するまでの時間 (ms)
constexpr int kBarY = 50;                         // 音量バーの位置と高さ
constexpr int kBarHeight = 10;

// バイパスモードのオブジェクト (.arena の先頭に置く)。メンバの並び順 = 構築順
struct BypassMem {
    sound::Sound snd;
    io::I2sOut out;
    io::I2sIn in;
    alignas(4) std::int32_t ring[kRingFrames * 2] = {};  // I2S3 の DMA の書き込み先 (上下 16bit が入れ替わった形)
    std::uint32_t tail = 0;          // 次に読む受信フレーム (割り込みのフックだけが更新する)
    volatile bool resync = true;     // 次の面で読み出し位置を合わせ直す
    volatile std::uint32_t xruns = 0;  // 読み出し位置を合わせ直した回数 (開始時を除く)
};
static_assert(sizeof(BypassMem) <= util::kOverlayBytes, "BypassMem が .arena に収まらない");

// 送信の 1 面を、受信リングの kTargetFrames 手前からの 1 面分で埋める。受信していなければ無音にする。
// 引数: m = モードのオブジェクト、h = 埋める面
// 戻り値: なし
void fill_half(BypassMem &m, io::I2sOut::Half h) {
    std::int32_t *dst = m.out.buffer(h);
    if (!m.in.running()) {
        for (std::size_t i = 0; i < io::I2sOut::kSamplesPerHalf; ++i) dst[i] = 0;
        m.out.commit(h);
        return;
    }

    const std::uint32_t wpos = m.in.write_frame();
    const std::uint32_t fill = (wpos - m.tail) & kRingMask;
    if (m.resync || fill < io::I2sOut::kFramesPerHalf || fill > kRingFrames - kSlackFrames) {
        if (!m.resync) m.xruns = m.xruns + 1;
        m.resync = false;
        m.tail = (wpos - kTargetFrames) & kRingMask;
    }

    std::uint32_t t = m.tail;
    for (std::size_t i = 0; i < io::I2sOut::kFramesPerHalf; ++i, t = (t + 1) & kRingMask) {
        dst[i * 2] = m.in.sample(t, 0);
        dst[i * 2 + 1] = m.in.sample(t, 1);
    }
    m.tail = t;
    m.out.commit(h);
}

// I2S2 の DMA 割り込みのフック。空いた面を受信リングから埋める (メインループが I2C 等で止まっても途切れない)。
// 引数: arg = BypassMem へのポインタ
// 戻り値: なし
void on_i2s_half(void *arg) {
    BypassMem *m = static_cast<BypassMem *>(arg);
    for (io::I2sOut::Half h = m->out.poll(); h != io::I2sOut::Half::kNone; h = m->out.poll()) fill_half(*m, h);
}

// TAC5212 (192kHz コントローラ構成、24.576MHz から BCLK / WS を出す) に合わせて、I2S2 送信と I2S3 受信を始める。
// 引数: m = モードのオブジェクト
// 戻り値: true = 開始した、false = CODEC の初期化失敗・WS が来ないなど (無音のまま)
bool start_audio(BypassMem &m) {
    // tac5212::init() は 192kHz のコントローラ構成でパワーアップまで行う
    bool ok = m.snd.init(false);
    ok &= m.in.init(m.ring, kRingFrames);
    m.out.set_irq_hook(on_i2s_half, &m);  // start() 直後の面の通知から埋められるよう、先に登録する
    ok &= m.out.init(io::I2sRole::kSlave);
    ok = ok && m.out.start();  // TAC5212 の WS が出るまで待つ
    ok = ok && m.in.start();
    return ok;
}

// 画面を描く。
// 引数: d = 表示装置、volume = 音量 (0〜100 %)、audio_ok = 音声の経路が動いているか
// 戻り値: なし
void draw(display::Display &d, std::uint8_t volume, bool audio_ok) {
    char line[24];
    d.clear();
    d.draw_text(0, 0, "BYPASS 192kHz");
    d.draw_text(0, 16, audio_ok ? "24bit LINE IN" : "CLOCK ERROR");
    std::snprintf(line, sizeof line, "Volume %u%%", static_cast<unsigned>(volume));
    d.draw_text(0, 32, line);
    d.draw_bar(0, kBarY, static_cast<int>(display::kWidth), kBarHeight, volume, sound::kMaxVolume);
    d.flush();
}

// UP / DOWN の押下と押し続けから、音量の変化量を求める。
// 引数: buttons = ボタン (update() 済み)、now = 現在時刻 (ms)、held_since = 押し続けの開始時刻 (入出力)、
//       next_repeat = 次の連続変更の時刻 (入出力)
// 戻り値: 音量の変化量 (%、-kVolumeStep / 0 / +kVolumeStep)
int volume_delta(const io::Buttons &buttons, std::uint32_t now, std::uint32_t &held_since, std::uint32_t &next_repeat) {
    const std::uint32_t down = buttons.down() & (io::kBtnUp | io::kBtnDown);
    const std::uint32_t pressed = buttons.pressed() & (io::kBtnUp | io::kBtnDown);
    if (down != io::kBtnUp && down != io::kBtnDown) return 0;  // 離している・同時押し
    const int dir = down == io::kBtnUp ? kVolumeStep : -static_cast<int>(kVolumeStep);
    if (pressed) {
        held_since = now;
        next_repeat = now + kRepeatDelayMs;
        return dir;
    }
    if (now - held_since >= kRepeatDelayMs && static_cast<std::int32_t>(now - next_repeat) >= 0) {
        next_repeat = now + kRepeatIntervalMs;
        return dir;
    }
    return 0;
}

}  // namespace

// 電源投入時に USB も SD カードも検出されないと入る。LINE-IN → ADC (I2S3 受信) → MCU → DAC (I2S2 送信) →
// LINE-OUT / ヘッドフォンを 192kHz / 24bit 固定で通す。UP / DOWN で音量を変える。
// 起動後に USB や SD カードを抜き差ししても、モードは自動では変わらない
[[noreturn]] void run_bypass_mode(Env &env) {
    BypassMem *m = util::overlay_new<BypassMem>(0);

    env.display.clear();
    env.display.draw_text(0, 12, "BYPASS");
    env.display.draw_text(0, 28, "Starting...");
    env.display.flush();

    const bool audio_ok = start_audio(*m);
    if (!audio_ok) std::printf("bypass: audio init failed\r\n");

    std::uint8_t volume = m->snd.volume();
    std::uint8_t saved = volume;
    std::uint32_t changed_at = 0;
    std::uint32_t held_since = 0;
    std::uint32_t next_repeat = 0;
    draw(env.display, volume, audio_ok);

    while (true) {
        const std::uint32_t now = board::millis();
        env.buttons.update(now);
        if (env.buttons.long_pressed()) {
            chips::mcp4651::set_volume(chips::mcp4651::kMuteStep);
            if (volume != saved) sound::remember_volume(volume);
            reset_into(ModeId::kMenu);
        }

        const int delta = volume_delta(env.buttons, now, held_since, next_repeat);
        if (delta != 0) {
            int v = static_cast<int>(volume) + delta;
            if (v < 0) v = 0;
            if (v > sound::kMaxVolume) v = sound::kMaxVolume;
            if (v != volume) {
                volume = static_cast<std::uint8_t>(v);
                m->snd.set_volume(volume, false);
                changed_at = now;
                draw(env.display, volume, audio_ok);
            }
        }
        if (volume != saved && now - changed_at >= kSaveDelayMs) {
            sound::remember_volume(volume);
            saved = volume;
        }
        board::delay_ms(5);
    }
}

}  // namespace app

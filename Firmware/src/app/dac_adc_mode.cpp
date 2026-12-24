// DAC/ADC モード (run_dac_adc_mode) の実装。USB Audio (UAC2) で PC の再生 / 録音デバイスになる。
#include <cstdio>

#include "../board.hpp"
#include "../chips/mcp4651.hpp"
#include "../chips/tac5212.hpp"
#include "../flash_store/self_update.hpp"
#include "../io/ch32v305.hpp"
#include "../io/i2s_out.hpp"
#include "../io/usb_hs.hpp"
#include "../sound/sound.hpp"
#include "../sound/usb_capture.hpp"
#include "../sound/usb_playback.hpp"
#include "../usb/update_protocol.hpp"
#include "../usb/usb_audio.hpp"
#include "../usb/usb_device.hpp"
#include "../usb/usb_update_link.hpp"
#include "../util/overlay.hpp"
#include "boot_request.hpp"
#include "modes.hpp"
#include "usb_update_service.hpp"

namespace app {

namespace {

// USB の通知 (割り込みコンテキスト) を、再生 / 録音の橋渡しへ渡す。
// サンプルレート・音量・ミュートは I2C を使う (ブロックする) ので、要求値だけ記録してメインループで反映する
class AudioBridge final : public usb::UsbAudioListener {
public:
    // 橋渡し先を指定して作る。
    // 引数: play = 再生の橋渡し、cap = 録音の橋渡し、dev = 音量などの初期値の取得元 (いずれも呼び出し側が寿命を保証する)
    // 戻り値: なし
    AudioBridge(sound::UsbPlayback &play, sound::UsbCapture &cap, const usb::UsbAudioDevice &dev)
        : play_(play), cap_(cap), rate_(dev.sample_rate()), volume_(dev.volume_percent()), mute_(dev.muted()) {}

    // 再生の開始 / 停止を UsbPlayback へ渡す。
    // 引数: active = true で開始
    // 戻り値: なし
    void on_playback_state(bool active) override { play_.on_playback_state(active); }

    // 録音の開始で、読み出し位置を合わせ直す。
    // 引数: active = true で開始
    // 戻り値: なし
    void on_capture_state(bool active) override {
        if (active) cap_.resync();
    }

    // サンプルレートの要求を記録し、再生のフィードバック値を計算し直す。
    // 引数: hz = サンプルレート (Hz)
    // 戻り値: なし
    void on_sample_rate(std::uint32_t hz) override {
        play_.on_sample_rate(hz);
        rate_ = hz;
    }

    // 音量の要求を記録する。
    // 引数: percent = 音量 (0〜100 %)
    // 戻り値: なし
    void on_volume(std::uint8_t percent) override { volume_ = percent; }

    // ミュートの要求を記録する。
    // 引数: mute = true でミュート
    // 戻り値: なし
    void on_mute(bool mute) override { mute_ = mute; }

    // 再生データを UsbPlayback へ渡す。
    // 引数: lr = サンプル (L/R 交互)、frames = フレーム数
    // 戻り値: なし
    void on_playback_frames(const std::int32_t *lr, unsigned frames) override { play_.on_playback_frames(lr, frames); }

    // 録音データを UsbCapture から読む。
    // 引数: lr = 書き込み先、nominal = 公称のフレーム数、max_frames = 最大フレーム数
    // 戻り値: 書いたフレーム数
    unsigned on_capture_frames(std::int32_t *lr, unsigned nominal, unsigned max_frames) override {
        return cap_.read(lr, nominal, max_frames);
    }

    // ホストが要求しているサンプルレート。
    // 引数: なし
    // 戻り値: サンプルレート (Hz)
    std::uint32_t rate() const { return rate_; }

    // ホストが要求している音量。
    // 引数: なし
    // 戻り値: 音量 (0〜100 %)
    std::uint8_t volume() const { return volume_; }

    // ホストが要求しているミュート。
    // 引数: なし
    // 戻り値: true = ミュート
    bool mute() const { return mute_; }

private:
    sound::UsbPlayback &play_;
    sound::UsbCapture &cap_;
    volatile std::uint32_t rate_;
    volatile std::uint8_t volume_;
    volatile bool mute_;
};

// DAC/ADC モードのオブジェクト (.arena の先頭に置く)。メンバの並び順 = 構築順
struct DacAdcMem {
    sound::Sound snd;
    io::I2sOut out;
    sound::UsbCapture cap;
    usb::UsbAudioDevice audio;
    sound::UsbPlayback play{audio};
    AudioBridge bridge{play, cap, audio};
    usb::UsbUpdateLink link{usb::UsbAudioDevice::kItfUpdate};  // 更新ツール用 (FW / フォント / ゲーム)
    UsbUpdateService update{link};
};
static_assert(sizeof(DacAdcMem) <= util::kOverlayBytes, "DacAdcMem が .arena に収まらない");

constexpr std::uint32_t kPollMs = 50;      // VBUS と表示を確認する間隔 (ms)
constexpr unsigned kLostPolls = 3;         // 続けて検出できなかったときだけ抜かれたとみなす (約 150ms)
constexpr int kVolumeRangeDb = 90;         // USB の音量 0〜100 % が表す範囲 (-90dB〜0dB)
constexpr std::uint32_t kDbStepQ16 = 58409;  // 10^(-1/20) (1dB 下げる倍率、Q16)
constexpr std::uint32_t kResponseWaitMs = 500;  // リセット前に更新の応答を PC が受け取るまで待つ最大時間 (ms)
constexpr int kBarY = 34;                  // 更新画面の進捗バーの位置と高さ
constexpr int kBarHeight = 10;

// 表示している状態 (変わったときだけ描き直す)
struct ViewState {
    std::uint32_t rate = 0;
    unsigned play_bits = 0;
    unsigned cap_bits = 0;
    bool clock_ok = true;
    bool configured = false;
    bool updating = false;           // 更新ツールが書き込み中
    unsigned update_percent = 0;     // 書き込みの進み具合 (%)
    std::uint8_t update_status = UsbUpdateService::kStatusNone;  // 最後に終わった書き込みの状態

    // 2 つの状態が同じか。
    // 引数: o = 比べる状態
    // 戻り値: true = 全項目が同じ
    bool operator==(const ViewState &o) const {
        return rate == o.rate && play_bits == o.play_bits && cap_bits == o.cap_bits && clock_ok == o.clock_ok &&
               configured == o.configured && updating == o.updating && update_percent == o.update_percent &&
               update_status == o.update_status;
    }
};

// USB の音量 (dB を 0〜100 % に直線で割り当てた値) を、MCP4651 のワイパ値 (振幅に比例) にする。
// 引数: percent = 音量 (0〜100 %)、mute = true ならミュート
// 戻り値: ワイパ値 (chips::mcp4651::kMuteStep〜kMaxStep)
std::uint16_t usb_volume_step(std::uint8_t percent, bool mute) {
    if (mute || percent == 0) return chips::mcp4651::kMuteStep;
    if (percent > sound::kMaxVolume) percent = sound::kMaxVolume;
    const int atten_db = (sound::kMaxVolume - percent) * kVolumeRangeDb / sound::kMaxVolume;
    std::uint32_t gain_q16 = 1u << 16;
    for (int i = 0; i < atten_db; ++i) gain_q16 = (gain_q16 * kDbStepQ16) >> 16;
    return static_cast<std::uint16_t>((chips::mcp4651::kMaxStep * gain_q16 + (1u << 15)) >> 16);
}

// I2S2 の DMA 割り込みのフック。空いた面を USB 再生のリングから埋める (メインループが I2C 等で止まっても途切れない)。
// 引数: arg = DacAdcMem へのポインタ
// 戻り値: なし
void on_i2s_half(void *arg) {
    DacAdcMem *m = static_cast<DacAdcMem *>(arg);
    m->play.service(m->out);
}

// サンプルレートを切り替える (ミュート → 送受信停止 → TAC5212 のクロック再設定 → 送受信再開)。
//   44.1kHz: MCU (I2S2) がマスタで BCLK / WS を出し、TAC5212 はターゲット構成 (BCLK から PLL)
//   48 / 96 / 192kHz: TAC5212 がコントローラ構成で 24.576MHz から BCLK / WS を出し、MCU はスレーブ
// 音量はミュートのまま戻る (呼び出し側で反映する)。約 kConfigWaitMs + WS 待ちのあいだブロックする。
// 引数: m = モードのオブジェクト、hz = サンプルレート (Hz)
// 戻り値: true = 切り替えた、false = I2C の失敗や WS が来ないなど (無音になる)
bool switch_rate(DacAdcMem &m, std::uint32_t hz) {
    chips::mcp4651::set_volume(chips::mcp4651::kMuteStep);
    m.cap.stop();
    m.out.stop();

    // 先に TAC5212 の BCLK / FSYNC の向きを変えてから、MCU 側の向きを変える (出力どうしの衝突を避ける)
    bool ok = chips::tac5212::configure_clock(hz);
    m.out.set_irq_hook(on_i2s_half, &m);  // start() 直後の面の通知から埋められるよう、先に登録する
    if (chips::tac5212::is_controller_rate(hz)) {
        ok &= m.out.init(io::I2sRole::kSlave);
        ok &= chips::tac5212::power_up();
        ok &= m.out.start();  // TAC5212 の WS が出るまで待つ
    } else {
        ok &= m.out.init(io::I2sRole::kMaster, hz);
        ok &= m.out.start();
        ok &= chips::tac5212::power_up();  // BCLK が出てからパワーアップする (PLL の基準)
    }
    ok &= m.cap.start();
    return ok;
}

// 状態を表示装置へ描く。
// 引数: d = 表示装置、v = 表示する状態
// 戻り値: なし
void draw(display::Display &d, const ViewState &v) {
    char line[24];
    d.clear();
    if (v.rate % 1000 == 0) {
        std::snprintf(line, sizeof line, "DAC/ADC %lukHz", static_cast<unsigned long>(v.rate / 1000));
    } else {
        std::snprintf(line, sizeof line, "DAC/ADC %lu.%lukHz", static_cast<unsigned long>(v.rate / 1000),
                      static_cast<unsigned long>(v.rate % 1000 / 100));
    }
    d.draw_text(0, 0, line);
    if (!v.configured) {
        d.draw_text(0, 16, "Waiting for USB");
    } else {
        std::snprintf(line, sizeof line, v.play_bits ? "Play: %u-bit" : "Play: stopped", v.play_bits);
        d.draw_text(0, 16, line);
        std::snprintf(line, sizeof line, v.cap_bits ? "Rec:  %u-bit" : "Rec:  stopped", v.cap_bits);
        d.draw_text(0, 32, line);
    }
    if (!v.clock_ok) {
        d.draw_text(0, 48, "CLOCK ERROR");
    } else if (v.update_status != UsbUpdateService::kStatusNone) {
        const char *msg = v.update_status == usb::update::kStatusOk                ? "Update done"
                          : v.update_status == UsbUpdateService::kStatusAborted ? "Update aborted"
                                                                                : "Update failed";
        d.draw_text(0, 48, msg);
    }
    d.flush();
}

// 更新ツールの書き込みが始まったときの画面 (見出しと空の進捗バー) を描く。
// フォントの書き込み中は文字を描けない (グリフが消える) ので、文字はここで 1 回だけ描き、以後は draw_update_bar() で
// バーだけを描き直す。BEGIN の直後 (最初の DATA で消去する前) に呼ぶこと。
// 引数: d = 表示装置、target = 書き込み先
// 戻り値: なし
void draw_update_start(display::Display &d, flash_store::Target target) {
    const char *name = target == flash_store::Target::kFont   ? "Font"
                       : target == flash_store::Target::kGame ? "Game"
                                                              : "Firmware";
    d.clear();
    d.draw_text(0, 0, "USB UPDATE");
    d.draw_text(0, 16, name);
    d.draw_text(0, 48, "Do not unplug USB");
    d.draw_bar(0, kBarY, static_cast<int>(display::kWidth), kBarHeight, 0, 100);
    d.flush();
}

// 更新画面の進捗バーだけを描き直す (文字は描かない)。
// 引数: d = 表示装置、percent = 進み具合 (0〜100 %)
// 戻り値: なし
void draw_update_bar(display::Display &d, unsigned percent) {
    d.fill_rect(0, kBarY, static_cast<int>(display::kWidth), kBarHeight, false);
    d.draw_bar(0, kBarY, static_cast<int>(display::kWidth), kBarHeight, percent, 100);
    d.flush();
}

// 更新ツールの要求を 1 つ処理し、応答のあとにすべきこと (FW の書き換え・リセット) を行う。
// 書き込みが始まったら、フォントが消える前にその場で更新画面を描く。
// 引数: env = 共有ハードウェア (表示装置)、m = モードのオブジェクト、dev = USB デバイス (FW 書き換え前に切り離す)
// 戻り値: なし (FW の書き換えとリセットのときは戻らない)
void service_update(Env &env, DacAdcMem &m, usb::UsbDevice &dev) {
    const bool was_active = m.update.active();
    const UsbUpdateService::Action act = m.update.poll();
    if (!was_active && m.update.active()) draw_update_start(env.display, m.update.target());

    switch (act) {
    case UsbUpdateService::Action::kNone:
        return;
    case UsbUpdateService::Action::kApplyFirmware:
        m.update.wait_sent(kResponseWaitMs);
        // 書き換え中は割り込みが止まるので、音を止めて USB も切り離してから始める
        chips::mcp4651::set_volume(chips::mcp4651::kMuteStep);
        m.cap.stop();
        m.out.stop();
        dev.stop();
        env.display.clear();
        env.display.draw_text(0, 12, "Updating firmware");
        env.display.draw_text(0, 28, "Do not power off");
        env.display.flush();
        self_update::apply(m.update.firmware_size());
    case UsbUpdateService::Action::kRestartMode:
        m.update.wait_sent(kResponseWaitMs);
        reset_into(ModeId::kDacAdc);
    case UsbUpdateService::Action::kRebootPowerOn:
        m.update.wait_sent(kResponseWaitMs);
        reset_power_on();
    }
}

}  // namespace

// PC 接続の DAC/ADC モード。電源投入時に USB (VBUS) が来ていると入る。
// 実行中に USB を抜くと、モード選択へ戻る (リセット)。起動後に USB を挿しても、モードは自動では変わらない。
[[noreturn]] void run_dac_adc_mode(Env &env) {
    DacAdcMem *m = util::overlay_new<DacAdcMem>(0);
    m->audio.set_listener(&m->bridge);
    m->audio.set_update_link(&m->link);

    env.display.clear();
    env.display.draw_text(0, 12, "DAC/ADC");
    env.display.draw_text(0, 28, "Starting...");
    env.display.flush();

    // CODEC と電子ボリュームを起こしてから、ホストの初期レートで I2S を流し始める
    bool clock_ok = m->snd.init(false) && m->cap.init();
    std::uint32_t rate = m->bridge.rate();
    clock_ok = clock_ok && switch_rate(*m, rate);
    std::uint8_t volume = m->bridge.volume();
    bool mute = m->bridge.mute();
    chips::mcp4651::set_volume(usb_volume_step(volume, mute));
    if (!clock_ok) std::printf("dac_adc: audio init failed\r\n");

    usb::UsbDevice dev(io::UsbHs::instance());
    if (!dev.start(m->audio)) std::printf("dac_adc: usb start failed\r\n");

    ViewState shown;  // rate = 0 なので初回は必ず描く
    unsigned lost = 0;
    std::uint32_t last_poll = board::millis();
    while (true) {
        const std::uint32_t now = board::millis();
        env.buttons.update(now);
        if (env.buttons.long_pressed()) reset_into(ModeId::kMenu);

        // ホストの要求 (割り込みで記録された値) を反映する
        const std::uint32_t want_rate = m->bridge.rate();
        if (want_rate != rate) {
            rate = want_rate;
            clock_ok = switch_rate(*m, rate);
            chips::mcp4651::set_volume(usb_volume_step(volume, mute));
            if (!clock_ok) std::printf("dac_adc: rate %lu failed\r\n", static_cast<unsigned long>(rate));
        }
        const std::uint8_t want_volume = m->bridge.volume();
        const bool want_mute = m->bridge.mute();
        if (want_volume != volume || want_mute != mute) {
            volume = want_volume;
            mute = want_mute;
            chips::mcp4651::set_volume(usb_volume_step(volume, mute));
        }

        service_update(env, *m, dev);

        if (now - last_poll >= kPollMs) {
            last_poll = now;
            lost = io::ch32v305::vbus_present() ? 0 : lost + 1;
            if (lost >= kLostPolls) reset_into(ModeId::kMenu);

            ViewState v;
            v.rate = rate;
            v.play_bits = m->audio.playback_bits();
            v.cap_bits = m->audio.capture_bits();
            v.clock_ok = clock_ok;
            v.configured = dev.configured();
            v.updating = m->update.active();
            v.update_percent = v.updating ? m->update.percent() : 0;
            v.update_status = m->update.last_status();
            if (!(v == shown)) {
                // 更新中はバーだけ (画面の文字は service_update() が書き込み開始時に描いた)
                if (v.updating) {
                    draw_update_bar(env.display, v.update_percent);
                } else {
                    draw(env.display, v);
                }
                shown = v;
            }
        }
        board::delay_ms(1);
    }
}

}  // namespace app

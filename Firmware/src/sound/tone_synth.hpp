#pragma once

#include <cstdint>

#include "../io/i2s_out.hpp"
#include "../labo/signal_generator.hpp"

// ゲーム用の簡易シンセ (モノラル 3 声)。声ごとに波形 (正弦波 / 矩形波 / のこぎり波)・周波数・音量・長さを指定する。
// 波形の生成は測定器用の labo::SignalGenerator を声ごとに 1 つ持って (継承せず、メンバとして) 使い、
// このクラスは声の長さと 3 声の混ぜ合わせだけを受け持つ。
// I2sOut の面の通知 (DMA 割り込み) のたびに空き面を埋めるので、
// メインループが画面転送などで止まっていても音が途切れない。
// サンプルレートは TAC5212 側の設定 (kSampleRateHz) に合わせること。
namespace sound {

// 波形の種類。値はゲーム API (game/host_api.h の GAME_WAVE_*) と同じ
enum class Wave : std::uint8_t {
    kSine = 0,
    kSquare = 1,
    kSawtooth = 2,
};

// ゲーム用の簡易シンセ本体 (3 声)。声ごとに labo::SignalGenerator を 1 つ持つ。
// tone() / stop() はメインループから、on_half_done() は I2sOut の DMA 割り込みから呼ばれる。
class ToneSynth {
public:
    static constexpr unsigned kVoices = 3;  // 同時に鳴らせる声の数
    static constexpr std::uint32_t kSampleRateHz = 48000;  // サンプルレート (Hz。TAC5212 側の設定に合わせる)
    static constexpr std::uint8_t kMaxVolume = 100;     // 声ごとの音量は 0〜100 (%)
    static constexpr std::uint8_t kDefaultVolume = 20;  // 音量を省いたときの値

    // 3 声とも無音の状態で作る (右チャンネルは使わない設定にする)。
    // 引数: なし
    // 戻り値: なし
    ToneSynth();


    // フックを登録する。I2sOut は init() 済みで、start() の前でも後でもよい。
    // 引数: i2s = 出力先の I2sOut (呼び出し側が寿命を保証する)
    // 戻り値: なし
    void attach(io::I2sOut &i2s);

    // フックを解除する。attach() していなければ何もしない。
    // 引数: なし
    // 戻り値: なし
    void detach();

    // ch (0〜2) の声を、wave の波形・freq_hz・volume (0〜100、声ごとの相対音量) で ms ミリ秒鳴らす。
    // 鳴っている声に呼ぶと、その声を置き換える。freq_hz = 0 / volume = 0 / ms = 0 で止める。
    // 周波数はナイキスト (サンプルレートの半分) に丸める。範囲外の ch は無視する。
    // volume は本体の音量 (sound::Sound、電子ボリューム) とは別で、3 声すべて 100 でもあふれない
    // 引数:
    //   ch: 声の番号 (0〜kVoices-1。範囲外は何もしない)
    //   wave: 波形
    //   freq_hz: 周波数 (Hz。0 で停止)
    //   volume: 声ごとの相対音量 (0〜100 %。100 を超える値は 100 に丸める。0 で停止)
    //   ms: 鳴らす長さ (ミリ秒。0 で停止)
    // 戻り値: なし
    void tone(unsigned ch, Wave wave, std::uint32_t freq_hz, std::uint8_t volume, std::uint32_t ms);

    // 矩形波・既定の音量 (kDefaultVolume) で鳴らす (従来の呼び方)。
    // 引数: ch = 声の番号 (0〜2)、freq_hz = 周波数 (Hz。0 で停止)、ms = 鳴らす長さ (ミリ秒。0 で停止)
    // 戻り値: なし
    void tone(unsigned ch, std::uint32_t freq_hz, std::uint32_t ms) {
        tone(ch, Wave::kSquare, freq_hz, kDefaultVolume, ms);
    }

    // ch の声を止める。
    // 引数: ch = 声の番号 (0〜2。範囲外は無視)
    // 戻り値: なし
    void stop(unsigned ch) { tone(ch, Wave::kSquare, 0, 0, 0); }

    // 3 声すべてを止める。
    // 引数: なし
    // 戻り値: なし
    void stop_all();

    // ch が鳴っている (長さが残っている) か。
    // 引数: ch = 声の番号 (0〜2)
    // 戻り値: true = 鳴っている、false = 止まっている (範囲外の ch も false)
    bool playing(unsigned ch) const { return ch < kVoices && voices_[ch].remaining != 0; }

    // I2sOut のフックから呼ばれる (内部用)。
    // 割り込みコンテキストで、空き面を 3 声の合成で埋めて commit() する。
    // 引数: なし
    // 戻り値: なし
    void on_half_done();

private:
    // 1 声。generator は左チャンネルだけを計算する (右は無効)。出力は同じ値を左右に書く
    struct Voice {
        labo::SignalGenerator generator{kSampleRateHz};
        volatile std::uint32_t remaining = 0;  // 残りサンプル数 (0 は無音)。最後に書くこと
    };

    io::I2sOut *i2s_ = nullptr;  // 出力先 (未接続なら NULL)
    Voice voices_[kVoices];
};

}  // namespace sound

#pragma once

#include <cstddef>
#include <cstdint>

#include "../util/waveform.hpp"

// 測定器モード用の信号発生器。波形をサンプル列として生成するだけで、出力先 (I2S/DMA) は持たない。
// 左右のチャンネルは、波形・周波数・音量 (振幅)・デューティー比・PWM をそれぞれ別に設定できる。
// Channel を省いた設定関数は、左右に同じ値を設定する。
// 整数演算のみ (FPU 不要)。位相は 32bit アキュムレータ (2^32 = 1 周期)。
// 元仕様: USB-Sounder.mdc の「測定器モード」(矩形波・三角波・PWM、左右の位相ずらし)。
//
// スレッド: 設定関数と render() は同じ文脈 (メインループ、または I2sOut のフック) から呼ぶこと。
namespace labo {

// 波形の種類
enum class Waveform : std::uint8_t {
    kSilence,   // 無音 (0 を出す)
    kSine,
    kSquare,    // デューティー比は set_duty_permille()
    kTriangle,
    kSawtooth,  // 立ち上がりのこぎり波
    kPwm,       // 矩形波のデューティー比を周期ごとに変えながら出し続ける
    kNoise,     // ホワイトノイズ
};

// チャンネル (I2S の左右)
enum class Channel : std::uint8_t { kLeft = 0, kRight = 1 };

// PWM 波形の設定: 1 周期 (cycles 個の矩形波) の間に、デューティーを min から max へ直線的に変える
struct PwmConfig {
    std::uint16_t cycles = 10;                 // 1 周期あたりの矩形波の数 (2 以上)
    std::uint16_t min_duty_permille = 100;     // 最小デューティー比 (0.1%単位、0〜1000)
    std::uint16_t max_duty_permille = 900;     // 最大デューティー比
};

// 左右 2 チャンネルの信号発生器。設定関数・render()・next() は同じ文脈から呼ぶこと (上のスレッドの注意を参照)。
class SignalGenerator {
public:
    static constexpr std::uint32_t kDefaultSampleRate = 192000;  // 既定のサンプルレート (Hz)
    static constexpr std::int32_t kFullScale = util::waveform::kFullScale;  // 24bit の最大値

    // 初期状態は、左右とも 1kHz・正弦波・-6dBFS・デューティー 50%・右の位相オフセット 0。
    // 引数: sample_rate_hz = サンプルレート (Hz。周波数の上限 = この半分の計算に使う)
    // 戻り値: なし
    explicit SignalGenerator(std::uint32_t sample_rate_hz = kDefaultSampleRate);

    // ---- チャンネル別の設定 ----

    // 波形を変える。そのチャンネルの位相と PWM の状態は先頭に戻る。
    // 引数: ch = チャンネル、w = 波形
    // 戻り値: なし
    void set_waveform(Channel ch, Waveform w);

    // 周波数をミリヘルツ単位で設定する。ナイキスト (サンプルレートの半分) を超える値は丸める。
    // 引数: ch = チャンネル、millihertz = 周波数 (mHz)
    // 戻り値: なし
    void set_frequency_mhz(Channel ch, std::uint32_t millihertz);

    // 周波数を Hz 単位で設定する。ナイキストを超える値は丸める。
    // 引数: ch = チャンネル、hz = 周波数 (Hz。1000 倍して mHz にするので 4294967 Hz まで)
    // 戻り値: なし
    void set_frequency_hz(Channel ch, std::uint32_t hz) { set_frequency_mhz(ch, hz * 1000u); }

    // 音量 (振幅)。0〜1000 = 0〜フルスケール。
    // 引数: ch = チャンネル、permille = 振幅 (0.1% 単位、0〜1000。範囲外は 1000 に丸める)
    // 戻り値: なし
    void set_amplitude_permille(Channel ch, std::uint16_t permille);

    // 矩形波のデューティー比 (0〜1000)。
    // 引数: ch = チャンネル、permille = デューティー比 (0.1% 単位、0〜1000)
    // 戻り値: なし
    void set_duty_permille(Channel ch, std::uint16_t permille);

    // PWM 波形の設定 (cycles が 2 未満なら 2、デューティー比が 1000 を超えるなら 1000 に丸める)。
    // そのチャンネルの位相と PWM の状態は先頭に戻る。
    // 引数: ch = チャンネル、cfg = PWM の設定
    // 戻り値: なし
    void set_pwm(Channel ch, const PwmConfig &cfg);

    // チャンネルの出力を有効 / 無効にする。無効の間は 0 を出し、位相だけ進む。
    // 引数: ch = チャンネル、enabled = true で有効
    // 戻り値: なし
    void set_channel_enabled(Channel ch, bool enabled);

    // そのチャンネルの位相と PWM の状態を先頭に戻す。
    // 引数: ch = チャンネル
    // 戻り値: なし
    void reset(Channel ch);

    // ---- 左右に同じ値を設定する ----

    // 左右の波形を変える (位相は先頭に戻る)。
    // 引数: w = 波形
    // 戻り値: なし
    void set_waveform(Waveform w) {
        set_waveform(Channel::kLeft, w);
        set_waveform(Channel::kRight, w);
    }

    // 左右の周波数をミリヘルツ単位で設定する。ナイキストを超える値は丸める。
    // 引数: millihertz = 周波数 (mHz)
    // 戻り値: なし
    void set_frequency_mhz(std::uint32_t millihertz) {
        set_frequency_mhz(Channel::kLeft, millihertz);
        set_frequency_mhz(Channel::kRight, millihertz);
    }

    // 左右の周波数を Hz 単位で設定する。ナイキストを超える値は丸める。
    // 引数: hz = 周波数 (Hz。1000 倍して mHz にするので 4294967 Hz まで)
    // 戻り値: なし
    void set_frequency_hz(std::uint32_t hz) { set_frequency_mhz(hz * 1000u); }

    // 左右の音量 (振幅) を設定する。
    // 引数: permille = 振幅 (0.1% 単位、0〜1000。範囲外は 1000 に丸める)
    // 戻り値: なし
    void set_amplitude_permille(std::uint16_t permille) {
        set_amplitude_permille(Channel::kLeft, permille);
        set_amplitude_permille(Channel::kRight, permille);
    }

    // 左右の矩形波のデューティー比を設定する。
    // 引数: permille = デューティー比 (0.1% 単位、0〜1000)
    // 戻り値: なし
    void set_duty_permille(std::uint16_t permille) {
        set_duty_permille(Channel::kLeft, permille);
        set_duty_permille(Channel::kRight, permille);
    }

    // 左右の PWM 波形を設定する (位相と PWM の状態は先頭に戻る)。
    // 引数: cfg = PWM の設定
    // 戻り値: なし
    void set_pwm(const PwmConfig &cfg) {
        set_pwm(Channel::kLeft, cfg);
        set_pwm(Channel::kRight, cfg);
    }

    // 左右の位相と PWM の状態を先頭に戻す。
    // 引数: なし
    // 戻り値: なし
    void reset() {
        reset(Channel::kLeft);
        reset(Channel::kRight);
    }

    // 右チャンネルの位相を左に対してずらす (度、0〜359)。同じ周波数のときに位相差になる。
    // 引数: degrees = 位相差 (度。360 以上は 360 の剰余)
    // 戻り値: なし
    void set_phase_offset_deg(std::uint16_t degrees);

    // L/R 交互の frames 組を生成する。1 サンプルは 24bit を 32bit の上位に左詰め (TAC5212 の WLEN=32 向け)。
    // 引数: out = 書き込み先 (出力。frames * 2 個の int32_t)、frames = 生成するフレーム数 (L/R 1 組 = 1 フレーム)
    // 戻り値: なし
    void render(std::int32_t *out, std::size_t frames);

    // 1 チャンネルの次の 1 サンプルを返して、そのチャンネルの位相を進める (形式は render() と同じ)。
    // 別のシンセがチャンネルごとの出力を自分で混ぜるときに使う。render() と混ぜて呼ぶと位相が二重に進む。
    // 引数: ch = チャンネル
    // 戻り値: サンプル値 (24bit を上位 32bit に左詰め。無効なチャンネルは 0)
    std::int32_t next(Channel ch);

private:
    // 1 チャンネルぶんの状態
    struct ChannelState {
        Waveform waveform = Waveform::kSine;
        bool enabled = true;
        std::uint32_t phase_inc = 0;  // 1 サンプルあたりの位相の増分 (2^32 = 1 周期)
        std::uint32_t amplitude_q15 = 32768 / 2;  // 既定は -6dBFS
        std::uint32_t duty_threshold = 0x80000000u;  // 矩形波のしきい値 (位相がこれ未満の間が +。既定は 50%)
        PwmConfig pwm;
        std::uint32_t phase = 0;       // 現在の位相 (右チャンネルのオフセットは含まない)
        std::uint32_t prev_phase = 0;  // 周期の折り返し検出用 (オフセット込みの位相)
        std::uint32_t pwm_cycle = 0;      // PWM の矩形波の通し番号 (周期の折り返しごとに増える)
        std::uint32_t pwm_threshold = 0;  // PWM の現在のデューティーに対するしきい値
        std::uint32_t noise_state = 0;    // ノイズ (xorshift32) の状態
    };

    // チャンネルの位相オフセット (右だけ phase_offset_)。
    // 引数: ch = チャンネル
    // 戻り値: 位相に足す値 (2^32 = 1 周期)
    std::uint32_t offset_of(Channel ch) const { return ch == Channel::kRight ? phase_offset_ : 0; }

    // 現在の位相で 1 サンプルを計算する (位相は進めない。PWM / ノイズの状態は進む)。
    // 引数: ch = チャンネル
    // 戻り値: サンプル値 (24bit 符号付き。振幅を掛けた値。無効なチャンネルは 0)
    std::int32_t sample(Channel ch);

    // PWM の現在の周期番号から、矩形波のしきい値を更新する。
    // 引数: s = 更新するチャンネルの状態 (出力)
    // 戻り値: なし
    void update_pwm_duty(ChannelState &s);

    std::uint32_t sample_rate_;  // サンプルレート (Hz)
    std::uint32_t max_mhz_;      // 設定できる周波数の上限 (mHz。サンプルレートの半分)
    std::uint32_t phase_offset_ = 0;  // 右チャンネルの位相に足す
    ChannelState ch_[2];
};

}  // namespace labo

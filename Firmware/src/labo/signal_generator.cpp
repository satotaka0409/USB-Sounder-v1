// SignalGenerator の実装 (位相アキュムレータによる波形の生成、PWM のデューティー更新、ノイズ)。

#include "signal_generator.hpp"

namespace labo {
namespace {

constexpr std::uint32_t kNoiseSeed[2] = {0x12345678u, 0x9E3779B9u};  // 左右で別の系列にする

}  // namespace

SignalGenerator::SignalGenerator(std::uint32_t sample_rate_hz)
    : sample_rate_(sample_rate_hz), max_mhz_(sample_rate_hz / 2 * 1000) {
    set_frequency_hz(1000);
    reset();
}

void SignalGenerator::set_waveform(Channel ch, Waveform w) {
    ch_[static_cast<unsigned>(ch)].waveform = w;
    reset(ch);
}

void SignalGenerator::set_frequency_mhz(Channel ch, std::uint32_t millihertz) {
    if (millihertz > max_mhz_) millihertz = max_mhz_;
    ch_[static_cast<unsigned>(ch)].phase_inc = static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(millihertz) << 32) / (static_cast<std::uint64_t>(sample_rate_) * 1000));
}

void SignalGenerator::set_amplitude_permille(Channel ch, std::uint16_t permille) {
    if (permille > 1000) permille = 1000;
    ch_[static_cast<unsigned>(ch)].amplitude_q15 = static_cast<std::uint32_t>(permille) * 32768 / 1000;
}

void SignalGenerator::set_duty_permille(Channel ch, std::uint16_t permille) {
    ch_[static_cast<unsigned>(ch)].duty_threshold = util::waveform::duty_threshold(permille);
}

void SignalGenerator::set_pwm(Channel ch, const PwmConfig &cfg) {
    ChannelState &s = ch_[static_cast<unsigned>(ch)];
    s.pwm = cfg;
    if (s.pwm.cycles < 2) s.pwm.cycles = 2;
    if (s.pwm.min_duty_permille > 1000) s.pwm.min_duty_permille = 1000;
    if (s.pwm.max_duty_permille > 1000) s.pwm.max_duty_permille = 1000;
    reset(ch);
}

void SignalGenerator::set_phase_offset_deg(std::uint16_t degrees) {
    phase_offset_ = static_cast<std::uint32_t>((static_cast<std::uint64_t>(degrees % 360) << 32) / 360);
}

void SignalGenerator::set_channel_enabled(Channel ch, bool enabled) {
    ch_[static_cast<unsigned>(ch)].enabled = enabled;
}

void SignalGenerator::reset(Channel ch) {
    const unsigned c = static_cast<unsigned>(ch);
    ChannelState &s = ch_[c];
    s.phase = 0;
    s.prev_phase = offset_of(ch);
    s.pwm_cycle = 0;
    s.noise_state = kNoiseSeed[c];
    update_pwm_duty(s);
}

// PWM の現在の周期番号から、そのチャンネルの矩形波のデューティーを更新する
void SignalGenerator::update_pwm_duty(ChannelState &s) {
    const std::uint32_t idx = s.pwm_cycle % s.pwm.cycles;
    const std::int32_t span = static_cast<std::int32_t>(s.pwm.max_duty_permille) - s.pwm.min_duty_permille;
    const std::int32_t duty = s.pwm.min_duty_permille + span * static_cast<std::int32_t>(idx) / (s.pwm.cycles - 1);
    s.pwm_threshold = util::waveform::duty_threshold(static_cast<std::uint32_t>(duty < 0 ? 0 : duty));
}

std::int32_t SignalGenerator::sample(Channel ch) {
    ChannelState &s = ch_[static_cast<unsigned>(ch)];
    if (!s.enabled) return 0;
    const std::uint32_t p = s.phase + offset_of(ch);
    std::int32_t v = 0;

    switch (s.waveform) {
    case Waveform::kSilence:
        return 0;
    case Waveform::kSine:
        v = util::waveform::sine(p);
        break;
    case Waveform::kSquare:
        v = util::waveform::square(p, s.duty_threshold);
        break;
    case Waveform::kTriangle:
        v = util::waveform::triangle(p);
        break;
    case Waveform::kSawtooth:
        v = util::waveform::sawtooth(p);
        break;
    case Waveform::kPwm:
        if (p < s.prev_phase) {  // 位相が折り返したら次の矩形波へ
            ++s.pwm_cycle;
            update_pwm_duty(s);
        }
        s.prev_phase = p;
        v = util::waveform::square(p, s.pwm_threshold);
        break;
    case Waveform::kNoise:
        // xorshift32。上位 24bit を符号付きで使う
        s.noise_state ^= s.noise_state << 13;
        s.noise_state ^= s.noise_state >> 17;
        s.noise_state ^= s.noise_state << 5;
        v = static_cast<std::int32_t>(s.noise_state) >> 8;
        break;
    }
    return static_cast<std::int32_t>((static_cast<std::int64_t>(v) * s.amplitude_q15) >> 15);
}

std::int32_t SignalGenerator::next(Channel ch) {
    ChannelState &s = ch_[static_cast<unsigned>(ch)];
    const std::int32_t v = sample(ch) * 256;  // 24bit を上位 32bit へ左詰め
    s.phase += s.phase_inc;
    return v;
}

void SignalGenerator::render(std::int32_t *out, std::size_t frames) {
    for (std::size_t i = 0; i < frames; ++i) {
        out[2 * i] = next(Channel::kLeft);
        out[2 * i + 1] = next(Channel::kRight);
    }
}

}  // namespace labo

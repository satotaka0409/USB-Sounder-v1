// ToneSynth の実装 (声の設定と、I2sOut の空き面への 3 声の合成)。

#include "tone_synth.hpp"

#include <cstddef>

namespace sound {

namespace {

// ゲーム API の波形を、SignalGenerator の波形へ変換する。
// 引数: wave = 波形
// 戻り値: 対応する labo::Waveform (未知の値は kSquare)
labo::Waveform to_waveform(Wave wave) {
    switch (wave) {
    case Wave::kSine:
        return labo::Waveform::kSine;
    case Wave::kSawtooth:
        return labo::Waveform::kSawtooth;
    default:
        return labo::Waveform::kSquare;
    }
}

// 声ごとの音量 (0〜100) を SignalGenerator の振幅 (0〜1000) にする。
// 3 声を足してもあふれないよう、100 でもフルスケールの 1/3 (333) までにする。
// 引数: volume = 声ごとの音量 (0〜100 %)
// 戻り値: 振幅 (0.1% 単位。0〜333)
constexpr std::uint16_t amplitude_permille(std::uint8_t volume) {
    return static_cast<std::uint16_t>(volume * 10 / ToneSynth::kVoices);
}

// I2sOut の割り込みフック (割り込みコンテキスト)。ToneSynth::on_half_done() を呼ぶ。
// 引数: self = ToneSynth へのポインタ (attach() で登録したもの)
// 戻り値: なし
void hook(void *self) { static_cast<ToneSynth *>(self)->on_half_done(); }

}  // namespace

ToneSynth::ToneSynth() {
    for (Voice &v : voices_) {
        v.generator.set_channel_enabled(labo::Channel::kRight, false);  // 右は使わない (左の値を右へも書く)
        v.generator.set_waveform(labo::Channel::kLeft, labo::Waveform::kSilence);
    }
}

void ToneSynth::attach(io::I2sOut &i2s) {
    i2s_ = &i2s;
    i2s.set_irq_hook(hook, this);
}

void ToneSynth::detach() {
    if (i2s_) i2s_->set_irq_hook(nullptr, nullptr);
    i2s_ = nullptr;
}

void ToneSynth::tone(unsigned ch, Wave wave, std::uint32_t freq_hz, std::uint8_t volume, std::uint32_t ms) {
    if (ch >= kVoices) return;
    Voice &v = voices_[ch];
    v.remaining = 0;  // 書き換え中は割り込みから見えないよう、先に止める
    if (freq_hz == 0 || volume == 0 || ms == 0) return;

    if (volume > kMaxVolume) volume = kMaxVolume;
    constexpr std::uint32_t kMaxMs = UINT32_MAX / (kSampleRateHz / 1000);
    if (ms > kMaxMs) ms = kMaxMs;

    // 波形を設定すると位相が先頭に戻る。周波数はナイキストに丸められる
    v.generator.set_waveform(labo::Channel::kLeft, to_waveform(wave));
    v.generator.set_frequency_hz(labo::Channel::kLeft, freq_hz);
    v.generator.set_amplitude_permille(labo::Channel::kLeft, amplitude_permille(volume));
    asm volatile("" ::: "memory");  // remaining を最後に書く (これで声が有効になる)
    v.remaining = ms * (kSampleRateHz / 1000);
}

void ToneSynth::stop_all() {
    for (unsigned ch = 0; ch < kVoices; ++ch) stop(ch);
}

void ToneSynth::on_half_done() {
    if (!i2s_) return;
    const io::I2sOut::Half h = i2s_->poll();
    if (h == io::I2sOut::Half::kNone) return;

    std::int32_t *out = i2s_->buffer(h);
    for (std::size_t i = 0; i < io::I2sOut::kFramesPerHalf; ++i) {
        // 左チャンネルを 1 回だけ計算して、同じ値を左右に書く (左右は同じ音量・同じ波形)
        std::int32_t mono = 0;
        for (Voice &v : voices_) {
            if (v.remaining == 0) continue;
            mono += v.generator.next(labo::Channel::kLeft);
            v.remaining = v.remaining - 1;
        }
        out[2 * i] = mono;
        out[2 * i + 1] = mono;
    }
    i2s_->commit(h);
}

}  // namespace sound

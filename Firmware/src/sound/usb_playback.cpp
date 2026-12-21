// UsbPlayback の実装 (USB 受信データのリングバッファへの格納、フィードバック値の更新、I2S 面への払い出し)。

#include "usb_playback.hpp"

namespace sound {

namespace {

constexpr std::uint32_t kMask = UsbPlayback::kRingFrames - 1;  // リングの添字マスク (kRingFrames は 2 のべき乗)
constexpr std::int32_t kFeedbackGainQ16 = 64;      // 充填量の誤差 1 フレームあたりの補正量 (Q16.16 のサンプル数)
constexpr std::int32_t kFeedbackLimitQ16 = 1 << 14;  // 補正の上限 (公称値の ±0.25 サンプル)
constexpr unsigned kAvgShift = 10;                 // 移動平均の時定数 = 2^10 マイクロフレーム (約 128ms)

// コンパイラの並べ替えを防ぐバリア (割り込みと共有するリングの、データ書き込みと head_ / tail_ の更新の順序用)。
// 引数: なし
// 戻り値: なし
inline void barrier() { asm volatile("" ::: "memory"); }

}  // namespace

UsbPlayback::UsbPlayback(usb::UsbAudioDevice &device) : device_(device) {
    on_sample_rate(device.sample_rate());
}

void UsbPlayback::on_playback_state(bool active) {
    if (active) {
        flush_ = true;
        fill_avg_q8_ = static_cast<std::int32_t>(kTargetFrames << 8);
        device_.set_feedback(nominal_);
    }
}

void UsbPlayback::on_sample_rate(std::uint32_t hz) {
    nominal_ = static_cast<std::uint32_t>((static_cast<std::uint64_t>(hz) << 16) / usb::UsbAudioDevice::kUframesPerSec);
    flush_ = true;
    device_.set_feedback(nominal_);
}

void UsbPlayback::update_feedback(std::uint32_t fill) {
    const std::int32_t cur_q8 = static_cast<std::int32_t>(fill << 8);
    fill_avg_q8_ += (cur_q8 - fill_avg_q8_) >> kAvgShift;

    // 目標より多ければ負、少なければ正の補正 (単位: フレーム)
    const std::int32_t err_frames = (static_cast<std::int32_t>(kTargetFrames << 8) - fill_avg_q8_) >> 8;
    std::int32_t adj = err_frames * kFeedbackGainQ16;
    if (adj > kFeedbackLimitQ16) adj = kFeedbackLimitQ16;
    if (adj < -kFeedbackLimitQ16) adj = -kFeedbackLimitQ16;
    device_.set_feedback(static_cast<std::uint32_t>(static_cast<std::int32_t>(nominal_) + adj));
}

void UsbPlayback::on_playback_data(const std::uint8_t *data, std::uint16_t len) {
    const std::uint32_t frames = len / usb::UsbAudioDevice::kBytesPerFrame;
    const std::uint32_t head = head_;
    const std::uint32_t fill = head - tail_;

    if (frames > kRingFrames - fill) {
        overruns_ = overruns_ + 1;  // 溢れる分はパケットごと捨てる
    } else {
        for (std::uint32_t i = 0; i < frames; ++i, data += usb::UsbAudioDevice::kBytesPerFrame) {
            std::int32_t *dst = &ring_[((head + i) & kMask) * 2];
            for (unsigned ch = 0; ch < 2; ++ch) {
                // 24bit リトルエンディアンを上位に左詰めする
                dst[ch] = static_cast<std::int32_t>((static_cast<std::uint32_t>(data[ch * 3]) << 8) |
                                                    (static_cast<std::uint32_t>(data[ch * 3 + 1]) << 16) |
                                                    (static_cast<std::uint32_t>(data[ch * 3 + 2]) << 24));
            }
        }
        barrier();
        head_ = head + frames;
    }
    update_feedback(head_ - tail_);
}

void UsbPlayback::fill_half(io::I2sOut &i2s, io::I2sOut::Half h) {
    std::int32_t *out = i2s.buffer(h);
    constexpr std::uint32_t kFrames = io::I2sOut::kFramesPerHalf;

    if (flush_) {  // 再生開始 / レート変更で、溜まっているデータを捨てる
        flush_ = false;
        tail_ = head_;
        prebuffering_ = true;
    }

    std::uint32_t tail = tail_;
    std::uint32_t fill = head_ - tail;
    if (prebuffering_ && fill >= kTargetFrames) prebuffering_ = false;
    if (!prebuffering_ && fill < kFrames) {  // 1 面ぶん足りなければ枯渇として数えて、溜め直す
        underruns_ = underruns_ + 1;
        prebuffering_ = true;
    }

    if (prebuffering_) {
        for (std::uint32_t i = 0; i < kFrames * 2; ++i) out[i] = 0;
    } else {
        for (std::uint32_t i = 0; i < kFrames; ++i) {
            const std::int32_t *src = &ring_[((tail + i) & kMask) * 2];
            out[i * 2] = src[0];
            out[i * 2 + 1] = src[1];
        }
        barrier();
        tail_ = tail + kFrames;
    }
    i2s.commit(h);
}

void UsbPlayback::service(io::I2sOut &i2s) {
    const io::I2sOut::Half h = i2s.poll();
    if (h != io::I2sOut::Half::kNone) fill_half(i2s, h);
}

}  // namespace sound

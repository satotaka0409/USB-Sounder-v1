// UsbCapture の実装 (I2S 受信リングから、充填量を保ちつつ USB 録音パケットへ払い出す)。

#include "usb_capture.hpp"

namespace sound {

namespace {

constexpr std::uint32_t kMask = UsbCapture::kRingFrames - 1;  // リングの添字マスク (kRingFrames は 2 のべき乗)
static_assert((UsbCapture::kRingFrames & kMask) == 0, "kRingFrames は 2 のべき乗");

}  // namespace

bool UsbCapture::init() { return in_.init(ring_, kRingFrames); }

bool UsbCapture::start() {
    resync_ = true;
    if (!in_.start()) return false;
    running_ = true;
    return true;
}

void UsbCapture::stop() {
    running_ = false;
    in_.stop();
}

unsigned UsbCapture::read(std::int32_t *lr, unsigned nominal, unsigned max_frames) {
    unsigned n = nominal < max_frames ? nominal : max_frames;
    if (!running_) {
        for (unsigned i = 0; i < n * 2; ++i) lr[i] = 0;
        return n;
    }

    const std::uint32_t wpos = in_.write_frame();
    if (resync_) {
        resync_ = false;
        tail_ = (wpos - kTargetFrames) & kMask;
    }
    std::uint32_t fill = (wpos - tail_) & kMask;
    // 読む分が足りない (DMA に追いついた)、または DMA に追い越されそう (書き込み中の面に近い) なら再同期する
    if (fill < max_frames + 1 || fill > kRingFrames - kSlackFrames) {
        xruns_ = xruns_ + 1;
        tail_ = (wpos - kTargetFrames) & kMask;
        fill = kTargetFrames;
    }

    if (fill > kTargetFrames + kSlackFrames && n < max_frames) {
        ++n;  // 溜まりすぎ (I2S が速い) → 多めに送る
    } else if (fill < kTargetFrames - kSlackFrames && n > 0) {
        --n;  // 減りすぎ (I2S が遅い) → 少なめに送る
    }

    std::uint32_t t = tail_;
    for (unsigned i = 0; i < n; ++i, t = (t + 1) & kMask) {
        lr[i * 2] = in_.sample(t, 0);
        lr[i * 2 + 1] = in_.sample(t, 1);
    }
    tail_ = t;
    return n;
}

}  // namespace sound

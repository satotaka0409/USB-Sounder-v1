// io::I2sIn の実装 (SPI3 の I2S スレーブ受信と DMA2 ch1 のサーキュラ転送)。
#include "i2s_in.hpp"

#include "i2s_sync.hpp"
#include "mmio.hpp"

namespace io {
namespace {

using namespace hw;

// SPI3 (I2S3)
constexpr std::uintptr_t kSpi3Base = 0x40003C00;
constexpr std::uintptr_t kCtlr2 = kSpi3Base + 0x04;
constexpr std::uintptr_t kStatr = kSpi3Base + 0x08;
constexpr std::uintptr_t kDatar = kSpi3Base + 0x0C;
constexpr std::uintptr_t kI2sCfgr = kSpi3Base + 0x1C;
constexpr std::uintptr_t kI2sPr = kSpi3Base + 0x20;

constexpr std::uint32_t kApb1Spi3 = 1u << 15;     // kRccApb1Enr の SPI3 クロック許可
constexpr std::uint32_t kAhbDma2 = 1u << 1;       // kRccAhbEnr の DMA2 クロック許可
constexpr std::uint32_t kCtlr2RxDmaEn = 1u << 0;  // SPI3_CTLR2 の RXDMAEN (受信 DMA 要求)

// I2SCFGR
constexpr std::uint32_t kChLen32 = 1u << 0;        // CHLEN: 1 チャネル 32bit
constexpr std::uint32_t kDatLen32 = 2u << 1;       // DATLEN = 2: データ長 32bit
constexpr std::uint32_t kI2sStdPhilips = 0u << 4;  // I2SSTD = 0: Philips I2S
constexpr std::uint32_t kCfgSlaveRx = 1u << 8;     // I2SCFG = 1: スレーブ受信
constexpr std::uint32_t kI2sEn = 1u << 10;         // I2SE: I2S 有効
constexpr std::uint32_t kI2sMod = 1u << 11;        // 1 = I2S モード

// DMA2 チャネル 1 (SPI3_RX)
constexpr std::uintptr_t kDma2 = 0x40020400;
constexpr std::uintptr_t kDmaIntfcr = kDma2 + 0x04;  // 割り込みフラグクリア
constexpr std::uintptr_t kDmaCh = kDma2 + 0x08;      // ch1 のレジスタ群
constexpr std::uintptr_t kDmaCfgr = kDmaCh + 0x00;
constexpr std::uintptr_t kDmaCntr = kDmaCh + 0x04;   // 残りの転送回数
constexpr std::uintptr_t kDmaPaddr = kDmaCh + 0x08;  // ペリフェラル側アドレス
constexpr std::uintptr_t kDmaMaddr = kDmaCh + 0x0C;  // メモリ側アドレス

// DMA チャネルの CFGR のビット (DIR = 0: ペリフェラル → メモリ)
constexpr std::uint32_t kDmaEn = 1u << 0;
constexpr std::uint32_t kDmaCirc = 1u << 5;          // サーキュラモード
constexpr std::uint32_t kDmaMinc = 1u << 7;          // メモリアドレスをインクリメント
constexpr std::uint32_t kDmaPsize16 = 1u << 8;       // ペリフェラル側 16bit
constexpr std::uint32_t kDmaMsize16 = 1u << 10;      // メモリ側 16bit
constexpr std::uint32_t kDmaPrioVeryHigh = 3u << 12;  // 優先度 Very High (受信の取りこぼし防止)

constexpr std::uint32_t kFlagCh1All = 0xFu << 0;  // ch1 の割り込みフラグ (INTFCR のビット 0〜3)
constexpr std::uint32_t kHalfwordsPerFrame = 4;   // 32bit x 2ch を 16bit 転送で読む

}  // namespace

bool I2sIn::init(std::int32_t *ring, std::uint32_t frames) {
    if (!ring || frames == 0 || frames * kHalfwordsPerFrame > 0xFFFF) return false;
    if (running_) stop();
    ring_ = ring;
    frames_ = frames;
    for (std::uint32_t i = 0; i < frames * 2; ++i) ring[i] = 0;

    reg(kRccApb2Enr) |= kApb2Afio | kApb2IopA | kApb2IopB;
    reg(kRccApb1Enr) |= kApb1Spi3;
    reg(kRccAhbEnr) |= kAhbDma2;

    // スレーブ受信なので WS (PA15) / CK (PB3) / SD (PB5) はすべて入力。I2S3 はリマップなしの配置
    gpio_config(kPortA, 15, kGpioInFloat);
    gpio_config(kPortB, 3, kGpioInFloat);
    gpio_config(kPortB, 5, kGpioInFloat);

    reg(kI2sCfgr) = 0;
    reg(kCtlr2) = 0;
    reg(kI2sPr) = 2;  // スレーブでは使われない (既定値)
    reg(kI2sCfgr) = kI2sMod | kChLen32 | kDatLen32 | kI2sStdPhilips | kCfgSlaveRx;
    return true;
}

bool I2sIn::start() {
    if (!ring_ || running_) return false;

    reg(kDmaCfgr) = 0;
    reg(kDmaIntfcr) = kFlagCh1All;
    reg(kDmaPaddr) = kDatar;
    reg(kDmaMaddr) = reinterpret_cast<std::uintptr_t>(ring_);
    reg(kDmaCntr) = frames_ * kHalfwordsPerFrame;
    reg(kDmaCfgr) = kDmaCirc | kDmaMinc | kDmaPsize16 | kDmaMsize16 | kDmaPrioVeryHigh;
    reg(kDmaCfgr) |= kDmaEn;

    // 前回の残り (RXNE / OVR) を読み捨ててから DMA 要求を出す
    std::uint32_t discard = reg(kDatar);
    discard = reg(kStatr);
    (void)discard;
    reg(kCtlr2) |= kCtlr2RxDmaEn;
    if (!i2s_sync::enable_on_ws_high(kPortA, 15, kI2sCfgr, kI2sEn)) {
        stop();
        return false;
    }
    running_ = true;
    return true;
}

void I2sIn::stop() {
    reg(kI2sCfgr) &= ~kI2sEn;
    reg(kCtlr2) &= ~kCtlr2RxDmaEn;
    reg(kDmaCfgr) &= ~kDmaEn;
    reg(kDmaIntfcr) = kFlagCh1All;
    running_ = false;
}

std::uint32_t I2sIn::write_frame() const {
    if (!running_) return 0;
    const std::uint32_t total = frames_ * kHalfwordsPerFrame;
    const std::uint32_t remain = reg(kDmaCntr) & 0xFFFF;
    const std::uint32_t frame = (total - remain) / kHalfwordsPerFrame;
    return frame < frames_ ? frame : 0;
}

}  // namespace io

// io::I2sOut の実装 (SPI2 の I2S 送信と DMA1 ch5 のサーキュラ転送)。
#include "i2s_out.hpp"

#include "../board.hpp"
#include "i2s_sync.hpp"
#include "mmio.hpp"

namespace io {
namespace {

using namespace hw;

// SPI2 (I2S2)
constexpr std::uintptr_t kSpi2Base = 0x40003800;
constexpr std::uintptr_t kCtlr2 = kSpi2Base + 0x04;
constexpr std::uintptr_t kDatar = kSpi2Base + 0x0C;
constexpr std::uintptr_t kI2sCfgr = kSpi2Base + 0x1C;
constexpr std::uintptr_t kI2sPr = kSpi2Base + 0x20;

constexpr std::uint32_t kApb1Spi2 = 1u << 14;       // kRccApb1Enr の SPI2 クロック許可
constexpr std::uint32_t kCtlr2TxDmaEn = 1u << 1;    // SPI2_CTLR2 の TXDMAEN (送信 DMA 要求)

// I2SCFGR
constexpr std::uint32_t kChLen32 = 1u << 0;         // CHLEN: 1 チャネル 32bit
constexpr std::uint32_t kDatLen32 = 2u << 1;        // DATLEN = 2: データ長 32bit
constexpr std::uint32_t kI2sStdPhilips = 0u << 4;   // I2SSTD = 0: Philips I2S
constexpr std::uint32_t kCfgSlaveTx = 0u << 8;      // I2SCFG = 0: スレーブ送信
constexpr std::uint32_t kCfgMasterTx = 2u << 8;     // I2SCFG = 2: マスタ送信
constexpr std::uint32_t kI2sEn = 1u << 10;          // I2SE: I2S 有効
constexpr std::uint32_t kI2sMod = 1u << 11;  // 1 = I2S モード

// I2SPR
constexpr std::uint32_t kOdd = 1u << 8;  // ODD: 分周比の奇数ビット

// DMA1 チャネル 5 (SPI2_TX)
constexpr std::uintptr_t kDma1 = 0x40020000;
constexpr std::uintptr_t kDmaIntfr = kDma1 + 0x00;   // 割り込みステータス
constexpr std::uintptr_t kDmaIntfcr = kDma1 + 0x04;  // 割り込みフラグクリア
constexpr std::uintptr_t kDmaCh = kDma1 + 0x08 + 0x14 * 4;  // ch5 のレジスタ群 (ch1 の 0x14 x 4 個後)
constexpr std::uintptr_t kDmaCfgr = kDmaCh + 0x00;
constexpr std::uintptr_t kDmaCntr = kDmaCh + 0x04;   // 転送回数
constexpr std::uintptr_t kDmaPaddr = kDmaCh + 0x08;  // ペリフェラル側アドレス
constexpr std::uintptr_t kDmaMaddr = kDmaCh + 0x0C;  // メモリ側アドレス

// DMA チャネルの CFGR のビット
constexpr std::uint32_t kDmaEn = 1u << 0;
constexpr std::uint32_t kDmaTcie = 1u << 1;          // 転送完了割り込み許可
constexpr std::uint32_t kDmaHtie = 1u << 2;          // 半分転送割り込み許可
constexpr std::uint32_t kDmaDirMemToPer = 1u << 4;   // メモリ → ペリフェラル
constexpr std::uint32_t kDmaCirc = 1u << 5;          // サーキュラモード
constexpr std::uint32_t kDmaMinc = 1u << 7;          // メモリアドレスをインクリメント
constexpr std::uint32_t kDmaPsize16 = 1u << 8;       // ペリフェラル側 16bit
constexpr std::uint32_t kDmaMsize16 = 1u << 10;      // メモリ側 16bit
constexpr std::uint32_t kDmaPrioHigh = 2u << 12;     // 優先度 High

// ch5 の割り込みフラグ (INTFR / INTFCR のビット 16〜19)
constexpr std::uint32_t kFlagAll = 0xFu << 16;
constexpr std::uint32_t kFlagTc = 1u << 17;
constexpr std::uint32_t kFlagHt = 1u << 18;

// PFIC (割り込みコントローラ): IENR1 は IRQ 0〜31 の許可ビット。DMA1_Channel5 は IRQ 31
constexpr std::uintptr_t kPficIenr1 = 0xE000E100;
constexpr unsigned kIrqDma1Ch5 = 31;

I2sOut *g_instance = nullptr;  // 割り込みハンドラから参照する唯一のインスタンス

// mstatus.MIE (グローバル割り込み許可) を落として元の値を返す / 戻す
// 引数: なし
// 戻り値: 割り込みを止める前の mstatus の値 (bit3 = MIE)。irq_restore() へ渡す
inline std::uint32_t irq_disable() {
    std::uint32_t prev;
    asm volatile("csrrci %0, mstatus, 8" : "=r"(prev)::"memory");
    return prev;
}

// irq_disable() で止めた割り込みを、止める前に許可されていた場合だけ許可に戻す。
// 引数: prev = irq_disable() の戻り値
// 戻り値: なし
inline void irq_restore(std::uint32_t prev) {
    if (prev & 8) asm volatile("csrsi mstatus, 8" ::: "memory");
}

}  // namespace

bool I2sOut::init(I2sRole role, std::uint32_t sample_rate_hz) {
    g_instance = this;
    role_ = role;
    for (auto &half : buf_) {
        for (auto &s : half) s = 0;
    }
    pending_ = 0;
    overruns_ = 0;
    running_ = false;

    reg(kRccApb2Enr) |= kApb2Afio | kApb2IopB;
    reg(kRccApb1Enr) |= kApb1Spi2;
    reg(kRccAhbEnr) |= kAhbDma1;

    // スレーブでは WS/CK は入力、マスタでは出力。SD (PB15) は常に出力
    const std::uint32_t clk_cfg = role == I2sRole::kSlave ? kGpioInFloat : kGpioAfPp;
    gpio_config(kPortB, 12, clk_cfg);
    gpio_config(kPortB, 13, clk_cfg);
    gpio_config(kPortB, 15, kGpioAfPp);

    reg(kI2sCfgr) = 0;
    reg(kCtlr2) = 0;

    if (role == I2sRole::kMaster) {
        // fs = I2SCLK / (64 x (2 x DIV + ODD))。MCK は出力しない
        if (sample_rate_hz == 0) return false;
        const std::uint32_t total = (board::kSysClockHz + 32u * sample_rate_hz) / (64u * sample_rate_hz);
        if (total < 4 || total > 2 * 255 + 1) return false;
        reg(kI2sPr) = (total >> 1) | ((total & 1) ? kOdd : 0);
    } else {
        reg(kI2sPr) = 2;  // スレーブでは使われない (既定値)
    }

    reg(kI2sCfgr) = kI2sMod | kChLen32 | kDatLen32 | kI2sStdPhilips |
                    (role == I2sRole::kSlave ? kCfgSlaveTx : kCfgMasterTx);
    reg(kPficIenr1) = 1u << kIrqDma1Ch5;  // DMA 割り込みを許可 (IENR は 1 を書いたビットだけ有効化される)
    return true;
}

bool I2sOut::start() {
    if (running_) return false;

    pending_ = 0;
    reg(kDmaCfgr) = 0;
    reg(kDmaIntfcr) = kFlagAll;
    reg(kDmaPaddr) = kDatar;
    reg(kDmaMaddr) = reinterpret_cast<std::uintptr_t>(buf_);
    // 16bit 転送なので、1 面 = kSamplesPerHalf 個 x 2 回。2 面分をサーキュラで繰り返す
    reg(kDmaCntr) = static_cast<std::uint32_t>(2 * kSamplesPerHalf * 2);  // 16bit 転送: 1 サンプル = 2 回
    reg(kDmaCfgr) = kDmaDirMemToPer | kDmaCirc | kDmaMinc | kDmaPsize16 | kDmaMsize16 | kDmaPrioHigh |
                    kDmaTcie | kDmaHtie;
    reg(kDmaCfgr) |= kDmaEn;

    reg(kCtlr2) |= kCtlr2TxDmaEn;
    if (role_ == I2sRole::kSlave) {
        // スレーブは WS に合わせて有効にする (DMA バッファの先頭を左チャンネルにする)
        if (!i2s_sync::enable_on_ws_high(kPortB, 12, kI2sCfgr, kI2sEn)) {
            stop();
            return false;
        }
    } else {
        reg(kI2sCfgr) |= kI2sEn;
    }
    running_ = true;
    return true;
}

void I2sOut::stop() {
    reg(kI2sCfgr) &= ~kI2sEn;
    reg(kCtlr2) &= ~kCtlr2TxDmaEn;
    reg(kDmaCfgr) &= ~(kDmaEn | kDmaTcie | kDmaHtie);
    reg(kDmaIntfcr) = kFlagAll;
    running_ = false;
}

I2sOut::Half I2sOut::poll() {
    // pending_ は割り込みとも書き換えるので、割り込みを止めて読み出す
    const std::uint32_t prev = irq_disable();
    const std::uint8_t p = pending_;
    Half h = Half::kNone;
    if (p & 1) {
        h = Half::kFirst;
        pending_ = p & ~1u;
    } else if (p & 2) {
        h = Half::kSecond;
        pending_ = p & ~2u;
    }
    irq_restore(prev);
    return h;
}

void I2sOut::commit(Half h) {
    std::int32_t *b = buffer(h);
    for (std::size_t i = 0; i < kSamplesPerHalf; ++i) {
        const std::uint32_t u = static_cast<std::uint32_t>(b[i]);
        b[i] = static_cast<std::int32_t>((u << 16) | (u >> 16));
    }
}

// 前半を送り終えた (HT) → 前半を書き換えてよい。後半を送り終えた (TC) → 後半
void I2sOut::handle_irq() {
    if (!g_instance) return;
    const std::uint32_t flags = reg(kDmaIntfr);
    std::uint8_t bits = 0;
    if (flags & kFlagHt) bits |= 1;
    if (flags & kFlagTc) bits |= 2;
    reg(kDmaIntfcr) = flags & kFlagAll;
    if (g_instance->pending_ & bits) g_instance->overruns_ = g_instance->overruns_ + 1;  // 前の通知が未処理 = 書き込みが間に合っていない
    g_instance->pending_ = g_instance->pending_ | bits;
    if (g_instance->hook_) g_instance->hook_(g_instance->hook_arg_);
}

}  // namespace io

// DMA1 チャネル 5 の割り込み (startup.S の入口 (HPE + mret) から呼ばれる。interrupt 属性は付けない)。
// 割り込みコンテキストで I2sOut::handle_irq() を呼ぶだけ。
// 引数: なし
// 戻り値: なし
extern "C" void DMA1_Channel5_IRQHandler() {
    io::I2sOut::handle_irq();
}

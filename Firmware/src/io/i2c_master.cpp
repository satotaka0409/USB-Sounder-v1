// SoC 内蔵 I2C (I2C1 / I2C2) のマスタ実装。STAR1 / STAR2 のフラグをポーリングして転送する。
#include "i2c_master.hpp"

#include "../board.hpp"

namespace io {
namespace {

using namespace hw;

constexpr std::uintptr_t kI2c1Base = 0x40005400;
constexpr std::uintptr_t kI2c2Base = 0x40005800;

// レジスタオフセット (CTLR1 / CTLR2 / DATAR / STAR1 / STAR2 / CKCFGR / RTR)
constexpr std::uintptr_t kCtlr1 = 0x00;
constexpr std::uintptr_t kCtlr2 = 0x04;
constexpr std::uintptr_t kDatar = 0x10;
constexpr std::uintptr_t kStar1 = 0x14;
constexpr std::uintptr_t kStar2 = 0x18;
constexpr std::uintptr_t kCkcfgr = 0x1C;
constexpr std::uintptr_t kRtr = 0x20;

// CTLR1
constexpr std::uint32_t kCtlr1Pe = 1u << 0;      // ペリフェラル有効
constexpr std::uint32_t kCtlr1Start = 1u << 8;   // START 条件の送出
constexpr std::uint32_t kCtlr1Stop = 1u << 9;    // STOP 条件の送出
constexpr std::uint32_t kCtlr1Ack = 1u << 10;    // 受信バイトに ACK を返す
constexpr std::uint32_t kCtlr1Swrst = 1u << 15;  // ソフトウェアリセット

// STAR1
constexpr std::uint32_t kStar1Sb = 1u << 0;     // START 送出済み
constexpr std::uint32_t kStar1Addr = 1u << 1;   // アドレス送出完了 (ACK 受信)
constexpr std::uint32_t kStar1Btf = 1u << 2;    // バイト転送完了
constexpr std::uint32_t kStar1Rxne = 1u << 6;   // 受信データあり
constexpr std::uint32_t kStar1Txe = 1u << 7;    // 送信データレジスタ空
constexpr std::uint32_t kStar1Berr = 1u << 8;   // バスエラー
constexpr std::uint32_t kStar1Af = 1u << 10;    // NACK 検出
constexpr std::uint32_t kStar1ErrMask = kStar1Berr | kStar1Af;

// STAR2
constexpr std::uint32_t kStar2Busy = 1u << 1;  // バスビジー

// CKCFGR
constexpr std::uint32_t kCkcfgrFastMode = 1u << 15;  // Fast mode (400kHz) を選ぶ

// I2C バスに対応するレジスタ群の先頭アドレスを返す。
// 引数: bus = I2C バス
// 戻り値: そのバスのレジスタ先頭アドレス
constexpr std::uintptr_t base_of(I2cBus bus) {
    return bus == I2cBus::kI2c1 ? kI2c1Base : kI2c2Base;
}

// I2C バスのレジスタへの volatile 参照を返す。
// 引数: bus = I2C バス、off = レジスタのオフセット (kCtlr1 など)
// 戻り値: そのレジスタへの volatile 参照
inline volatile std::uint32_t &r(I2cBus bus, std::uintptr_t off) {
    return reg(base_of(bus) + off);
}

// STAR2 を読み捨てる (ADDR フラグ解除のため STAR1 → STAR2 の順に読む必要がある)
// 引数: bus = I2C バス
// 戻り値: なし
void clear_addr_flag(I2cBus bus) {
    const std::uint32_t star2 = r(bus, kStar2);
    static_cast<void>(star2);
}

// フラグが立つまで待つ。エラーフラグ検出またはタイムアウトで false
// 引数: bus = I2C バス、flag = 待つ STAR1 のビット (kStar1Sb など)
// 戻り値: true = flag が立った、false = エラーフラグ (バスエラー / NACK) を検出、または kSpinLimit 回待っても立たない
bool wait_flag(I2cBus bus, std::uint32_t flag) {
    for (std::uint32_t i = 0; i < kSpinLimit; ++i) {
        const std::uint32_t s = r(bus, kStar1);
        if (s & kStar1ErrMask) return false;
        if (s & flag) return true;
    }
    return false;
}

// バスのビジーが解除されるまで待つ。
// 引数: bus = I2C バス
// 戻り値: true = ビジーが解除された、false = kSpinLimit 回待ってもビジーのまま
bool wait_not_busy(I2cBus bus) {
    for (std::uint32_t i = 0; i < kSpinLimit; ++i) {
        if (!(r(bus, kStar2) & kStar2Busy)) return true;
    }
    return false;
}

// 異常終了時: STOP を送ってエラーフラグを消す
// 引数: bus = I2C バス
// 戻り値: なし
void abort_transfer(I2cBus bus) {
    r(bus, kCtlr1) |= kCtlr1Stop;
    r(bus, kStar1) = 0;
}

// START を送り、7bit アドレス + R/W ビットを送って、ADDR フラグ (アドレスへの ACK) を待つ。
// 引数: bus = I2C バス、addr7 = 7bit スレーブアドレス、read = true で読み出し (R/W=1)、false で書き込み
// 戻り値: true = アドレスに ACK が返った、false = エラー・NACK・タイムアウト
bool send_address(I2cBus bus, std::uint8_t addr7, bool read) {
    r(bus, kCtlr1) |= kCtlr1Start;
    if (!wait_flag(bus, kStar1Sb)) return false;
    r(bus, kDatar) = static_cast<std::uint32_t>((addr7 << 1) | (read ? 1u : 0u));
    return wait_flag(bus, kStar1Addr);
}

// データを 1 バイトずつ送り、最後に BTF (バイト転送完了) を待つ。
// 引数: bus = I2C バス、data = 送信データ、len = 送信バイト数
// 戻り値: true = 全バイト送信完了、false = エラー・NACK・タイムアウト
bool send_bytes(I2cBus bus, const std::uint8_t *data, std::size_t len) {
    for (std::size_t i = 0; i < len; ++i) {
        if (!wait_flag(bus, kStar1Txe)) return false;
        r(bus, kDatar) = data[i];
    }
    return wait_flag(bus, kStar1Btf);
}

}  // namespace

void i2c_init(I2cBus bus, I2cSpeed speed) {
    reg(kRccApb2Enr) |= kApb2Afio | kApb2IopB;

    if (bus == I2cBus::kI2c1) {
        reg(kRccApb1Enr) |= kApb1I2c1;
        reg(kAfioPcfr1) |= kPcfr1I2c1Remap;
        gpio_config(kPortB, 8, kGpioAfOd);  // I2C1_SCL (リマップ)
        gpio_config(kPortB, 9, kGpioAfOd);  // I2C1_SDA (リマップ)
    } else {
        reg(kRccApb1Enr) |= kApb1I2c2;
        gpio_config(kPortB, 10, kGpioAfOd);  // I2C2_SCL
        gpio_config(kPortB, 11, kGpioAfOd);  // I2C2_SDA
    }

    // I2C は APB1 (PCLK1)。CTLR2 の FREQ は MHz 単位 (36 以下)
    constexpr std::uint32_t kPclk1Mhz = board::kPclk1Hz / 1000000;
    const std::uint32_t hz = static_cast<std::uint32_t>(speed);

    r(bus, kCtlr1) = kCtlr1Swrst;
    r(bus, kCtlr1) = 0;
    r(bus, kCtlr2) = kPclk1Mhz;
    if (speed == I2cSpeed::kFast400k) {
        // Fm, DUTY=0: Thigh:Tlow = 1:2 → CCR = PCLK / (3 * f)
        r(bus, kCkcfgr) = kCkcfgrFastMode | ((board::kPclk1Hz + 3 * hz - 1) / (3 * hz));
        r(bus, kRtr) = (kPclk1Mhz * 300) / 1000 + 1;  // 立ち上がり最大 300ns
    } else {
        r(bus, kCkcfgr) = (board::kPclk1Hz + 2 * hz - 1) / (2 * hz);
        r(bus, kRtr) = kPclk1Mhz + 1;  // 立ち上がり最大 1000ns
    }
    r(bus, kCtlr1) = kCtlr1Pe | kCtlr1Ack;
}

bool i2c_write(I2cBus bus, std::uint8_t addr7, const std::uint8_t *data, std::size_t len) {
    if (!wait_not_busy(bus)) return false;
    if (!send_address(bus, addr7, false)) {
        abort_transfer(bus);
        return false;
    }
    clear_addr_flag(bus);  // ADDR フラグ解除
    if (!send_bytes(bus, data, len)) {
        abort_transfer(bus);
        return false;
    }
    r(bus, kCtlr1) |= kCtlr1Stop;
    return true;
}

bool i2c_write_read(I2cBus bus, std::uint8_t addr7, const std::uint8_t *wdata, std::size_t wlen,
                    std::uint8_t *rdata, std::size_t rlen) {
    if (rlen == 0 || !wait_not_busy(bus)) return false;

    // 書き込みフェーズ (レジスタ番号などを送る)。BTF を待ってから Repeated START へ進む
    if (!send_address(bus, addr7, false)) {
        abort_transfer(bus);
        return false;
    }
    clear_addr_flag(bus);
    if (!send_bytes(bus, wdata, wlen)) {
        abort_transfer(bus);
        return false;
    }

    // 読み出しフェーズ (Repeated START)
    r(bus, kCtlr1) |= kCtlr1Ack;
    if (!send_address(bus, addr7, true)) {
        abort_transfer(bus);
        return false;
    }
    if (rlen == 1) {
        r(bus, kCtlr1) &= ~kCtlr1Ack;  // 最後の 1 バイトは NACK
    }
    clear_addr_flag(bus);
    if (rlen == 1) {
        r(bus, kCtlr1) |= kCtlr1Stop;
    }

    for (std::size_t i = 0; i < rlen; ++i) {
        if (!wait_flag(bus, kStar1Rxne)) {
            abort_transfer(bus);
            return false;
        }
        rdata[i] = static_cast<std::uint8_t>(r(bus, kDatar));
        if (rlen > 1 && i + 2 == rlen) {
            // 次が最後のバイト: NACK + STOP を予約
            r(bus, kCtlr1) = (r(bus, kCtlr1) & ~kCtlr1Ack) | kCtlr1Stop;
        }
    }
    r(bus, kCtlr1) |= kCtlr1Ack;
    return true;
}

}  // namespace io

#pragma once

#include <cstdint>

#include "../board.hpp"
#include "mmio.hpp"

// I2S スレーブの開始タイミング合わせ (I2sOut / I2sIn で共用)。
// Philips I2S のスレーブは WS が High (右チャンネル) の間に I2SE を立てると、次の WS の立ち下がり (左チャンネル) から
// 送受信を始める。DMA バッファの先頭を必ず左チャンネルにするため、WS の立ち上がり直後に有効にする。
namespace io::i2s_sync {

constexpr std::uint32_t kClockWaitMs = 50;  // WS (= マスタのクロック) が来るのを待つ上限 (ms)。TAC5212 の PLL ロック待ちを含む

// WS が動いていることを確かめてから、WS の立ち上がり直後に I2SCFGR へ enable_bit を立てる。
// 立ち上がりの検出から書き込みまでは割り込みを止める (最大でも 1 フレーム程度)。
// 引数: port / pin = WS の入力ピン、i2scfgr = I2SCFGR レジスタのアドレス、enable_bit = I2SE のビット
// 戻り値: true = 有効にした、false = kClockWaitMs 以内に WS が動かなかった (有効にしていない)
inline bool enable_on_ws_high(hw::Port port, unsigned pin, std::uintptr_t i2scfgr, std::uint32_t enable_bit) {
    const std::uint32_t start = board::millis();
    bool seen_low = false;
    bool seen_high = false;
    while (!(seen_low && seen_high)) {
        if (hw::gpio_read(port, pin)) {
            seen_high = true;
        } else {
            seen_low = true;
        }
        if (board::millis() - start > kClockWaitMs) return false;
    }

    std::uint32_t prev;
    asm volatile("csrrci %0, mstatus, 8" : "=r"(prev)::"memory");
    std::uint32_t spin = hw::kSpinLimit;
    while (hw::gpio_read(port, pin) && --spin) {
    }
    while (spin && !hw::gpio_read(port, pin) && --spin) {
    }
    if (spin) hw::reg(i2scfgr) |= enable_bit;
    if (prev & 8) asm volatile("csrsi mstatus, 8" ::: "memory");
    return spin != 0;
}

}  // namespace io::i2s_sync

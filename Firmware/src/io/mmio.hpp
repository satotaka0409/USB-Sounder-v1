#pragma once

#include <cstdint>

// CH32V305 のレジスタ直接アクセス用の共通定義 (SoC 内蔵周辺機能 io 用)
namespace io::hw {

inline volatile std::uint32_t &reg(std::uintptr_t addr) {
    return *reinterpret_cast<volatile std::uint32_t *>(addr);
}

constexpr std::uintptr_t kRcc = 0x40021000;
constexpr std::uintptr_t kRccApb2Enr = kRcc + 0x18;
constexpr std::uintptr_t kRccApb1Enr = kRcc + 0x1C;
constexpr std::uint32_t kApb2Afio = 1u << 0;
constexpr std::uint32_t kApb2IopA = 1u << 2;
constexpr std::uint32_t kApb2IopB = 1u << 3;
constexpr std::uint32_t kApb2IopC = 1u << 4;
constexpr std::uint32_t kApb2Spi1 = 1u << 12;
constexpr std::uint32_t kApb2Usart1 = 1u << 14;
constexpr std::uint32_t kApb2Tim1 = 1u << 11;
constexpr std::uintptr_t kRccAhbEnr = kRcc + 0x14;
constexpr std::uint32_t kAhbDma1 = 1u << 0;
constexpr std::uint32_t kApb1I2c1 = 1u << 21;
constexpr std::uint32_t kApb1I2c2 = 1u << 22;

constexpr std::uintptr_t kAfioPcfr1 = 0x40010004;
constexpr std::uint32_t kPcfr1I2c1Remap = 1u << 1;  // I2C1: PB6/PB7 -> PB8/PB9

enum Port : unsigned { kPortA = 0, kPortB = 1, kPortC = 2 };

// GPIO 4bit 設定値
constexpr std::uint32_t kGpioOutPp = 0x3;   // 汎用出力 push-pull 50MHz
constexpr std::uint32_t kGpioAfPp = 0xB;    // 兼用出力 push-pull 50MHz
constexpr std::uint32_t kGpioAfOd = 0xF;    // 兼用出力 open-drain 50MHz
constexpr std::uint32_t kGpioInFloat = 0x4; // フローティング入力
constexpr std::uint32_t kGpioInPull = 0x8;  // プルアップ/ダウン入力 (ODR=1 でプルアップ)

constexpr std::uintptr_t gpio_base(Port port) {
    return 0x40010800 + static_cast<std::uintptr_t>(port) * 0x400;
}

inline void gpio_config(Port port, unsigned pin, std::uint32_t cfg) {
    const std::uintptr_t addr = gpio_base(port) + (pin < 8 ? 0x00 : 0x04);
    const unsigned shift = (pin & 7u) * 4;
    reg(addr) = (reg(addr) & ~(0xFu << shift)) | (cfg << shift);
}

inline void gpio_write(Port port, unsigned pin, bool high) {
    reg(gpio_base(port) + 0x10) = 1u << (high ? pin : pin + 16);  // BSHR
}

// ペリフェラルのフラグ待ち用の上限回数 (HSI 8MHz で数十 ms。144MHz では数 ms 程度)
constexpr std::uint32_t kSpinLimit = 200000;

}  // namespace io::hw

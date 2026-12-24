#pragma once

#include <cstdint>

// CH32V305 のレジスタ直接アクセス用の共通定義 (SoC 内蔵周辺機能 io 用)。
// RCC / AFIO のクロック許可ビットと、GPIO の設定・書き込みヘルパーを持つ。
namespace io::hw {

// 指定アドレスの 32bit レジスタへの volatile 参照を返す。
// 引数: addr = レジスタの物理アドレス (4 バイト境界)
// 戻り値: そのレジスタへの volatile 参照 (読み書き可)
inline volatile std::uint32_t &reg(std::uintptr_t addr) {
    return *reinterpret_cast<volatile std::uint32_t *>(addr);
}

// RCC (クロック制御) のレジスタと、各ペリフェラルのクロック許可ビット
constexpr std::uintptr_t kRcc = 0x40021000;
constexpr std::uintptr_t kRccApb2Enr = kRcc + 0x18;  // APB2 ペリフェラルのクロック許可
constexpr std::uintptr_t kRccApb1Enr = kRcc + 0x1C;  // APB1 ペリフェラルのクロック許可
// APB2 のクロック許可ビット (kRccApb2Enr)
constexpr std::uint32_t kApb2Afio = 1u << 0;
constexpr std::uint32_t kApb2IopA = 1u << 2;
constexpr std::uint32_t kApb2IopB = 1u << 3;
constexpr std::uint32_t kApb2IopC = 1u << 4;
constexpr std::uint32_t kApb2Spi1 = 1u << 12;
constexpr std::uint32_t kApb2Usart1 = 1u << 14;
constexpr std::uint32_t kApb2Tim1 = 1u << 11;
constexpr std::uintptr_t kRccAhbEnr = kRcc + 0x14;  // AHB ペリフェラルのクロック許可
// AHB / APB1 のクロック許可ビット (kRccAhbEnr / kRccApb1Enr)
constexpr std::uint32_t kAhbDma1 = 1u << 0;
constexpr std::uint32_t kApb1I2c1 = 1u << 21;
constexpr std::uint32_t kApb1I2c2 = 1u << 22;

constexpr std::uintptr_t kAfioPcfr1 = 0x40010004;  // AFIO のリマップレジスタ 1 (PCFR1)
constexpr std::uint32_t kPcfr1I2c1Remap = 1u << 1;  // I2C1: PB6/PB7 -> PB8/PB9

// GPIO ポート (kPortA〜kPortC は GPIOA〜GPIOC)。gpio_base() の引数に使う
enum Port : unsigned { kPortA = 0, kPortB = 1, kPortC = 2 };

// GPIO 4bit 設定値 (CFGLR / CFGHR の MODE[1:0] + CNF[1:0])
constexpr std::uint32_t kGpioOutPp = 0x3;   // 汎用出力 push-pull 50MHz
constexpr std::uint32_t kGpioAfPp = 0xB;    // 兼用出力 push-pull 50MHz
constexpr std::uint32_t kGpioAfOd = 0xF;    // 兼用出力 open-drain 50MHz
constexpr std::uint32_t kGpioInFloat = 0x4; // フローティング入力
constexpr std::uint32_t kGpioInPull = 0x8;  // プルアップ/ダウン入力 (ODR=1 でプルアップ)

// GPIO ポートのレジスタ群の先頭アドレスを返す (ポートごとに 0x400 間隔)。
// 引数: port = GPIO ポート
// 戻り値: そのポートのレジスタ先頭アドレス
constexpr std::uintptr_t gpio_base(Port port) {
    return 0x40010800 + static_cast<std::uintptr_t>(port) * 0x400;
}

// 1 ピンの入出力モードを設定する (CFGLR は pin 0〜7、CFGHR は pin 8〜15。他のピンの設定は保つ)。
// 引数: port = GPIO ポート、pin = ピン番号 (0〜15)、cfg = kGpio* の 4bit 設定値
// 戻り値: なし
inline void gpio_config(Port port, unsigned pin, std::uint32_t cfg) {
    const std::uintptr_t addr = gpio_base(port) + (pin < 8 ? 0x00 : 0x04);
    const unsigned shift = (pin & 7u) * 4;
    reg(addr) = (reg(addr) & ~(0xFu << shift)) | (cfg << shift);
}

// 1 ピンの出力を High / Low にする (BSHR によるアトミックなセット / リセット)。
// 入力プルアップ設定のピンでは、ODR を 1 / 0 にしてプルアップ / プルダウンを選ぶ用途にも使う。
// 引数: port = GPIO ポート、pin = ピン番号 (0〜15)、high = true で High (ビットセット)、false で Low
// 戻り値: なし
inline void gpio_write(Port port, unsigned pin, bool high) {
    reg(gpio_base(port) + 0x10) = 1u << (high ? pin : pin + 16);  // BSHR
}

// 1 ピンの入力レベルを読む (INDR)。
// 引数: port = GPIO ポート、pin = ピン番号 (0〜15)
// 戻り値: true = High、false = Low
inline bool gpio_read(Port port, unsigned pin) {
    return (reg(gpio_base(port) + 0x08) >> pin) & 1u;
}

// ペリフェラルのフラグ待ち用の上限回数 (HSI 8MHz で数十 ms。144MHz では数 ms 程度)
constexpr std::uint32_t kSpinLimit = 200000;

}  // namespace io::hw

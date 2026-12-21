// io の spi1_* 関数の実装 (SPI1 のポーリング転送)。
#include "spi1.hpp"

#include "mmio.hpp"

namespace io {
namespace {

using namespace hw;

constexpr std::uintptr_t kSpi1Base = 0x40013000;
constexpr std::uintptr_t kCtlr1 = kSpi1Base + 0x00;
constexpr std::uintptr_t kStatr = kSpi1Base + 0x08;
constexpr std::uintptr_t kDatar = kSpi1Base + 0x0C;

// CTLR1
constexpr std::uint32_t kCtlr1Cpha = 1u << 0;  // クロック位相 (0 = Mode 0)
constexpr std::uint32_t kCtlr1Cpol = 1u << 1;  // クロック極性 (0 = Mode 0)
constexpr std::uint32_t kCtlr1Mstr = 1u << 2;  // マスタ
constexpr unsigned kCtlr1BrShift = 3;          // BR (分周比) のビット位置 (bit5:3)
constexpr std::uint32_t kCtlr1Spe = 1u << 6;   // SPI 有効
constexpr std::uint32_t kCtlr1Ssi = 1u << 8;   // 内部スレーブ選択 (SSM=1 のとき有効)
constexpr std::uint32_t kCtlr1Ssm = 1u << 9;   // NSS をソフトウェア管理

// STATR
constexpr std::uint32_t kStatrRxne = 1u << 0;  // 受信データあり
constexpr std::uint32_t kStatrTxe = 1u << 1;   // 送信データレジスタ空
constexpr std::uint32_t kStatrBsy = 1u << 7;   // バスビジー

}  // namespace

void spi1_init(Spi1Clock clock) {
    reg(kRccApb2Enr) |= kApb2Afio | kApb2IopA | kApb2Spi1;
    gpio_config(kPortA, 5, kGpioAfPp);     // SCK
    gpio_config(kPortA, 6, kGpioInFloat);  // MISO
    gpio_config(kPortA, 7, kGpioAfPp);     // MOSI

    reg(kCtlr1) = 0;
    // CPOL=0, CPHA=0 (Mode 0)。NSS はソフトウェア管理 (SSM=1, SSI=1) でマスタ動作
    reg(kCtlr1) = kCtlr1Mstr | kCtlr1Ssm | kCtlr1Ssi |
                  (static_cast<std::uint32_t>(clock) << kCtlr1BrShift);
    reg(kCtlr1) |= kCtlr1Spe;
}

std::uint8_t spi1_transfer(std::uint8_t tx) {
    while (!(reg(kStatr) & kStatrTxe)) {
    }
    reg(kDatar) = tx;
    while (!(reg(kStatr) & kStatrRxne)) {
    }
    return static_cast<std::uint8_t>(reg(kDatar));
}

void spi1_write(const std::uint8_t *data, std::size_t len) {
    for (std::size_t i = 0; i < len; ++i) spi1_transfer(data[i]);
    while (reg(kStatr) & kStatrBsy) {
    }
}

void spi1_read(std::uint8_t *data, std::size_t len) {
    for (std::size_t i = 0; i < len; ++i) data[i] = spi1_transfer(0xFF);
}

}  // namespace io

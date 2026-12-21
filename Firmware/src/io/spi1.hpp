#pragma once

#include <cstddef>
#include <cstdint>

namespace io {

// SPI1 マスタ (PA5=SCK pin5 CLK / PA6=MISO pin7 DAT0 / PA7=MOSI pin3 CMD)。SD カードと SPI Flash で共有。
// Mode 0, MSB first, 8bit, NSS はソフトウェア管理 (CS は GPIO 制御)。
enum class Spi1Clock : std::uint8_t {
    kPclkDiv2 = 0,
    kPclkDiv4 = 1,
    kPclkDiv8 = 2,
    kPclkDiv16 = 3,
    kPclkDiv32 = 4,
    kPclkDiv64 = 5,
    kPclkDiv128 = 6,
    kPclkDiv256 = 7,  // PCLK2 72MHz 時 281kHz (SD カード初期化向け。400kHz 以下)
};

void spi1_init(Spi1Clock clock);

std::uint8_t spi1_transfer(std::uint8_t tx);

void spi1_write(const std::uint8_t *data, std::size_t len);
void spi1_read(std::uint8_t *data, std::size_t len);

}  // namespace io

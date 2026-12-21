#pragma once

#include <cstddef>
#include <cstdint>

// SPI1 マスタ (PA5=SCK pin5 CLK / PA6=MISO pin7 DAT0 / PA7=MOSI pin3 CMD)。SD カードと SPI Flash で共有。
// Mode 0, MSB first, 8bit, NSS はソフトウェア管理 (CS は GPIO 制御)。
namespace io {

// SPI1 のクロック分周比 (CTLR1 の BR)。PCLK2 を指定値で割ったものが SCK になる。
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

// SPI1 の GPIO / クロック / ペリフェラルを初期化して有効にする。CS ピンは扱わない。
// 引数: clock = SCK の分周比
// 戻り値: なし
void spi1_init(Spi1Clock clock);

// 1 バイト送信し、同時に受信した 1 バイトを返す。TXE を待ってから送信し、RXNE を待つ (タイムアウトなし)。
// 引数: tx = 送信する 1 バイト
// 戻り値: 同時に受信した 1 バイト
std::uint8_t spi1_transfer(std::uint8_t tx);

// 送信のみ。受信データは捨てる。最後にバスのビジーが解除されるまで待つ (直後の CS 解除に備える)。
// 引数: data = 送信データ、len = 送信バイト数
// 戻り値: なし
void spi1_write(const std::uint8_t *data, std::size_t len);

// 受信のみ。ダミー (0xFF) を送りながら受信する。
// 引数: data = 受信データの格納先 (出力)、len = 受信バイト数
// 戻り値: なし
void spi1_read(std::uint8_t *data, std::size_t len);

}  // namespace io

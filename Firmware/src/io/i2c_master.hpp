#pragma once

#include <cstddef>
#include <cstdint>

#include "mmio.hpp"

// SoC 内蔵 I2C (I2C1 / I2C2) のマスタ操作。いずれもポーリング方式でブロックする。
namespace io {

// I2C マスタ (ポーリング方式)。I2C1 は PB8/PB9 にリマップ、I2C2 は PB10/PB11
enum class I2cBus { kI2c1, kI2c2 };

// I2C のクロック速度 (値は Hz)
enum class I2cSpeed : std::uint32_t { kStandard100k = 100000, kFast400k = 400000 };

// バスの GPIO / クロック / ペリフェラルを初期化する (Fast mode は 400kHz)。
// 引数: bus = 使うバス、speed = クロック速度 (省略時は 400kHz)
// 戻り値: なし
void i2c_init(I2cBus bus, I2cSpeed speed = I2cSpeed::kFast400k);

// 書き込み。デバイスが ACK を返さない・タイムアウトなら false
// 引数: bus = バス、addr7 = 7bit スレーブアドレス (R/W ビットを含まない)、data = 送信データ、len = 送信バイト数
// 戻り値: true = 全バイト送信して STOP を送った、false = NACK・バスエラー・タイムアウト
bool i2c_write(I2cBus bus, std::uint8_t addr7, const std::uint8_t *data, std::size_t len);

// 書き込み後に Repeated START で読み出す (レジスタ読み出し用)
// 引数: bus = バス、addr7 = 7bit スレーブアドレス、wdata = 先に送るデータ (レジスタ番号など)、wlen = その長さ、
//       rdata = 受信データの格納先 (出力)、rlen = 受信バイト数 (1 以上)
// 戻り値: true = rlen バイトを受信した、false = rlen が 0・NACK・バスエラー・タイムアウト
bool i2c_write_read(I2cBus bus, std::uint8_t addr7, const std::uint8_t *wdata, std::size_t wlen,
                    std::uint8_t *rdata, std::size_t rlen);

// 1 バイトのレジスタ書き込み (reg, value の 2 バイト)
// 引数: bus = バス、addr7 = 7bit スレーブアドレス、reg = レジスタ番号、value = 書き込む値
// 戻り値: true = 成功、false = i2c_write() の失敗と同じ
inline bool i2c_write_reg(I2cBus bus, std::uint8_t addr7, std::uint8_t reg, std::uint8_t value) {
    const std::uint8_t buf[2] = {reg, value};
    return i2c_write(bus, addr7, buf, sizeof buf);
}

// 1 バイトのレジスタ読み出し (reg を書き込み、Repeated START で 1 バイト読む)
// 引数: bus = バス、addr7 = 7bit スレーブアドレス、reg = レジスタ番号、value = 読み出した値の格納先 (出力)
// 戻り値: true = 成功、false = i2c_write_read() の失敗と同じ (このとき value は更新されない)
inline bool i2c_read_reg(I2cBus bus, std::uint8_t addr7, std::uint8_t reg, std::uint8_t &value) {
    return i2c_write_read(bus, addr7, &reg, 1, &value, 1);
}

}  // namespace io

#pragma once

#include <cstddef>
#include <cstdint>

// CRC-16/CCITT-FALSE (多項式 0x1021、初期値 0xFFFF、非反射、xorout 0)。
// "123456789" の結果は 0x29B1。
namespace util {

// CRC-16/CCITT-FALSE を求める (一括計算のみ)。
// 引数: data = 計算するデータ (len が 0 のときは NULL 可)、len = バイト数
// 戻り値: CRC16 (len が 0 のときは初期値 0xFFFF)
inline std::uint16_t crc16_ccitt(const void *data, std::size_t len) {
    const std::uint8_t *p = static_cast<const std::uint8_t *>(data);
    std::uint16_t crc = 0xFFFF;
    for (std::size_t i = 0; i < len; ++i) {
        crc ^= static_cast<std::uint16_t>(p[i]) << 8;
        for (int b = 0; b < 8; ++b) {
            if (crc & 0x8000) crc = static_cast<std::uint16_t>((crc << 1) ^ 0x1021);
            else crc = static_cast<std::uint16_t>(crc << 1);
        }
    }
    return crc;
}

}  // namespace util

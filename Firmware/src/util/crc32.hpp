#pragma once

#include <cstddef>
#include <cstdint>

// CRC-32 (IEEE 802.3、反射、多項式 0xEDB88320)。Python の zlib.crc32 と同じ結果になる。
// 分割して計算するときは、前回の戻り値を crc に渡す (最初は 0)。
namespace util {

// CRC-32 を計算する。分割して計算するときは前回の戻り値を crc に渡す。
// 引数: crc = 前回までの CRC32 (最初は 0)、data = 計算するデータ (len が 0 のときは NULL 可)、len = バイト数
// 戻り値: 更新後の CRC32 (len が 0 のときは crc のまま)
inline std::uint32_t crc32_update(std::uint32_t crc, const void *data, std::size_t len) {
    const std::uint8_t *p = static_cast<const std::uint8_t *>(data);
    crc = ~crc;
    for (std::size_t i = 0; i < len; ++i) {
        crc ^= p[i];
        for (int b = 0; b < 8; ++b) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

}  // namespace util

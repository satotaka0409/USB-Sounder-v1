#pragma once

// ファイルシステムの下に置くブロックデバイス (セクタ単位の読み書き) の抽象インタフェース。

#include <cstdint>

namespace file_sys {

constexpr std::uint32_t kSectorSize = 512;  // 1 セクタのバイト数

// ブロックデバイスの抽象 (1 セクタ = 512 バイト)。ファイルシステムはこの上に載る。
class BlockDevice {
public:
    virtual ~BlockDevice() = default;

    // 1 セクタ読む。
    // 引数: lba = セクタ番号 (先頭 = 0)、buf = 読み込み先 (出力、kSectorSize バイト)
    // 戻り値: true = 成功、false = 失敗 (範囲外を含む)
    virtual bool read_sector(std::uint32_t lba, std::uint8_t *buf) = 0;

    // 1 セクタ書く。
    // 引数: lba = セクタ番号 (先頭 = 0)、buf = 書き込む内容 (kSectorSize バイト)
    // 戻り値: true = 成功、false = 失敗 (範囲外を含む)
    virtual bool write_sector(std::uint32_t lba, const std::uint8_t *buf) = 0;

    // 総セクタ数を返す。
    // 引数: なし
    // 戻り値: 総セクタ数 (kSectorSize 単位)
    virtual std::uint32_t sector_count() = 0;
};

}  // namespace file_sys

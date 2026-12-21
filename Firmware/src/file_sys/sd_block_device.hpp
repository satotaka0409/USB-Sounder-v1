#pragma once

// SD カードを BlockDevice として使うための実装 (chips::sd_card のラッパ) の宣言。

#include "block_device.hpp"

namespace file_sys {

// SD カード (chips::sd_card, SPI モード) のブロックデバイス実装
class SdBlockDevice : public BlockDevice {
public:
    // カードを初期化して容量を取得する。
    // 引数: なし
    // 戻り値: true = 成功、false = カードが無い / 初期化に失敗 / 容量が 0
    bool init();

    // 1 セクタ読む。init() 前や範囲外の lba は失敗にする。
    // 引数: lba = セクタ番号 (先頭 = 0)、buf = 読み込み先 (出力、kSectorSize バイト)
    // 戻り値: true = 成功、false = 失敗
    bool read_sector(std::uint32_t lba, std::uint8_t *buf) override;

    // 1 セクタ書く。init() 前や範囲外の lba は失敗にする。
    // 引数: lba = セクタ番号 (先頭 = 0)、buf = 書き込む内容 (kSectorSize バイト)
    // 戻り値: true = 成功、false = 失敗
    bool write_sector(std::uint32_t lba, const std::uint8_t *buf) override;

    // 総セクタ数を返す。
    // 引数: なし
    // 戻り値: init() で取得した総セクタ数 (init() 前・失敗後は 0)
    std::uint32_t sector_count() override { return sectors_; }

private:
    std::uint32_t sectors_ = 0;  // 総セクタ数。0 = 未初期化
};

}  // namespace file_sys

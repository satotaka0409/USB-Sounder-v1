#pragma once

#include <cstdint>

// ゲームバンドル (GAME.BIN / 外付け SPI Flash のゲーム領域) の形式。数値はリトルエンディアン。
// 仕様は .cursor/rules/USB-Sounder.mdc の「ゲーム」の節。
namespace game {

constexpr std::uint32_t kFlashBase = 0x080000;  // 外付け SPI Flash 上のゲーム領域
constexpr std::uint32_t kFlashSize = 0x040000;  // 256KB

constexpr std::uint32_t kRamBase = 0x20005800;  // ゲームの固定ロード番地 (ld の .arena の先頭と一致させる)
constexpr std::uint32_t kRamSize = 16 * 1024;   // ゲームが使える RAM の大きさ (バイト。イメージ + bss の上限)

constexpr std::uint16_t kFormatVersion = 1;                // BundleHeader::version の値
constexpr unsigned kMaxGames = 16;                         // 1 つのバンドルに入れられるゲーム数の上限
constexpr unsigned kNameBytes = 24;                        // GameEntry::name の大きさ (NUL を含む)
constexpr std::uint8_t kMagic[4] = {'A', '5', 'G', 'M'};   // BundleHeader::magic の値

// バンドル先頭の 32 バイトのヘッダ (オフセットは magic 0、version 4、count 6、total_size 8、
// data_crc32 12、reserved 16、header_crc32 28)。直後にゲーム表 (GameEntry が count 個) が続く。
struct BundleHeader {
    std::uint8_t magic[4];      // kMagic
    std::uint16_t version;      // kFormatVersion
    std::uint16_t count;        // ゲームの数 (1〜kMaxGames)
    std::uint32_t total_size;   // ヘッダを含む全体のサイズ
    std::uint32_t data_crc32;   // ヘッダの後ろ (total_size - 32 バイト) の CRC32
    std::uint8_t reserved[12];  // 予約
    std::uint32_t header_crc32; // 先頭 28 バイトの CRC32
};
static_assert(sizeof(BundleHeader) == 32, "ヘッダは 32 バイト");

// ゲーム表の 1 件 (48 バイト。オフセットは name 0、offset 24、size 28、load_addr 32、
// entry_offset 36、bss_size 40、image_crc32 44)。
struct GameEntry {
    char name[kNameBytes];        // UTF-8、NUL 終端
    std::uint32_t offset;         // イメージのバンドル先頭からのオフセット
    std::uint32_t size;           // イメージのサイズ
    std::uint32_t load_addr;      // ロード番地 (kRamBase と一致すること)
    std::uint32_t entry_offset;   // エントリのイメージ先頭からのオフセット
    std::uint32_t bss_size;       // イメージの後ろをゼロ埋めするサイズ
    std::uint32_t image_crc32;    // イメージの CRC32
};
static_assert(sizeof(GameEntry) == 48, "ゲーム表の 1 件は 48 バイト");

}  // namespace game

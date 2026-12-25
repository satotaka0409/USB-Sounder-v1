#pragma once

#include <cstdint>

#include "../file_sys/fat32.hpp"

// 外付け SPI Flash (W25Q16) のフォント領域・ゲーム領域の検査と、SD カードのファイルからの書き込み。
// どちらの領域も先頭 32 バイトがヘッダで、末尾 4 バイトがヘッダ (先頭 28 バイト) の CRC32。
// 仕様は .cursor/rules/USB-Sounder.mdc の「フォント用 SPI Flash の管理」。
namespace flash_store {

constexpr std::uint32_t kHeaderBytes = 32;       // 領域先頭のヘッダの大きさ (バイト)
constexpr std::uint32_t kChunkBytes = 4096;  // 書き込みに使う作業バッファ (Flash のセクタ 1 つ分)

// Flash 上の 1 つの領域 (フォント / ゲーム) の配置とヘッダ形式の定義。
struct Region {
    std::uint32_t base;       // Flash 上の先頭
    std::uint32_t size;       // 領域の大きさ
    std::uint8_t magic[4];    // ヘッダ先頭のマジック
    std::uint8_t magic_len;   // 照合するマジックのバイト数
    std::uint8_t total_off;   // ヘッダ内の「全体サイズ (u32)」の位置
    std::uint8_t crc_off;     // ヘッダ内の「データ CRC32 (u32)」の位置 (データ = ヘッダの後ろ全部)
    const char *file;         // SD カードのルートの固定ファイル名
};

extern const Region kFont;  // 0x000000〜0x06FFFF、"A5FN"、FONT.BIN。0x070000〜は設定ログ
extern const Region kGame;  // 0x080000〜0x0BFFFF、"A5GM"、GAME.BIN

// write_from_sd / self_update::stage_from_sd の結果。
enum class Result : std::uint8_t {
    kOk,
    kNoCard,     // SD の読み出しに失敗した (カード無し / マウント不可)
    kNoFile,     // ファイルが無い
    kBadFile,    // ヘッダ不正 / サイズ超過 / CRC 不一致
    kFlashFail,  // Flash の消去 / 書き込み / ベリファイに失敗した
};

// Flash 上にヘッダ (マジックとヘッダ CRC32) が正しく書かれているかを調べる。データ部の CRC32 は見ない。
// 引数: region = 調べる領域 (kFont / kGame)
// 戻り値: true = ヘッダが正しい、false = 未書き込み / 不正
bool present(const Region &region);

// ヘッダのマジックと、末尾 4 バイトに入っているヘッダ CRC32 (先頭 kHeaderBytes - 4 バイトが対象) を確認する。
// 引数: region = 領域 (kFont / kGame)、h = ヘッダ (kHeaderBytes バイト、NULL 不可)
// 戻り値: true = マジックと CRC32 が一致、false = 不一致
bool header_valid(const Region &region, const std::uint8_t *h);

// region.file を SD から読んで検証し、Flash の領域へ書き込む (消去 → 書き込み → ベリファイ → ヘッダの順)。
// 検証が済むまでは Flash を消さない。時間がかかるので、呼び出し側で他の処理が止まることに注意。
// 引数: region = 書き込み先の領域、fs = マウント済みの FAT32 / exFAT (SD カード)、
//       buf = 作業バッファ (kChunkBytes 以上、NULL 不可)
// 戻り値: Result (kOk = 成功、kNoCard / kNoFile / kBadFile / kFlashFail = 失敗の種類)
Result write_from_sd(const Region &region, file_sys::Fat32 &fs, std::uint8_t *buf);

// 領域の先頭セクタ (ヘッダ) を消して、未書き込み扱いにする。
// 引数: region = 対象の領域
// 戻り値: true = 消去に成功、false = 失敗
bool erase_header(const Region &region);

}  // namespace flash_store

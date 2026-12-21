#pragma once

#include <cstddef>
#include <cstdint>

// Winbond W25Q16JV (16Mbit SPI NOR、フォント用)。SPI1 を SD カードと共有、CS=PB2。
namespace chips::w25q16 {

// 命令 (コマンドバイト)
constexpr std::uint8_t kCmdReleasePowerDown = 0xAB;
constexpr std::uint8_t kCmdReadStatus1 = 0x05;
constexpr std::uint8_t kCmdJedecId = 0x9F;
constexpr std::uint8_t kCmdRead = 0x03;
constexpr std::uint8_t kCmdWriteEnable = 0x06;
constexpr std::uint8_t kCmdPageProgram = 0x02;
constexpr std::uint8_t kCmdSectorErase4k = 0x20;
constexpr std::uint8_t kCmdChipErase = 0xC7;

constexpr std::uint32_t kPageSize = 256;     // ページプログラムの単位 (バイト)
constexpr std::uint32_t kSectorSize = 4096;  // 消去の単位 (バイト)
constexpr std::uint32_t kCapacityBytes = 2u * 1024u * 1024u;  // 16Mbit

// ビジー待ちのタイムアウト (データシート最大値に余裕を持たせた値。ミリ秒)
constexpr std::uint32_t kPageProgramTimeoutMs = 10;
constexpr std::uint32_t kSectorEraseTimeoutMs = 500;
constexpr std::uint32_t kChipEraseTimeoutMs = 60000;

// JEDEC ID。使う命令 (0xAB / 0x9F / 0x03) は 25 シリーズ共通のため、
// 下記メーカの 16Mbit 以上の品を互換品として受け入れる (メモリタイプは問わない)。
constexpr std::uint8_t kManufacturerWinbond = 0xEF;
constexpr std::uint8_t kManufacturerGigaDevice = 0xC8;
constexpr std::uint8_t kManufacturerMacronix = 0xC2;
constexpr std::uint8_t kManufacturerXtx = 0x0B;
constexpr std::uint8_t kManufacturerPuya = 0x85;
constexpr std::uint8_t kManufacturerBoya = 0x68;
constexpr std::uint8_t kManufacturerZbit = 0x5E;
constexpr std::uint8_t kCapacity16Mbit = 0x15;  // 容量コード (2^0x15 = 2MB)

// ステータスレジスタ 1
constexpr std::uint8_t kStatusBusy = 1u << 0;  // BUSY (1 = 書き込み/消去中)

constexpr std::uint32_t kPowerUpWaitMs = 1;  // tRES1 (3µs) 以上

// JEDEC ID (命令 0x9F の応答 3 バイト)。
struct JedecId {
    std::uint8_t manufacturer = 0;  // メーカ ID
    std::uint8_t memory_type = 0;   // メモリタイプ
    std::uint8_t capacity = 0;      // 容量コード (2^n バイト。W25Q16 は 0x15)
};

// 対応メーカ (W25Q16 互換品を含む) の 16Mbit 以上かを判定する。
// 引数: id = 判定する JEDEC ID
// 戻り値: true = 対応メーカで容量コードが 0x15 以上、false = それ以外
bool is_supported(const JedecId &id);

// SPI1 を初期化し、パワーダウン解除 → JEDEC ID を確認する。SD カードと共有のため、SD の初期化より前に呼ぶ。
// 引数: id = 読み出した JEDEC ID の格納先 (出力。NULL 可。対応外でも書き込む)
// 戻り値: true = 対応するチップを検出、false = 対応外 (ID が読めない場合を含む)
bool init(JedecId *id = nullptr);

// 連続読み出し (命令 0x03)。範囲チェックはしない。
// 引数: addr = 読み出し開始アドレス (24bit)、data = 読み出したデータの格納先 (出力。len バイト以上)、len = 読み出すバイト数
// 戻り値: なし
void read(std::uint32_t addr, std::uint8_t *data, std::size_t len);

// 4KB セクタ消去。addr は任意で、含まれるセクタを消す。完了まで最大 kSectorEraseTimeoutMs ミリ秒待つ。
// 引数: addr = 消去するセクタに含まれるアドレス (0〜kCapacityBytes-1)
// 戻り値: true = 消去完了、false = addr が範囲外、またはビジー待ちがタイムアウト
bool erase_sector(std::uint32_t addr);

// 全消去。完了まで最大 kChipEraseTimeoutMs ミリ秒待つ。
// 引数: なし
// 戻り値: true = 消去完了、false = タイムアウト
bool erase_chip();

// 書き込み。ページ境界をまたぐ場合は自動で分割する。書き込み先は事前に消去済みであること。
// 引数: addr = 書き込み開始アドレス (24bit)、data = 書き込むデータ (len バイト以上)、len = 書き込むバイト数
// 戻り値: true = 書き込み完了 (len = 0 も true)、false = 範囲外 (addr + len が kCapacityBytes を超える)、
//         またはタイムアウト
bool write(std::uint32_t addr, const std::uint8_t *data, std::size_t len);

}  // namespace chips::w25q16

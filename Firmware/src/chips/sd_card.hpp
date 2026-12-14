#pragma once

#include <cstdint>

// Micro SD (検出スイッチ付き。SD-CARD.mdc 参照)。
// SPI: CS=PA4 (pin2 DAT3)、CLK=PA5 (pin5)、MISO=PA6 (pin7 DAT0)、MOSI=PA7 (pin3 CMD)。
// 挿入の有無は PC4 (SD_DET) の割り込みで検出する。PB1 は使わない。
namespace chips::sd_card {

// コマンド番号 (送信時は 0x40 を加える)
enum Cmd : std::uint8_t {
    kCmd0GoIdle = 0,
    kCmd8SendIfCond = 8,
    kCmd9SendCsd = 9,
    kCmd17ReadSingle = 17,
    kCmd24WriteSingle = 24,
    kCmd55AppCmd = 55,
    kCmd58ReadOcr = 58,
    kAcmd41SendOpCond = 41,
};
constexpr std::uint8_t kCmdStartBits = 0x40;

// 引数 / CRC (SPI モードで CRC が検証されるのは CMD0 と CMD8 のみ)
constexpr std::uint32_t kCmd8Arg = 0x000001AA;  // 2.7〜3.6V, チェックパターン 0xAA
constexpr std::uint8_t kCmd8CheckPattern = 0xAA;
constexpr std::uint32_t kAcmd41HcsArg = 1u << 30;
constexpr std::uint8_t kCrcCmd0 = 0x95;
constexpr std::uint8_t kCrcCmd8 = 0x87;
constexpr std::uint8_t kCrcDummy = 0x01;

// R1 レスポンス
constexpr std::uint8_t kR1Idle = 0x01;
constexpr std::uint8_t kR1Ready = 0x00;
constexpr std::uint8_t kR1IllegalCmd = 0x04;
constexpr std::uint8_t kR1NoResponse = 0xFF;

// OCR
constexpr std::uint32_t kOcrCcs = 1u << 30;  // 1=SDHC/SDXC (ブロックアドレス)

constexpr unsigned kDummyClockBytes = 10;  // 80 クロック (74 以上必要)
constexpr std::uint32_t kInitTimeoutMs = 1000;
constexpr unsigned kResponseRetry = 16;
constexpr std::uint8_t kTokenReadStart = 0xFE;   // 読み出し / 書き込みデータの開始トークン
constexpr std::uint8_t kDataRespMask = 0x1F;
constexpr std::uint8_t kDataRespAccepted = 0x05;
constexpr std::uint32_t kBlockTimeoutPolls = 200000;  // トークン / ビジー待ちのポーリング回数上限

enum class CardType : std::uint8_t { kNone, kSdV1, kSdV2, kSdhc };

struct Result {
    CardType type = CardType::kNone;
    bool ok() const { return type != CardType::kNone; }
};

// SD_DET (PC4) でカードが挿入されているか。抜き差しは割り込み (io/sd_detect) で受ける
bool card_present();

// 取り外しがあったら true を返してフラグを下ろす。true のとき、呼び出し側は FAT の作業領域を
// Fat32::abandon() で初期化し、カードを読まずに挿入を待つ
bool take_removed();

// SPI モードで初期化 (CMD0 → CMD8 → ACMD41 → CMD58) する。
// 初期化後は SPI1 を高速クロックに切り替える。カードが無い/失敗なら type=kNone。
Result init();

// 1 セクタ = 512 バイト単位のブロック入出力 (SDHC/SDXC はブロックアドレス、SDv1/v2 はバイトアドレスに自動変換)。
// init() 成功後に使う。成功で true。
constexpr std::uint32_t kBlockSize = 512;
bool read_block(std::uint32_t lba, std::uint8_t *buf);
bool write_block(std::uint32_t lba, const std::uint8_t *buf);

// CSD から総セクタ数 (512B 単位) を求める。失敗時は 0
std::uint32_t sector_count();

}  // namespace chips::sd_card

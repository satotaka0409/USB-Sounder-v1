#pragma once

#include <cstdint>

// Micro SD (検出スイッチ付き。SD-CARD.mdc 参照)。
// SPI: CS=PA4 (pin2 DAT3)、CLK=PA5 (pin5)、MISO=PA6 (pin7 DAT0)、MOSI=PA7 (pin3 CMD)。
// 挿入の有無は PC4 (SD_DET) の割り込みで検出する。PB1 は使わない。
namespace chips::sd_card {

// コマンド番号 (送信時は 0x40 を加える)。名前の Cmd は CMDn、Acmd は ACMDn (CMD55 の後に送る)。
enum Cmd : std::uint8_t {
    kCmd0GoIdle = 0,           // CMD0: アイドル状態へソフトウェアリセット
    kCmd8SendIfCond = 8,       // CMD8: 動作電圧の確認 (SDv2 判定)
    kCmd9SendCsd = 9,          // CMD9: CSD レジスタ読み出し
    kCmd17ReadSingle = 17,     // CMD17: 1 ブロック読み出し
    kCmd24WriteSingle = 24,    // CMD24: 1 ブロック書き込み
    kCmd55AppCmd = 55,         // CMD55: 次のコマンドを ACMD として扱う
    kCmd58ReadOcr = 58,        // CMD58: OCR 読み出し
    kAcmd41SendOpCond = 41,    // ACMD41: 初期化開始 / 完了確認
};
constexpr std::uint8_t kCmdStartBits = 0x40;  // コマンド番号に OR する開始ビット (bit7:6 = 01)

// 引数 / CRC (SPI モードで CRC が検証されるのは CMD0 と CMD8 のみ)
constexpr std::uint32_t kCmd8Arg = 0x000001AA;  // 2.7〜3.6V, チェックパターン 0xAA
constexpr std::uint8_t kCmd8CheckPattern = 0xAA;
constexpr std::uint32_t kAcmd41HcsArg = 1u << 30;  // ACMD41 の HCS ビット (ホストが SDHC/SDXC に対応)
constexpr std::uint8_t kCrcCmd0 = 0x95;  // CMD0 (引数 0) の CRC7 + 終端ビット
constexpr std::uint8_t kCrcCmd8 = 0x87;  // CMD8 (引数 kCmd8Arg) の CRC7 + 終端ビット
constexpr std::uint8_t kCrcDummy = 0x01;  // CRC が検証されないコマンド用 (終端ビットのみ)

// R1 レスポンス
constexpr std::uint8_t kR1Idle = 0x01;         // アイドル状態 (初期化中)
constexpr std::uint8_t kR1Ready = 0x00;        // エラーなし・初期化完了
constexpr std::uint8_t kR1IllegalCmd = 0x04;   // 不正コマンド (bit2)
constexpr std::uint8_t kR1NoResponse = 0xFF;   // 応答なし (DO=High のまま)

// OCR
constexpr std::uint32_t kOcrCcs = 1u << 30;  // 1=SDHC/SDXC (ブロックアドレス)

constexpr unsigned kDummyClockBytes = 10;  // 80 クロック (74 以上必要)
constexpr std::uint32_t kInitTimeoutMs = 1000;  // ACMD41 の完了待ち上限 (ミリ秒)
constexpr unsigned kResponseRetry = 16;  // R1 を受け取るための最大ポーリングバイト数
constexpr std::uint8_t kTokenReadStart = 0xFE;   // 読み出し / 書き込みデータの開始トークン
constexpr std::uint8_t kDataRespMask = 0x1F;     // 書き込み後のデータレスポンスの有効ビット
constexpr std::uint8_t kDataRespAccepted = 0x05; // データレスポンスが「受理」を示す値 (マスク後)
constexpr std::uint32_t kBlockTimeoutPolls = 200000;  // トークン / ビジー待ちのポーリング回数上限

// カードの種別。init() が判定する。
enum class CardType : std::uint8_t { kNone, kSdV1, kSdV2, kSdhc };

// init() の結果。
struct Result {
    CardType type = CardType::kNone;  // kNone = カード無し / 初期化失敗

    // カードが使える状態か返す。
    // 引数: なし
    // 戻り値: true = カード種別が判定できた (type != kNone)、false = 未検出または初期化失敗
    bool ok() const { return type != CardType::kNone; }
};

// SD_DET (PC4) でカードが挿入されているか。抜き差しは割り込み (io/sd_detect) で受ける。
// 引数: なし
// 戻り値: true = 挿入されている、false = 未挿入
bool card_present();

// 取り外しがあったら true を返してフラグを下ろす。true のとき、呼び出し側は FAT の作業領域を
// Fat32::abandon() で初期化し、カードを読まずに挿入を待つ。
// 引数: なし
// 戻り値: true = 前回の呼び出し以降に取り外しがあった (フラグはクリアされる)、false = なし
bool take_removed();

// SPI モードで初期化 (CMD0 → CMD8 → ACMD41 → CMD58) する。
// 初期化後は SPI1 を高速クロックに切り替える。カードが無い/失敗なら type=kNone。
// SPI1 は Flash と共有のため、Flash の初期化後に呼ぶこと。
// 引数: なし
// 戻り値: 初期化結果 (type = 判定したカード種別、失敗時は kNone)
Result init();

// 1 セクタ = 512 バイト単位のブロック入出力 (SDHC/SDXC はブロックアドレス、SDv1/v2 はバイトアドレスに自動変換)。
// init() 成功後に使う。
constexpr std::uint32_t kBlockSize = 512;  // 1 ブロックのバイト数

// 1 ブロック (512 バイト) を読み出す (CMD17)。カード未初期化・未挿入なら何もせず失敗を返す。
// 引数: lba = ブロック番号 (512 バイト単位)、buf = 読み出したデータの格納先 (出力。512 バイト以上、NULL 不可)
// 戻り値: true = 読み出し成功、false = 失敗 (未初期化、未挿入、応答なし、トークン待ちタイムアウト)
bool read_block(std::uint32_t lba, std::uint8_t *buf);

// 1 ブロック (512 バイト) を書き込む (CMD24)。カード未初期化・未挿入なら何もせず失敗を返す。
// 引数: lba = ブロック番号 (512 バイト単位)、buf = 書き込むデータ (512 バイト以上、NULL 不可)
// 戻り値: true = カードが書き込みを受理し、ビジー解除まで完了、false = 失敗 (未初期化、未挿入、拒否、タイムアウト)
bool write_block(std::uint32_t lba, const std::uint8_t *buf);

// CSD から総セクタ数 (512B 単位) を求める。init() 成功後に使う。
// 引数: なし
// 戻り値: 総セクタ数 (512 バイト単位)。未初期化または CSD 読み出し失敗時は 0
std::uint32_t sector_count();

}  // namespace chips::sd_card

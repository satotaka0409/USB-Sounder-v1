#pragma once

#include <cstdint>

// PC アプリ (更新ツール) とのベンダインターフェース (WinUSB、バルク) のプロトコル定義。
// ストップ・アンド・ウェイト: PC は要求を 1 つ送り、応答 (kResponseBytes) を受け取ってから次の要求を送る。
// 要求 = ヘッダ (kHeaderBytes) + ペイロード (0〜kMaxPayload)。数値はすべてリトルエンディアン。
//   [0] cmd (Cmd)、[1] target (Target。使わないコマンドは 0)、[2..3] ペイロード長、
//   [4..7] arg0、[8..11] arg1、[12..15] 予約 (0)
// 応答 = 16 バイト固定。
//   [0] cmd (要求のエコー)、[1] status (Status)、[2..3] 予約 (0)、[4..7] value0、[8..11] value1、[12..15] value2
// 詳細は .cursor/rules/USBConnect.mdc の「更新インターフェース」。
namespace usb::update {

constexpr std::uint32_t kVersion = 1;          // プロトコルの版 (INFO で返す)
constexpr std::uint16_t kHeaderBytes = 16;     // 要求ヘッダの大きさ (バイト)
constexpr std::uint16_t kMaxPayload = 4096;    // ペイロードの最大長 (= 外付け Flash の 1 セクタ)
constexpr std::uint16_t kResponseBytes = 16;   // 応答の大きさ (バイト)
constexpr std::uint32_t kMaxRequestBytes = kHeaderBytes + kMaxPayload;

// 要求のコマンド。
enum Cmd : std::uint8_t {
    kCmdInfo = 0x01,    // 版と状態を返す。value0 = kVersion、value1 = kMaxPayload、value2 = bit0 フォントあり / bit1 ゲームあり
    kCmdBegin = 0x10,   // 書き込み開始。target、arg0 = 全体サイズ、arg1 = 全体の CRC32。value0 = その target の上限サイズ
    kCmdData = 0x11,    // データ。arg0 = オフセット (kMaxPayload の倍数で順番どおり)。value0 = 書き込み済みバイト数
    kCmdEnd = 0x12,     // 書き込み終了・検証。value0 = 全体サイズ。FIRM は応答のあと内蔵 Flash を書き換えてリセットする
    kCmdAbort = 0x13,   // 書き込み中止 (書きかけの領域は未書き込み扱いのまま)
    kCmdReboot = 0x20,  // 応答のあとリセットする (電源投入時と同じ起動モード判定)
};

// 書き込み先。
enum Target : std::uint8_t {
    kTargetFont = 1,  // FONT.BIN と同じ内容 (外付け Flash 0x000000〜)
    kTargetGame = 2,  // GAME.BIN と同じ内容 (外付け Flash 0x080000〜)
    kTargetFirm = 3,  // FIRM.BIN と同じ内容 (外付け Flash の退避領域 0x0C0000 を経て内蔵 Flash へ)
};

// 応答の状態。
enum Status : std::uint8_t {
    kStatusOk = 0,
    kStatusBadCommand = 1,  // 未知のコマンド
    kStatusBadState = 2,    // BEGIN 前の DATA / END など、順序が違う
    kStatusBadParam = 3,    // target・サイズ・オフセット・ペイロード長が不正
    kStatusBadFile = 4,     // ヘッダ不正 / CRC32 不一致
    kStatusFlashFail = 5,   // Flash の消去 / 書き込み / ベリファイに失敗
    kStatusBadLength = 6,   // 要求の長さがヘッダのペイロード長と合わない (短いパケットで途切れた等)
};

}  // namespace usb::update

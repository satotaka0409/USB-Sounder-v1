#pragma once

#include <cstdint>

// 設定ログ。W25Q16 の 0x070000 から 64KB (フォント領域の末尾)。1 スロット 512 バイト。
// 形式は .cursor/rules/外付けFlash.mdc の「設定ログ」。
// スロットの中身は、先頭から CRC16 (2、残り 510 バイトが対象)、バージョン (1)、音量 (1)、曲名の長さ (2)、
// 曲名 (122)、ゲーム設定 16 件 (オフセット 128 から 24 バイトずつ) の順。
// 読み出しは最後に CRC が合ったスロットを使い、書き込みは次の空きスロットへ追記する。
namespace flash_store {

constexpr std::uint32_t kSettingsBase = 0x070000;                          // 設定ログの Flash 上の先頭
constexpr std::uint32_t kSettingsBytes = 64u * 1024u;                      // 設定ログ全体の大きさ (バイト)
constexpr unsigned kSettingsSlotBytes = 512;                               // 1 スロットの大きさ (バイト)
constexpr unsigned kSettingsSlots = kSettingsBytes / kSettingsSlotBytes;  // 128
constexpr unsigned kTrackNameBytes = 122;   // 曲名 (UTF-8) の最大バイト数
constexpr unsigned kGameSettingCount = 16;  // ゲーム設定の件数
constexpr unsigned kGameDataBytes = 20;     // ゲーム設定 1 件のデータ部 (バイト)
constexpr unsigned kGameRecordBytes = 24;  // ID 2 + CRC16 2 + データ 20

// ゲーム 1 本分の保存データ。ID が 0 のときは未使用。
struct GameSetting {
    std::uint16_t id;                   // ゲーム ID
    std::uint8_t data[kGameDataBytes];  // ゲームが自由に使うデータ
};

// 設定ログに保存する内容全体。
struct Settings {
    std::uint8_t volume;  // 0〜100
    std::uint16_t track_name_len;      // track_name の有効バイト数 (kTrackNameBytes 以下)
    char track_name[kTrackNameBytes];  // UTF-8。有効長は track_name_len
    GameSetting game[kGameSettingCount];
};

// 設定ログを使えるようにする (または使えなくする)。キャッシュは破棄され、次の読み書きで読み直す。
// init_all で W25Q16 の初期化結果を渡す。false のときは読み書きしない。
// 引数: flash_ok = W25Q16 の初期化に成功したか
// 戻り値: なし
void attach_settings(bool flash_ok);

// 最後に CRC が合ったスロットを読む。無いときは volume を fallback にし、曲名とゲーム設定は空。
// 読み出しは初回だけ行い、以降はキャッシュを返す (fallback は初回の読み出しにだけ効く)。
// 引数: out = 出力 (読み出した設定)、volume_fallback = 記録が無いときの音量 (0〜100)
// 戻り値: なし
void load_settings(Settings &out, std::uint8_t volume_fallback);

// 設定を保存する。内容が前回と同じなら書かない。空きが無ければ 64KB を消去して先頭から書く。
// volume が 100 を超えるときは 100、track_name_len が kTrackNameBytes を超えるときは kTrackNameBytes に丸める。
// 引数: in = 保存する設定
// 戻り値: true = 保存した (または同じ内容だった)、false = 未接続 / Flash の消去・書き込みに失敗
bool store_settings(const Settings &in);

// 音量だけ読む。
// 引数: fallback = 記録が無いときに返す音量 (初回の読み出しにだけ効く)
// 戻り値: 音量 (0〜100)
std::uint8_t load_volume(std::uint8_t fallback);

// 音量だけ変える。曲名とゲーム設定は維持する。100 を超える値は 100 にする。同じ値なら書かない。
// 引数: percent = 音量 (0〜100)
// 戻り値: true = 保存した (または同じ値だった)、false = 未接続 / Flash の消去・書き込みに失敗
bool store_volume(std::uint8_t percent);

// 再生曲のファイル名を保存する。122 バイトを超える分は UTF-8 の文字境界で切る。同じ内容なら書かない。
// 引数: utf8 = ファイル名 (UTF-8、len バイト分を使う。NULL のときは空として扱う)、len = バイト数
// 戻り値: true = 保存した (または同じ内容だった)、false = 未接続 / Flash の消去・書き込みに失敗
bool store_track_name(const char *utf8, std::uint16_t len);

// ゲーム設定 1 件を保存する。CRC16 は ID と data から計算する。同じ内容なら書かない。
// 引数: index = 保存先の番号 (0〜15)、game_id = ゲーム ID、data = データ (20 バイト、NULL 不可)
// 戻り値: true = 保存した (または同じ内容だった)、false = index 範囲外 / data が NULL / 未接続 / Flash の失敗
bool store_game_setting(std::uint8_t index, std::uint16_t game_id, const std::uint8_t data[kGameDataBytes]);

}  // namespace flash_store

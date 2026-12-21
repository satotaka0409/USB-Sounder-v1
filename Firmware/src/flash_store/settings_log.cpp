// 設定ログ (音量・曲名・ゲーム設定) の外付け Flash への保存と読み出し。宣言は settings_log.hpp。
#include "settings_log.hpp"

#include <cstring>

#include "../chips/w25q16.hpp"
#include "../util/crc16.hpp"

namespace flash_store {
namespace {

constexpr std::uint32_t kBase = kSettingsBase;
constexpr std::uint32_t kBytes = kSettingsBytes;
constexpr std::uint8_t kVersion = 1;       // スロットのバージョン (オフセット 2)。異なるスロットは無効として読み飛ばす
constexpr std::uint8_t kEmptyVolume = 30;  // sound::kDefaultVolume と同じ。記録が無いときの音量
constexpr unsigned kNameOff = 6;           // スロット内の曲名の位置
constexpr unsigned kGameOff = 128;         // スロット内のゲーム設定の先頭の位置

static_assert(sizeof(GameSetting) == 2 + kGameDataBytes, "ゲーム設定は ID とデータ");
static_assert(kNameOff + kTrackNameBytes == kGameOff, "曲名の直後がゲーム設定");
static_assert(kGameOff + kGameSettingCount * kGameRecordBytes == kSettingsSlotBytes, "スロットは 512 バイト");
static_assert(kSettingsSlots == 128, "設定ログは 128 スロット");
static_assert(kBase + kBytes == 0x080000, "設定ログは 0x070000〜0x07FFFF");

bool g_attached = false;  // attach_settings で渡された W25Q16 の初期化結果
bool g_loaded = false;    // Flash から読み出し済みか (false なら次の load で読み直す)
bool g_have = false;      // 有効なスロットが 1 つでも見つかったか
std::uint16_t g_next = 0;  // 最後の有効スロットの次。kSettingsSlots なら使い切り
bool g_next_blank = true;  // g_next のスロットが消去済み (全バイト 0xFF) か
Settings g_cur;            // 最後に有効だった (または保存した) 設定のキャッシュ
std::uint8_t g_raw[kSettingsSlotBytes];  // スロット 1 つ分の読み書き用バッファ

// リトルエンディアンの 2 バイトを u16 に読む。
// 引数: p = 先頭 (2 バイト以上、NULL 不可)
// 戻り値: 読んだ値
std::uint16_t le16(const std::uint8_t *p) {
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

// スロットが消去済み (全バイトが 0xFF) か調べる。
// 引数: raw = スロットの内容 (kSettingsSlotBytes バイト、NULL 不可)
// 戻り値: true = すべて 0xFF、false = 1 バイトでも違う
bool is_blank(const std::uint8_t *raw) {
    for (unsigned i = 0; i < kSettingsSlotBytes; ++i) {
        if (raw[i] != 0xFF) return false;
    }
    return true;
}

// 設定を空の状態にする (曲名とゲーム設定をゼロにし、音量だけ指定値にする)。
// 引数: s = 出力 (初期化する設定)、volume = 設定する音量 (0〜100)
// 戻り値: なし
void clear_settings(Settings &s, std::uint8_t volume) {
    s.volume = volume;
    s.track_name_len = 0;
    std::memset(s.track_name, 0, sizeof s.track_name);
    std::memset(s.game, 0, sizeof s.game);
}

// 2 つの設定の内容が同じか比べる。曲名は有効長の分だけ比べる。
// 引数: a, b = 比べる設定
// 戻り値: true = 同じ、false = 違う
bool same(const Settings &a, const Settings &b) {
    if (a.volume != b.volume || a.track_name_len != b.track_name_len) return false;
    if (std::memcmp(a.track_name, b.track_name, a.track_name_len) != 0) return false;
    return std::memcmp(a.game, b.game, sizeof a.game) == 0;
}

// ゲーム 1 件の CRC16 (CCITT)。対象は ID 2 バイト (リトルエンディアン) のあとにデータ 20 バイト。
// 引数: id = ゲーム ID、data = データ (kGameDataBytes バイト、NULL 不可)
// 戻り値: CRC16
std::uint16_t game_crc(std::uint16_t id, const std::uint8_t data[kGameDataBytes]) {
    std::uint8_t covered[2 + kGameDataBytes];
    covered[0] = static_cast<std::uint8_t>(id);
    covered[1] = static_cast<std::uint8_t>(id >> 8);
    std::memcpy(covered + 2, data, kGameDataBytes);
    return util::crc16_ccitt(covered, sizeof covered);
}

// ゲーム 1 件をスロット内の形式 (ID 2 + CRC16 2 + データ 20、リトルエンディアン) に書き出す。
// 引数: p = 出力 (kGameRecordBytes バイト、NULL 不可)、g = 書き出すゲーム設定
// 戻り値: なし
void put_game(std::uint8_t *p, const GameSetting &g) {
    const std::uint16_t crc = game_crc(g.id, g.data);
    p[0] = static_cast<std::uint8_t>(g.id);
    p[1] = static_cast<std::uint8_t>(g.id >> 8);
    p[2] = static_cast<std::uint8_t>(crc);
    p[3] = static_cast<std::uint8_t>(crc >> 8);
    std::memcpy(p + 4, g.data, kGameDataBytes);
}

// CRC が合ったときだけ読み出す。合わなければ未使用 (ID 0、データ 0)。
// 引数: p = スロット内のゲーム 1 件 (kGameRecordBytes バイト、NULL 不可)、g = 出力 (読み出したゲーム設定)
// 戻り値: なし
void get_game(const std::uint8_t *p, GameSetting &g) {
    const std::uint16_t id = le16(p);
    const std::uint16_t crc = le16(p + 2);
    if (crc != game_crc(id, p + 4)) {
        g.id = 0;
        std::memset(g.data, 0, kGameDataBytes);
        return;
    }
    g.id = id;
    std::memcpy(g.data, p + 4, kGameDataBytes);
}

// スロットの CRC16 が一致し、読める範囲なら true。不一致は未使用。
// 引数: raw = スロットの内容 (kSettingsSlotBytes バイト、NULL 不可)、out = 出力 (戻り値が true のときだけ書き換える)
// 戻り値: true = 有効なスロット (CRC16・バージョン・音量 0〜100・曲名の長さが正しい)、false = 無効
bool decode(const std::uint8_t *raw, Settings &out) {
    const std::uint16_t expect = le16(raw);
    if (expect != util::crc16_ccitt(raw + 2, kSettingsSlotBytes - 2)) return false;
    if (raw[2] != kVersion) return false;
    if (raw[3] > 100) return false;
    const std::uint16_t name_len = le16(raw + 4);
    if (name_len > kTrackNameBytes) return false;
    out.volume = raw[3];
    out.track_name_len = name_len;
    std::memset(out.track_name, 0, sizeof out.track_name);
    std::memcpy(out.track_name, raw + kNameOff, name_len);
    for (unsigned i = 0; i < kGameSettingCount; ++i) {
        get_game(raw + kGameOff + i * kGameRecordBytes, out.game[i]);
    }
    return true;
}

// 設定をスロット 1 つ分の形式にして g_raw へ作る (先頭に CRC16、書き込みは行わない)。
// 引数: in = 符号化する設定 (track_name_len は kTrackNameBytes 以下であること)
// 戻り値: なし
void encode(const Settings &in) {
    std::memset(g_raw, 0, sizeof g_raw);
    g_raw[2] = kVersion;
    g_raw[3] = in.volume;
    g_raw[4] = static_cast<std::uint8_t>(in.track_name_len);
    g_raw[5] = static_cast<std::uint8_t>(in.track_name_len >> 8);
    std::memcpy(g_raw + kNameOff, in.track_name, in.track_name_len);
    for (unsigned i = 0; i < kGameSettingCount; ++i) {
        put_game(g_raw + kGameOff + i * kGameRecordBytes, in.game[i]);
    }
    const std::uint16_t crc = util::crc16_ccitt(g_raw + 2, kSettingsSlotBytes - 2);
    g_raw[0] = static_cast<std::uint8_t>(crc);
    g_raw[1] = static_cast<std::uint8_t>(crc >> 8);
}

// 設定ログを先頭スロットから順に読み、最後に有効だったスロットを g_cur に取り込む (初回だけ。以降は何もしない)。
// g_next / g_next_blank (次に書く場所) も決める。未接続のときは空の設定になる。
// 引数: volume_fallback = 有効なスロットが無いときの音量 (0〜100)
// 戻り値: なし
void load(std::uint8_t volume_fallback) {
    if (g_loaded) return;
    g_loaded = true;
    clear_settings(g_cur, volume_fallback);
    g_have = false;
    g_next = 0;
    g_next_blank = true;
    if (!g_attached) return;

    for (std::uint16_t i = 0; i < kSettingsSlots; ++i) {
        chips::w25q16::read(kBase + static_cast<std::uint32_t>(i) * kSettingsSlotBytes, g_raw, kSettingsSlotBytes);
        Settings got;
        if (decode(g_raw, got)) {
            g_cur = got;
            g_have = true;
            g_next = static_cast<std::uint16_t>(i + 1);
            g_next_blank = false;
        } else if (i == g_next) {
            g_next_blank = is_blank(g_raw);
        }
    }
}

// 設定ログ領域の全セクタを消去する。
// 引数: なし
// 戻り値: true = 全セクタ消去成功、false = どれかの消去に失敗 (途中まで消えている場合がある)
bool erase_log() {
    for (std::uint32_t off = 0; off < kBytes; off += chips::w25q16::kSectorSize) {
        if (!chips::w25q16::erase_sector(kBase + off)) return false;
    }
    return true;
}

// g_raw をスロット index へ書く。
// 引数: index = スロット番号 (0〜kSettingsSlots - 1)
// 戻り値: true = 書き込み成功、false = 失敗
bool write_at(std::uint16_t index) {
    const std::uint32_t addr = kBase + static_cast<std::uint32_t>(index) * kSettingsSlotBytes;
    return chips::w25q16::write(addr, g_raw, kSettingsSlotBytes);
}

// 設定を次の空きスロットへ追記し、キャッシュを更新する。空きが無い (または次が消去済みでない) ときは
// 全体を消去して先頭スロットから書く。
// 引数: in = 保存する設定
// 戻り値: true = 追記成功、false = 消去または書き込みに失敗
//         (消去失敗時は次回に読み直す。書き込み失敗時は次の追記を全体の消去から始める)
bool append(const Settings &in) {
    encode(in);
    std::uint16_t index = g_next;
    if (index >= kSettingsSlots || !g_next_blank) {
        if (!erase_log()) {
            g_loaded = false;  // 途中まで消えたかもしれないので、次は読み直す
            return false;
        }
        index = 0;
        encode(in);
    }
    if (!write_at(index)) {
        g_next = kSettingsSlots;
        g_next_blank = false;
        return false;
    }
    g_cur = in;
    g_have = true;
    g_next = static_cast<std::uint16_t>(index + 1);
    g_next_blank = false;
    if (g_next < kSettingsSlots) {
        chips::w25q16::read(kBase + static_cast<std::uint32_t>(g_next) * kSettingsSlotBytes, g_raw, kSettingsSlotBytes);
        g_next_blank = is_blank(g_raw);
    }
    return true;
}

// UTF-8 の先頭バイトから、その文字のバイト数を求める。
// 引数: lead = 文字の先頭バイト
// 戻り値: 文字のバイト数 (2〜4。先頭バイトとして不正な値は 1)
unsigned utf8_len(std::uint8_t lead) {
    if ((lead & 0xE0) == 0xC0) return 2;
    if ((lead & 0xF0) == 0xE0) return 3;
    if ((lead & 0xF8) == 0xF0) return 4;
    return 1;
}

// 曲名の上限に収める。切るときは UTF-8 の文字の途中で終わらせない
// 引数: utf8 = 曲名 (NULL 可)、len = バイト数
// 戻り値: 保存するバイト数 (0〜kTrackNameBytes。NULL / len が 0 のときは 0)
std::uint16_t fit_name(const char *utf8, std::uint16_t len) {
    if (utf8 == nullptr || len == 0) return 0;
    if (len <= kTrackNameBytes) return len;
    std::uint16_t n = kTrackNameBytes;
    std::uint16_t i = n;
    while (i > 0 && (static_cast<std::uint8_t>(utf8[i - 1]) & 0xC0) == 0x80) --i;
    if (i == 0) return 0;
    const unsigned need = utf8_len(static_cast<std::uint8_t>(utf8[i - 1]));
    if (static_cast<unsigned>(i - 1) + need > n) return static_cast<std::uint16_t>(i - 1);
    return n;
}

}  // namespace

void attach_settings(bool flash_ok) {
    g_attached = flash_ok;
    g_loaded = false;
}

void load_settings(Settings &out, std::uint8_t volume_fallback) {
    load(volume_fallback);
    out = g_cur;
}

bool store_settings(const Settings &in) {
    Settings copy = in;
    if (copy.volume > 100) copy.volume = 100;
    if (copy.track_name_len > kTrackNameBytes) copy.track_name_len = kTrackNameBytes;
    load(kEmptyVolume);
    if (!g_attached) return false;
    if (same(g_cur, copy)) return true;
    return append(copy);
}

std::uint8_t load_volume(std::uint8_t fallback) {
    load(fallback);
    return g_cur.volume;
}

bool store_volume(std::uint8_t percent) {
    if (percent > 100) percent = 100;
    load(kEmptyVolume);
    if (!g_attached) return false;
    if (g_cur.volume == percent) return true;
    Settings next = g_cur;
    next.volume = percent;
    return append(next);
}

bool store_track_name(const char *utf8, std::uint16_t len) {
    load(kEmptyVolume);
    if (!g_attached) return false;
    const std::uint16_t n = fit_name(utf8, len);
    if (g_cur.track_name_len == n && (n == 0 || std::memcmp(g_cur.track_name, utf8, n) == 0)) return true;
    Settings next = g_cur;
    next.track_name_len = n;
    std::memset(next.track_name, 0, sizeof next.track_name);
    if (n > 0) std::memcpy(next.track_name, utf8, n);
    return append(next);
}

bool store_game_setting(std::uint8_t index, std::uint16_t game_id, const std::uint8_t data[kGameDataBytes]) {
    if (index >= kGameSettingCount || data == nullptr) return false;
    load(kEmptyVolume);
    if (!g_attached) return false;
    if (g_cur.game[index].id == game_id && std::memcmp(g_cur.game[index].data, data, kGameDataBytes) == 0) return true;
    Settings next = g_cur;
    next.game[index].id = game_id;
    std::memcpy(next.game[index].data, data, kGameDataBytes);
    return append(next);
}

}  // namespace flash_store

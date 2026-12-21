// 外付け Flash の領域 (フォント / ゲーム) の検査・SD カードからの書き込み。宣言は flash_store.hpp。
#include "flash_store.hpp"

#include <cstring>

#include "../chips/w25q16.hpp"
#include "../game/game_format.hpp"
#include "../util/crc32.hpp"
#include "settings_log.hpp"

namespace flash_store {

using chips::w25q16::kSectorSize;

// Region の初期値は base, size, magic, magic_len, total_off, crc_off, file の順。
const Region kFont = {0x000000, kSettingsBase, {'A', '5', 'F', 'N'}, 4, 6, 10, "FONT.BIN"};
const Region kGame = {game::kFlashBase, game::kFlashSize, {'A', '5', 'G', 'M'}, 4, 8, 12, "GAME.BIN"};

static_assert(kSettingsBase + kSettingsBytes == game::kFlashBase, "設定ログの直後がゲーム領域");

namespace {

// リトルエンディアンの 4 バイトを u32 に読む。
// 引数: p = 先頭 (4 バイト以上、NULL 不可)
// 戻り値: 読んだ値
std::uint32_t le32(const std::uint8_t *p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

// ヘッダのマジックと、末尾 4 バイトに入っているヘッダ CRC32 (先頭 kHeaderBytes - 4 バイトが対象) を確認する。
// 引数: r = 領域、h = ヘッダ (kHeaderBytes バイト、NULL 不可)
// 戻り値: true = マジックと CRC32 が一致、false = 不一致
bool header_ok(const Region &r, const std::uint8_t *h) {
    if (std::memcmp(h, r.magic, r.magic_len) != 0) return false;
    return util::crc32_update(0, h, kHeaderBytes - 4) == le32(h + kHeaderBytes - 4);
}

// Flash の [base + 32, base + total) の CRC32 が expected と一致するか調べる。buf を作業用に使う。
// 引数: r = 領域、total = ヘッダを含む全体サイズ (バイト、kHeaderBytes より大きいこと)、
//       expected = 期待する CRC32、buf = 作業バッファ (kChunkBytes 以上)
// 戻り値: true = 一致、false = 不一致
bool flash_crc_matches(const Region &r, std::uint32_t total, std::uint32_t expected, std::uint8_t *buf) {
    std::uint32_t crc = 0;
    std::uint32_t addr = r.base + kHeaderBytes;
    for (std::uint32_t remaining = total - kHeaderBytes; remaining > 0;) {
        const std::uint32_t n = remaining < kChunkBytes ? remaining : kChunkBytes;
        chips::w25q16::read(addr, buf, n);
        crc = util::crc32_update(crc, buf, n);
        addr += n;
        remaining -= n;
    }
    return crc == expected;
}

// 開いたファイルを検証して領域へ書き込む本体。ヘッダは最後に書くので、途中で失敗しても領域は未書き込み扱いになる。
// 引数: r = 書き込み先の領域、f = 先頭を読み位置にした SD 上のファイル、buf = 作業バッファ (kChunkBytes 以上)
// 戻り値: Result (kOk = 成功。SD 読み出し失敗は kNoCard、内容不正は kBadFile、Flash 操作の失敗は kFlashFail)
Result write_open(const Region &r, file_sys::File &f, std::uint8_t *buf) {
    std::uint8_t h[kHeaderBytes];
    std::uint32_t n = 0;
    if (f.read(h, kHeaderBytes, n) != file_sys::Error::kOk) return Result::kNoCard;
    if (n != kHeaderBytes || !header_ok(r, h)) return Result::kBadFile;

    const std::uint32_t total = le32(h + r.total_off);
    const std::uint32_t data_crc = le32(h + r.crc_off);
    if (total <= kHeaderBytes || total > r.size || total != f.size()) return Result::kBadFile;

    // 1. SD 上のファイルが壊れていないか、消去を始める前に確認する
    std::uint32_t crc = 0;
    for (std::uint32_t remaining = total - kHeaderBytes; remaining > 0;) {
        const std::uint32_t want = remaining < kChunkBytes ? remaining : kChunkBytes;
        if (f.read(buf, want, n) != file_sys::Error::kOk || n != want) return Result::kNoCard;
        crc = util::crc32_update(crc, buf, want);
        remaining -= want;
    }
    if (crc != data_crc) return Result::kBadFile;

    // 2. 先頭セクタ (ヘッダ) から順に消去する
    for (std::uint32_t off = 0; off < total; off += kSectorSize) {
        if (!chips::w25q16::erase_sector(r.base + off)) return Result::kFlashFail;
    }

    // 3. ヘッダの後ろのデータを書く
    if (f.seek(kHeaderBytes) != file_sys::Error::kOk) return Result::kNoCard;
    std::uint32_t addr = r.base + kHeaderBytes;
    for (std::uint32_t remaining = total - kHeaderBytes; remaining > 0;) {
        const std::uint32_t want = remaining < kChunkBytes ? remaining : kChunkBytes;
        if (f.read(buf, want, n) != file_sys::Error::kOk || n != want) return Result::kNoCard;
        if (!chips::w25q16::write(addr, buf, want)) return Result::kFlashFail;
        addr += want;
        remaining -= want;
    }

    // 4. 読み戻して CRC32 を照合し、成功したときだけ最後にヘッダを書く
    if (!flash_crc_matches(r, total, data_crc, buf)) return Result::kFlashFail;
    if (!chips::w25q16::write(r.base, h, kHeaderBytes)) return Result::kFlashFail;
    return present(r) ? Result::kOk : Result::kFlashFail;
}

}  // namespace

bool present(const Region &region) {
    std::uint8_t h[kHeaderBytes];
    chips::w25q16::read(region.base, h, kHeaderBytes);
    return header_ok(region, h);
}

Result write_from_sd(const Region &region, file_sys::Fat32 &fs, std::uint8_t *buf) {
    file_sys::File f;
    const file_sys::Error e = fs.open(region.file, file_sys::kOpenRead, f);
    if (e == file_sys::Error::kNotFound) return Result::kNoFile;
    if (e != file_sys::Error::kOk) return Result::kNoCard;
    const Result r = write_open(region, f, buf);
    f.close();
    return r;
}

bool erase_header(const Region &region) {
    return chips::w25q16::erase_sector(region.base);
}

}  // namespace flash_store

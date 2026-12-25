// FAT32 + VFAT と exFAT (読み込みのみ) のファイルシステムの実装 (fat32.hpp)。
// 仕様: Microsoft FAT32 File System Specification (BPB / FSInfo / ディレクトリエントリ / LFN) と
//       Microsoft exFAT File System Specification (ブートセクタ / FAT / ディレクトリエントリセット) に従う。

#include "fat32.hpp"

#include <cstring>

namespace file_sys {
namespace {

constexpr std::uint32_t kFatMask = 0x0FFFFFFF;  // FAT エントリの有効 28 ビット
constexpr std::uint32_t kEocMin = 0x0FFFFFF8;  // これ以上はクラスタチェーンの終端
constexpr std::uint32_t kEoc = 0x0FFFFFFF;     // チェーン終端として書く値

// ディレクトリエントリの属性 (オフセット 11) と、その他の定数
constexpr std::uint8_t kAttrDir = 0x10;
constexpr std::uint8_t kAttrVolume = 0x08;
constexpr std::uint8_t kAttrLfn = 0x0F;     // LFN エントリ (読み取り専用 + 隠し + システム + ボリューム)
constexpr std::uint8_t kLfnLast = 0x40;     // LFN の順序番号 (オフセット 0) の「最終エントリ」ビット
constexpr std::uint8_t kDeleted = 0xE5;     // 削除済みエントリの先頭バイト

constexpr std::uint16_t kDefaultDate = 0x5821;  // 2024-01-01 (RTC が無いため固定)
constexpr std::uint32_t kMinClusters = 65525;   // これ未満は FAT32 と認められない
constexpr std::uint32_t kPartStart = 2048;      // パーティション先頭 (1MB アライメント)
constexpr std::uint32_t kReserved = 32;         // 予約セクタ数
constexpr unsigned kEntrySize = 32;  // ディレクトリエントリのバイト数
constexpr unsigned kEntriesPerSector = kSectorSize / kEntrySize;

// LFN エントリ内で 13 文字が置かれるバイト位置
constexpr std::uint8_t kLfnOffsets[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};

// exFAT のディレクトリエントリ種別 (オフセット 0) と定数
constexpr std::uint8_t kExBitmap = 0x81;     // 割り当てビットマップ
constexpr std::uint8_t kExFile = 0x85;       // File (エントリセットの先頭)
constexpr std::uint8_t kExStream = 0xC0;     // Stream Extension
constexpr std::uint8_t kExName = 0xC1;       // File Name (15 文字ずつ)
constexpr std::uint8_t kExInUse = 0x80;      // 種別の「使用中」ビット
constexpr std::uint8_t kExSecondary = 0x40;  // 種別の「2 次エントリ」ビット
constexpr std::uint8_t kExNoFatChain = 0x02;  // Stream の GeneralSecondaryFlags: クラスタが連続 (FAT を使わない)
constexpr std::uint16_t kExAttrDir = 0x10;   // File の FileAttributes: ディレクトリ
constexpr std::uint32_t kExBadMin = 0xFFFFFFF7;  // これ以上は不良クラスタ / チェーン終端
constexpr std::uint32_t kExMaxClusters = kEocMin - 2;  // fat_get() で kEocMin 以上を終端扱いにするための上限

// リトルエンディアンの 16bit 値を読む。
// 引数: p = 2 バイト以上の読み出し元
// 戻り値: 読んだ値
std::uint16_t get16(const std::uint8_t *p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }

// リトルエンディアンの 32bit 値を読む。
// 引数: p = 4 バイト以上の読み出し元
// 戻り値: 読んだ値
std::uint32_t get32(const std::uint8_t *p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

// リトルエンディアンで 16bit 値を書く。
// 引数: p = 2 バイト以上の書き込み先 (出力)、v = 書く値
// 戻り値: なし
void put16(std::uint8_t *p, std::uint16_t v) {
    p[0] = static_cast<std::uint8_t>(v);
    p[1] = static_cast<std::uint8_t>(v >> 8);
}

// リトルエンディアンで 32bit 値を書く。
// 引数: p = 4 バイト以上の書き込み先 (出力)、v = 書く値
// 戻り値: なし
void put32(std::uint8_t *p, std::uint32_t v) {
    put16(p, static_cast<std::uint16_t>(v));
    put16(p + 2, static_cast<std::uint16_t>(v >> 16));
}

// リトルエンディアンの 64bit 値を読み、32bit に収まらなければ 0xFFFFFFFF に頭打ちにする (exFAT の長さ用)。
// 引数: p = 8 バイト以上の読み出し元
// 戻り値: 読んだ値 (最大 0xFFFFFFFF)
std::uint32_t get64_sat(const std::uint8_t *p) {
    return get32(p + 4) != 0 ? 0xFFFFFFFFu : get32(p);
}

// UTF-8 を UTF-16 に変換する。
// 引数: s = NUL 終端の UTF-8 文字列、out = 変換結果 (出力。NUL は付けない)、max = out の最大文字数
// 戻り値: 変換後の文字数 (不正な UTF-8 または max を超えるときは -1)
int utf8_to_utf16(const char *s, char16_t *out, unsigned max) {
    unsigned n = 0;
    while (*s) {
        const std::uint8_t b = static_cast<std::uint8_t>(*s++);
        std::uint32_t cp;
        unsigned need;
        if (b < 0x80) {
            cp = b;
            need = 0;
        } else if ((b & 0xE0) == 0xC0) {
            cp = b & 0x1F;
            need = 1;
        } else if ((b & 0xF0) == 0xE0) {
            cp = b & 0x0F;
            need = 2;
        } else if ((b & 0xF8) == 0xF0) {
            cp = b & 0x07;
            need = 3;
        } else {
            return -1;
        }
        for (unsigned k = 0; k < need; ++k) {
            const std::uint8_t c = static_cast<std::uint8_t>(*s);
            if ((c & 0xC0) != 0x80) return -1;
            cp = (cp << 6) | (c & 0x3F);
            ++s;
        }
        if (cp > 0x10FFFF) return -1;
        if (cp >= 0x10000) {
            if (n + 2 > max) return -1;
            cp -= 0x10000;
            out[n++] = static_cast<char16_t>(0xD800 + (cp >> 10));
            out[n++] = static_cast<char16_t>(0xDC00 + (cp & 0x3FF));
        } else {
            if (n + 1 > max) return -1;
            out[n++] = static_cast<char16_t>(cp);
        }
    }
    return static_cast<int>(n);
}

// UTF-16 を UTF-8 に変換する (サロゲートペア対応)。
// 引数: in = UTF-16 文字列、len = in の文字数、out = 変換結果 (出力。必ず NUL 終端)、
//       max = out のバイト数 (NUL を含む。入り切らない文字以降は切り捨てる)
// 戻り値: なし
void utf16_to_utf8(const char16_t *in, unsigned len, char *out, unsigned max) {
    unsigned o = 0;
    for (unsigned i = 0; i < len; ++i) {
        std::uint32_t cp = in[i];
        if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < len && in[i + 1] >= 0xDC00 && in[i + 1] < 0xE000) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (in[i + 1] - 0xDC00);
            ++i;
        }
        const unsigned bytes = cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
        if (o + bytes + 1 > max) break;
        if (bytes == 1) {
            out[o++] = static_cast<char>(cp);
        } else if (bytes == 2) {
            out[o++] = static_cast<char>(0xC0 | (cp >> 6));
            out[o++] = static_cast<char>(0x80 | (cp & 0x3F));
        } else if (bytes == 3) {
            out[o++] = static_cast<char>(0xE0 | (cp >> 12));
            out[o++] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out[o++] = static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out[o++] = static_cast<char>(0xF0 | (cp >> 18));
            out[o++] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out[o++] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out[o++] = static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    out[o] = '\0';
}

// ASCII の英小文字を大文字にする (名前比較用)。
// 引数: c = UTF-16 の 1 文字
// 戻り値: 大文字にした文字 (英小文字以外はそのまま)
char16_t fold(char16_t c) { return (c >= u'a' && c <= u'z') ? static_cast<char16_t>(c - 32) : c; }

// 2 つの UTF-16 名が等しいか、ASCII の大文字小文字を区別せずに比べる。
// 引数: a = 1 つ目の名前、la = a の文字数、b = 2 つ目の名前、lb = b の文字数
// 戻り値: true = 等しい
bool name_eq(const char16_t *a, unsigned la, const char16_t *b, unsigned lb) {
    if (la != lb) return false;
    for (unsigned i = 0; i < la; ++i) {
        if (fold(a[i]) != fold(b[i])) return false;
    }
    return true;
}

// 短縮名 (8.3) のチェックサム。LFN エントリと対応付けるために使う。
// 引数: s11 = 短縮名 (空白詰め 11 バイト)
// 戻り値: チェックサム (LFN エントリのオフセット 13 に入る値)
std::uint8_t short_checksum(const std::uint8_t *s11) {
    std::uint8_t sum = 0;
    for (int i = 0; i < 11; ++i) sum = static_cast<std::uint8_t>(((sum & 1) << 7) + (sum >> 1) + s11[i]);
    return sum;
}

// 短縮名 11 バイトを "NAME.EXT" の UTF-16 に戻す。ntres は e[12] の小文字フラグ。
// 引数: s11 = 短縮名 (空白詰め 11 バイト)、ntres = 小文字フラグ (0x08 = 本体、0x10 = 拡張子を小文字にする)、
//       out = 結果 (出力。最大 12 文字。NUL は付けない)
// 戻り値: out の文字数
unsigned decode_short(const std::uint8_t *s11, std::uint8_t ntres, char16_t *out) {
    unsigned n = 0;
    for (int i = 0; i < 8 && s11[i] != ' '; ++i) {
        char16_t c = s11[i];
        if (i == 0 && c == 0x05) c = 0xE5;
        if ((ntres & 0x08) && c >= u'A' && c <= u'Z') c = static_cast<char16_t>(c + 32);
        out[n++] = c;
    }
    if (s11[8] != ' ') {
        out[n++] = u'.';
        for (int i = 8; i < 11 && s11[i] != ' '; ++i) {
            char16_t c = s11[i];
            if ((ntres & 0x10) && c >= u'A' && c <= u'Z') c = static_cast<char16_t>(c + 32);
            out[n++] = c;
        }
    }
    return n;
}

// 8.3 の短縮名にそのまま使える文字か調べる (英大文字・数字・一部の記号)。
// 引数: c = UTF-16 の 1 文字 (英小文字は呼び出し側で大文字にしておく)
// 戻り値: true = 使える
bool is_short_char(char16_t c) {
    if ((c >= u'A' && c <= u'Z') || (c >= u'0' && c <= u'9')) return true;
    return c < 0x80 && std::strchr("$%'-_@~`!(){}^#&", static_cast<char>(c)) != nullptr && c != 0;
}

// LFN の名前に使える文字か調べる (制御文字と " * / : < > ? \ | は不可)。
// 引数: c = UTF-16 の 1 文字
// 戻り値: true = 使える
bool is_lfn_char_ok(char16_t c) {
    if (c < 0x20) return false;
    return !(c < 0x80 && std::strchr("\"*/:<>?\\|", static_cast<char>(c)) != nullptr);
}

// UTF-16 名から 8.3 の短縮名を作る (本体 8 文字 + 拡張子 3 文字。使えない文字は '_'、英小文字は大文字)。
// 引数: name = UTF-16 の名前、n = name の文字数、s11 = 短縮名 (出力。空白詰め 11 バイト)、
//       lossy = 変換で情報が落ちた (末尾に ~N が必要) とき true (出力)、need_lfn = LFN エントリが必要なとき true (出力)
// 戻り値: なし
void make_short(const char16_t *name, unsigned n, std::uint8_t *s11, bool &lossy, bool &need_lfn) {
    std::memset(s11, ' ', 11);
    lossy = false;
    bool has_lower = false;

    unsigned start = 0;
    while (start < n && name[start] == u'.') {
        ++start;
        lossy = true;
    }
    int dot = -1;
    for (unsigned i = start; i < n; ++i) {
        if (name[i] == u'.') dot = static_cast<int>(i);
    }
    const unsigned base_end = dot >= 0 ? static_cast<unsigned>(dot) : n;

    auto put = [&](unsigned i, unsigned &count, unsigned limit, unsigned offset) {
        char16_t c = name[i];
        if (c == u' ' || c == u'.') {
            lossy = true;
            return;
        }
        if (c >= u'a' && c <= u'z') {
            has_lower = true;
            c = static_cast<char16_t>(c - 32);
        }
        if (!is_short_char(c)) {
            c = u'_';
            lossy = true;
        }
        if (count >= limit) {
            lossy = true;
            return;
        }
        s11[offset + count++] = static_cast<std::uint8_t>(c);
    };

    unsigned bi = 0, ei = 0;
    for (unsigned i = start; i < base_end; ++i) put(i, bi, 8, 0);
    if (dot >= 0) {
        for (unsigned i = static_cast<unsigned>(dot) + 1; i < n; ++i) put(i, ei, 3, 8);
    }
    if (bi == 0) {
        s11[0] = '_';
        lossy = true;
    }
    if (s11[0] == kDeleted) s11[0] = 0x05;
    need_lfn = lossy || has_lower;
}

// 32 バイトの短縮名エントリを組み立てる (作成・更新・アクセス日付は kDefaultDate、時刻は 0)。
// 引数: e = エントリの書き込み先 (出力、32 バイト)、s11 = 短縮名 (11 バイト)、attr = 属性バイト、
//       cluster = 先頭クラスタ、size = ファイルサイズ (バイト)
// 戻り値: なし
void fill_short_entry(std::uint8_t *e, const std::uint8_t *s11, std::uint8_t attr, std::uint32_t cluster,
                      std::uint32_t size) {
    std::memset(e, 0, kEntrySize);
    std::memcpy(e, s11, 11);
    e[11] = attr;
    put16(e + 16, kDefaultDate);
    put16(e + 18, kDefaultDate);
    put16(e + 20, static_cast<std::uint16_t>(cluster >> 16));
    put16(e + 24, kDefaultDate);
    put16(e + 26, static_cast<std::uint16_t>(cluster));
    put32(e + 28, size);
}

// ブートセクタが FAT32 の BPB として妥当か調べる (署名 0xAA55、512B セクタ、クラスタ当たりのセクタ数が 2 の冪、
// FATSz16 = 0 かつ FATSz32 != 0、オフセット 82 が "FAT32")。
// 引数: b = セクタの内容 (512 バイト)
// 戻り値: true = FAT32 のブートセクタ
bool is_fat32_boot_sector(const std::uint8_t *b) {
    if (get16(b + 510) != 0xAA55) return false;
    if (get16(b + 11) != kSectorSize) return false;
    const std::uint8_t spc = b[13];
    if (spc == 0 || (spc & (spc - 1)) != 0) return false;
    if (get16(b + 22) != 0 || get32(b + 36) == 0) return false;
    return std::memcmp(b + 82, "FAT32", 5) == 0;
}

// ブートセクタが exFAT として妥当か調べる (署名 0xAA55、FileSystemName "EXFAT   "、512B セクタ、
// クラスタは 32MB 以下、FAT は 1 または 2 面)。
// 引数: b = セクタの内容 (512 バイト)
// 戻り値: true = exFAT のブートセクタ
bool is_exfat_boot_sector(const std::uint8_t *b) {
    if (get16(b + 510) != 0xAA55) return false;
    if (std::memcmp(b + 3, "EXFAT   ", 8) != 0) return false;
    if (b[108] != 9) return false;  // BytesPerSectorShift: 512B のみ対応
    if (b[109] > 16) return false;  // SectorsPerClusterShift: 9 + 16 = 32MB まで
    return b[110] == 1 || b[110] == 2;
}

// dev の [lba, lba+count) をゼロ埋めする。
// 引数: dev = 書き込み先、buf = 512 バイトの作業領域 (出力。内容は 0 になる)、lba = 先頭セクタ、count = セクタ数
// 戻り値: true = 成功、false = 書き込み失敗
bool zero_range(BlockDevice &dev, std::uint8_t *buf, std::uint32_t lba, std::uint32_t count) {
    std::memset(buf, 0, kSectorSize);
    for (std::uint32_t i = 0; i < count; ++i) {
        if (!dev.write_sector(lba + i, buf)) return false;
    }
    return true;
}

}  // namespace

// ---------------------------------------------------------------------------
// File / Dir
// ---------------------------------------------------------------------------

Error File::read(void *buf, std::uint32_t len, std::uint32_t &n) {
    n = 0;
    return fs_ ? fs_->file_read(*this, buf, len, n) : Error::kInvalidArg;
}

Error File::write(const void *buf, std::uint32_t len, std::uint32_t &n) {
    n = 0;
    return fs_ ? fs_->file_write(*this, buf, len, n) : Error::kInvalidArg;
}

Error File::seek(std::uint32_t pos) {
    if (!fs_ || pos > size_) return Error::kInvalidArg;
    pos_ = pos;
    return Error::kOk;
}

Error File::flush() {
    if (!fs_) return Error::kInvalidArg;
    const Error e = fs_->file_flush(*this);
    return e != Error::kOk ? e : fs_->flush_cache();
}

Error File::close() {
    if (!fs_) return Error::kOk;
    const Error e = flush();
    fs_ = nullptr;
    return e;
}

Error Dir::read(FileInfo &info) {
    if (!fs_) return Error::kInvalidArg;
    Fat32::Entry ent;
    for (;;) {
        const Error e = fs_->scan_next(cur_, ent);
        if (e != Error::kOk) return e;
        const bool dot = ent.name_len == 1 && ent.name[0] == u'.';
        const bool dotdot = ent.name_len == 2 && ent.name[0] == u'.' && ent.name[1] == u'.';
        if (dot || dotdot) continue;
        utf16_to_utf8(ent.name, ent.name_len, info.name, sizeof info.name);
        info.size = ent.size;
        info.is_dir = (ent.attr & kAttrDir) != 0;
        return Error::kOk;
    }
}

// ---------------------------------------------------------------------------
// セクタキャッシュ / FAT
// ---------------------------------------------------------------------------

std::uint8_t *Fat32::load(std::uint32_t lba) {
    if (lba == cache_lba_) return cache_;
    if (flush_cache() != Error::kOk) return nullptr;
    if (!dev_->read_sector(lba, cache_)) {
        cache_lba_ = kNoIndex;
        return nullptr;
    }
    cache_lba_ = lba;
    return cache_;
}

Error Fat32::flush_cache() {
    if (!dirty_) return Error::kOk;
    if (!dev_->write_sector(cache_lba_, cache_)) return Error::kIo;
    // FAT 領域なら全ての FAT 面へ同じ内容を書く
    if (cache_lba_ >= fat_lba_ && cache_lba_ < fat_lba_ + fat_size_) {
        for (unsigned k = 1; k < num_fats_; ++k) {
            if (!dev_->write_sector(cache_lba_ + k * fat_size_, cache_)) return Error::kIo;
        }
    }
    dirty_ = false;
    return Error::kOk;
}

Error Fat32::fat_get(std::uint32_t c, std::uint32_t &next) {
    if (c < 2 || c >= cluster_count_ + 2) return Error::kBadFs;
    std::uint8_t *p = load(fat_lba_ + (c * 4) / kSectorSize);
    if (!p) return Error::kIo;
    const std::uint32_t v = get32(p + (c * 4) % kSectorSize);
    if (exfat_) {
        next = v >= kExBadMin ? kEoc : v;  // exFAT の FAT は 32 ビットすべて有効
    } else {
        next = v & kFatMask;
    }
    return Error::kOk;
}

Error Fat32::fat_set(std::uint32_t c, std::uint32_t value) {
    if (c < 2 || c >= cluster_count_ + 2) return Error::kBadFs;
    std::uint8_t *p = load(fat_lba_ + (c * 4) / kSectorSize);
    if (!p) return Error::kIo;
    std::uint8_t *q = p + (c * 4) % kSectorSize;
    put32(q, (get32(q) & ~kFatMask) | (value & kFatMask));  // 上位 4 ビットは保持
    mark_dirty();
    return Error::kOk;
}

Error Fat32::alloc_cluster(std::uint32_t &c) {
    for (std::uint32_t i = 0; i < cluster_count_; ++i) {
        const std::uint32_t cand = 2 + (next_free_ - 2 + i) % cluster_count_;
        std::uint32_t v;
        Error e = fat_get(cand, v);
        if (e != Error::kOk) return e;
        if (v != 0) continue;
        e = fat_set(cand, kEoc);
        if (e != Error::kOk) return e;
        next_free_ = cand + 1 < cluster_count_ + 2 ? cand + 1 : 2;
        c = cand;
        return Error::kOk;
    }
    return Error::kNoSpace;
}

Error Fat32::free_chain(std::uint32_t c) {
    while (c >= 2 && c < cluster_count_ + 2) {
        std::uint32_t next;
        Error e = fat_get(c, next);
        if (e != Error::kOk) return e;
        e = fat_set(c, 0);
        if (e != Error::kOk) return e;
        if (c < next_free_) next_free_ = c;
        c = next;
    }
    return Error::kOk;
}

Error Fat32::zero_cluster(std::uint32_t c) {
    Error e = flush_cache();
    if (e != Error::kOk) return e;
    drop_cache();
    std::memset(cache_, 0, kSectorSize);
    for (unsigned i = 0; i < spc_; ++i) {
        if (!dev_->write_sector(cluster_lba(c) + i, cache_)) return Error::kIo;
    }
    return Error::kOk;
}

// ---------------------------------------------------------------------------
// ディレクトリ
// ---------------------------------------------------------------------------

void Fat32::dir_seek(DirCursor &c, std::uint32_t first, std::uint32_t index, std::uint32_t contig) const {
    c.first = first;
    c.cluster = first;
    c.cl_idx = 0;
    c.index = index;
    c.contig = contig;
}

// カーソル位置のエントリ (32 バイト) を指すポインタを返す。次のキャッシュ操作まで有効。
// extend=true ならチェーン末尾でクラスタを追加する。末尾で追加しない場合は kNotFound
Error Fat32::dir_entry(DirCursor &c, bool extend, std::uint8_t *&e) {
    const std::uint32_t per_cluster = spc_ * kEntriesPerSector;
    const std::uint32_t want = c.index / per_cluster;
    while (c.cl_idx < want) {
        std::uint32_t next;
        if (c.contig) {
            if (c.cl_idx + 1 >= c.contig) return Error::kNotFound;  // exFAT の連続ディレクトリの末尾
            next = c.cluster + 1;
        } else {
            Error err = fat_get(c.cluster, next);
            if (err != Error::kOk) return err;
            if (next >= kEocMin) {
                if (!extend) return Error::kNotFound;
                err = alloc_cluster(next);
                if (err != Error::kOk) return err;
                err = zero_cluster(next);
                if (err != Error::kOk) return err;
                err = fat_set(c.cluster, next);
                if (err != Error::kOk) return err;
            }
        }
        if (next < 2 || next >= cluster_count_ + 2) return Error::kBadFs;
        c.cluster = next;
        ++c.cl_idx;
    }
    const std::uint32_t in_cluster = c.index % per_cluster;
    std::uint8_t *p = load(cluster_lba(c.cluster) + in_cluster / kEntriesPerSector);
    if (!p) return Error::kIo;
    e = p + (in_cluster % kEntriesPerSector) * kEntrySize;
    return Error::kOk;
}

// 次の有効エントリ (LFN 結合済み) を読む。終端は kNotFound
Error Fat32::scan_next(DirCursor &c, Entry &out) {
    if (exfat_) return scan_next_exfat(c, out);
    bool have = false;
    std::uint8_t chk = 0, expect = 0, total = 0;
    std::uint32_t lfn_start = 0;

    for (;;) {
        std::uint8_t *e;
        const Error err = dir_entry(c, false, e);
        if (err != Error::kOk) return err;
        if (e[0] == 0) return Error::kNotFound;  // 以降は未使用
        const std::uint32_t idx = c.index++;

        if (e[0] == kDeleted) {
            have = false;
            continue;
        }
        const std::uint8_t attr = e[11];
        if ((attr & 0x3F) == kAttrLfn) {
            // LFN エントリは最終 (番号が最大) のものが先に並ぶ。順序番号とチェックサムが続くかを確認しながら名前を集める
            const std::uint8_t ord = e[0];
            const std::uint8_t seq = ord & 0x3F;
            if (ord & kLfnLast) {
                have = seq >= 1 && seq * 13 <= kNameBuf;
                total = expect = seq;
                chk = e[13];
                lfn_start = idx;
                if (have) std::memset(out.name, 0, sizeof out.name);
            } else if (!have || seq != expect || e[13] != chk) {
                have = false;
                continue;
            }
            if (!have) continue;
            for (unsigned i = 0; i < 13; ++i) out.name[(seq - 1) * 13 + i] = get16(e + kLfnOffsets[i]);
            --expect;
            continue;
        }
        if (attr & kAttrVolume) {
            have = false;
            continue;
        }

        std::memcpy(out.short11, e, 11);
        out.attr = attr;
        out.cluster = (static_cast<std::uint32_t>(get16(e + 20)) << 16) | get16(e + 26);
        out.size = get32(e + 28);
        out.contig = 0;
        out.short_index = idx;
        // 直前の LFN が最後まで揃い、チェックサムも一致したときだけその名前を使う。それ以外は短縮名から復元する
        if (have && expect == 0 && short_checksum(e) == chk) {
            unsigned n = 0;
            const unsigned max = total * 13u < 255u ? total * 13u : 255u;
            while (n < max && out.name[n] != 0) ++n;
            out.name_len = static_cast<std::uint16_t>(n);
            out.start_index = lfn_start;
        } else {
            out.name_len = static_cast<std::uint16_t>(decode_short(e, e[12], out.name));
            out.start_index = idx;
        }
        return Error::kOk;
    }
}

Error Fat32::scan_next_exfat(DirCursor &c, Entry &out) {
    for (;;) {
        std::uint8_t *e;
        Error err = dir_entry(c, false, e);
        if (err != Error::kOk) return err;
        if (e[0] == 0) return Error::kNotFound;  // 以降は未使用
        const std::uint32_t idx = c.index++;
        if (e[0] != kExFile) continue;  // 削除済み・ビットマップ・アップケース表・ラベルなどは飛ばす

        const unsigned secondary = e[1];
        const bool is_dir = (get16(e + 4) & kExAttrDir) != 0;
        if (secondary < 2) continue;  // Stream と File Name が最低 1 つずつ必要

        // Stream Extension (エントリセットの 2 番目)。崩れていればこの位置から探し直す
        err = dir_entry(c, false, e);
        if (err != Error::kOk) return err;
        if (e[0] != kExStream) continue;
        ++c.index;
        const std::uint8_t flags = e[1];
        const unsigned name_len = e[3];
        const std::uint32_t valid = get64_sat(e + 8);
        const std::uint32_t first = get32(e + 20);
        const std::uint32_t data_len = get64_sat(e + 24);

        // File Name を集める。その後ろにあるベンダー拡張などの 2 次エントリは読み飛ばす
        unsigned got = 0;
        bool ok = true;
        for (unsigned k = 1; k < secondary; ++k) {
            err = dir_entry(c, false, e);
            if (err != Error::kOk) return err;
            if ((e[0] & (kExInUse | kExSecondary)) != (kExInUse | kExSecondary)) {
                ok = false;
                break;
            }
            ++c.index;
            if (e[0] != kExName) continue;
            for (unsigned i = 0; i < 15 && got < name_len && got < kNameBuf; ++i) out.name[got++] = get16(e + 2 + 2 * i);
        }
        if (!ok || name_len == 0 || got < name_len) continue;

        std::memset(out.short11, ' ', sizeof out.short11);
        out.name_len = static_cast<std::uint16_t>(got);
        out.attr = is_dir ? kAttrDir : 0;
        out.cluster = first;
        out.size = is_dir ? 0 : (valid < data_len ? valid : data_len);
        out.contig = 0;
        if ((flags & kExNoFatChain) && first != 0) {
            const std::uint32_t cluster_bytes = spc_ * kSectorSize;
            out.contig = data_len / cluster_bytes + (data_len % cluster_bytes ? 1 : 0);
            if (out.contig == 0) out.contig = 1;
        }
        out.start_index = idx;
        out.short_index = idx;
        return Error::kOk;
    }
}

Error Fat32::find(std::uint32_t dir, std::uint32_t dir_contig, const char16_t *name, unsigned len, Entry &out) {
    DirCursor c;
    dir_seek(c, dir, 0, dir_contig);
    for (;;) {
        const Error e = scan_next(c, out);
        if (e != Error::kOk) return e;
        if (name_eq(out.name, out.name_len, name, len)) return Error::kOk;
        // 長い名前を持つエントリでも 8.3 の別名で指定できる
        char16_t alias[13];
        const unsigned an = decode_short(out.short11, 0, alias);
        if (name_eq(alias, an, name, len)) return Error::kOk;
    }
}

Error Fat32::short_exists(std::uint32_t dir, const std::uint8_t *short11, bool &exists) {
    exists = false;
    DirCursor c;
    dir_seek(c, dir, 0);
    for (;;) {
        std::uint8_t *e;
        const Error err = dir_entry(c, false, e);
        if (err == Error::kNotFound) return Error::kOk;
        if (err != Error::kOk) return err;
        if (e[0] == 0) return Error::kOk;
        ++c.index;
        if (e[0] == kDeleted || (e[11] & 0x3F) == kAttrLfn) continue;
        if (std::memcmp(e, short11, 11) == 0) {
            exists = true;
            return Error::kOk;
        }
    }
}

Error Fat32::dir_is_empty(std::uint32_t cluster, bool &empty) {
    empty = true;
    DirCursor c;
    dir_seek(c, cluster, 0);
    Entry ent;
    for (;;) {
        const Error e = scan_next(c, ent);
        if (e == Error::kNotFound) return Error::kOk;
        if (e != Error::kOk) return e;
        const bool dot = ent.name_len == 1 && ent.name[0] == u'.';
        const bool dotdot = ent.name_len == 2 && ent.name[0] == u'.' && ent.name[1] == u'.';
        if (!dot && !dotdot) {
            empty = false;
            return Error::kOk;
        }
    }
}

// parent に leaf (UTF-8) のエントリを作る。必要なら LFN エントリも作る
Error Fat32::create_entry(std::uint32_t parent, const char *leaf, std::uint8_t attr, std::uint32_t cluster,
                          Entry &out) {
    const int ni = utf8_to_utf16(leaf, out.name, 255);
    if (ni <= 0) return Error::kInvalidName;
    const unsigned n = static_cast<unsigned>(ni);
    for (unsigned i = 0; i < n; ++i) {
        if (!is_lfn_char_ok(out.name[i])) return Error::kInvalidName;
    }
    if (out.name[n - 1] == u' ' || out.name[n - 1] == u'.') return Error::kInvalidName;

    std::uint8_t s11[11];
    bool lossy, need_lfn;
    make_short(out.name, n, s11, lossy, need_lfn);

    bool exists;
    Error err = short_exists(parent, s11, exists);
    if (err != Error::kOk) return err;
    if (exists || lossy) {
        // 衝突 / 情報欠落があるので "BASE~N.EXT" 形式にする
        unsigned base_len = 0;
        while (base_len < 8 && s11[base_len] != ' ') ++base_len;
        std::uint8_t cand[11];
        for (std::uint32_t t = 1; t < 1000000; ++t) {
            char digits[8];
            unsigned d = 0;
            for (std::uint32_t v = t; v; v /= 10) digits[d++] = static_cast<char>('0' + v % 10);
            const unsigned keep = base_len < 7 - d ? base_len : 7 - d;
            std::memcpy(cand, s11, 11);
            std::memset(cand, ' ', 8);
            std::memcpy(cand, s11, keep);
            cand[keep] = '~';
            for (unsigned k = 0; k < d; ++k) cand[keep + 1 + k] = static_cast<std::uint8_t>(digits[d - 1 - k]);
            err = short_exists(parent, cand, exists);
            if (err != Error::kOk) return err;
            if (!exists) break;
            if (t == 999999) return Error::kNoSpace;
        }
        std::memcpy(s11, cand, 11);
        need_lfn = true;
    }

    const unsigned lfn_n = need_lfn ? (n + 12) / 13 : 0;
    const unsigned needed = lfn_n + 1;

    // 連続した空きエントリを探す (ディレクトリ末尾なら拡張する)
    DirCursor c;
    dir_seek(c, parent, 0);
    DirCursor run;
    unsigned run_len = 0;
    while (run_len < needed) {
        const DirCursor here = c;
        std::uint8_t *e;
        err = dir_entry(c, true, e);
        if (err != Error::kOk) return err == Error::kNotFound ? Error::kNoSpace : err;
        const bool is_free = e[0] == 0 || e[0] == kDeleted;
        ++c.index;
        if (is_free) {
            if (run_len == 0) run = here;
            ++run_len;
        } else {
            run_len = 0;
        }
    }

    const std::uint8_t chk = short_checksum(s11);
    DirCursor w = run;
    const std::uint32_t first_index = run.index;
    for (unsigned k = lfn_n; k >= 1; --k) {
        std::uint8_t *e;
        err = dir_entry(w, true, e);
        if (err != Error::kOk) return err;
        std::memset(e, 0, kEntrySize);
        e[0] = static_cast<std::uint8_t>(k | (k == lfn_n ? kLfnLast : 0));
        e[11] = kAttrLfn;
        e[13] = chk;
        for (unsigned i = 0; i < 13; ++i) {
            const unsigned ci = (k - 1) * 13 + i;
            const std::uint16_t ch = ci < n ? out.name[ci] : (ci == n ? 0x0000 : 0xFFFF);
            put16(e + kLfnOffsets[i], ch);
        }
        mark_dirty();
        ++w.index;
    }
    std::uint8_t *e;
    err = dir_entry(w, true, e);
    if (err != Error::kOk) return err;
    fill_short_entry(e, s11, attr, cluster, 0);
    mark_dirty();

    out.name_len = static_cast<std::uint16_t>(n);
    std::memcpy(out.short11, s11, 11);
    out.attr = attr;
    out.cluster = cluster;
    out.size = 0;
    out.contig = 0;
    out.start_index = first_index;
    out.short_index = w.index;
    return flush_cache();
}

// path の最後の要素 (leaf, UTF-8) とその親ディレクトリの先頭クラスタを求める。
// 途中の要素はすべてディレクトリでなければならない。path がルートなら leaf は空
Error Fat32::resolve_parent(const char *path, std::uint32_t &parent, std::uint32_t &parent_contig, char *leaf) {
    if (!dev_) return Error::kNotMounted;
    parent = root_cluster_;
    parent_contig = 0;
    leaf[0] = '\0';
    const char *p = path;
    for (;;) {
        while (*p == '/') ++p;
        if (!*p) return Error::kOk;
        unsigned len = 0;
        while (p[len] && p[len] != '/') ++len;
        if (len > kMaxNameUtf8) return Error::kInvalidName;
        std::memcpy(leaf, p, len);
        leaf[len] = '\0';
        p += len;
        while (*p == '/') ++p;
        if (!*p) return Error::kOk;  // 最後の要素

        char16_t name[kNameBuf];
        const int n = utf8_to_utf16(leaf, name, 255);
        if (n <= 0) return Error::kInvalidName;
        Entry ent;
        const Error e = find(parent, parent_contig, name, static_cast<unsigned>(n), ent);
        if (e != Error::kOk) return e;
        if (!(ent.attr & kAttrDir)) return Error::kNotDir;
        if (ent.cluster == 0) {  // FAT32 の ".." がルートを指すとき
            parent = root_cluster_;
            parent_contig = 0;
        } else {
            parent = ent.cluster;
            parent_contig = ent.contig;
        }
    }
}

Error Fat32::lookup(const char *path, Entry &out, std::uint32_t &parent) {
    char leaf[kMaxNameUtf8 + 1];
    std::uint32_t parent_contig;
    Error e = resolve_parent(path, parent, parent_contig, leaf);
    if (e != Error::kOk) return e;
    if (leaf[0] == '\0') {
        // ルートディレクトリ自身
        std::memset(&out, 0, sizeof out);
        out.attr = kAttrDir;
        out.cluster = root_cluster_;
        out.start_index = out.short_index = kNoIndex;
        parent = 0;
        return Error::kOk;
    }
    char16_t name[kNameBuf];
    const int n = utf8_to_utf16(leaf, name, 255);
    if (n <= 0) return Error::kInvalidName;
    e = find(parent, parent_contig, name, static_cast<unsigned>(n), out);
    if (e == Error::kOk && (out.attr & kAttrDir) && out.cluster == 0) {
        out.cluster = root_cluster_;
        out.contig = 0;
    }
    return e;
}

// ---------------------------------------------------------------------------
// ファイル入出力
// ---------------------------------------------------------------------------

// pos を含むクラスタを f.cur_ に求める。alloc=true ならチェーンを延長する
Error Fat32::locate(File &f, std::uint32_t pos, bool alloc) {
    const std::uint32_t cluster_bytes = static_cast<std::uint32_t>(spc_) * kSectorSize;
    const std::uint32_t idx = pos / cluster_bytes;

    if (f.first_ == 0) {
        if (!alloc) return Error::kInvalidArg;
        std::uint32_t c;
        const Error e = alloc_cluster(c);
        if (e != Error::kOk) return e;
        f.first_ = f.cur_ = c;
        f.cur_idx_ = 0;
        f.dirty_ = true;
    } else if (f.cur_ == 0 || idx < f.cur_idx_) {
        f.cur_ = f.first_;
        f.cur_idx_ = 0;
    }
    while (f.cur_idx_ < idx) {
        std::uint32_t next;
        if (f.contig_) {
            if (idx >= f.contig_) return Error::kBadFs;  // exFAT の連続ファイルは先頭から順に並ぶ
            next = f.cur_ + 1;
        } else {
            Error e = fat_get(f.cur_, next);
            if (e != Error::kOk) return e;
            if (next >= kEocMin) {
                if (!alloc) return Error::kBadFs;
                e = alloc_cluster(next);
                if (e != Error::kOk) return e;
                e = fat_set(f.cur_, next);
                if (e != Error::kOk) return e;
            }
        }
        if (next < 2 || next >= cluster_count_ + 2) return Error::kBadFs;
        f.cur_ = next;
        ++f.cur_idx_;
    }
    return Error::kOk;
}

Error Fat32::file_read(File &f, void *buf, std::uint32_t len, std::uint32_t &n) {
    if (!(f.flags_ & kOpenRead)) return Error::kDenied;
    if (len > f.size_ - f.pos_) len = f.size_ - f.pos_;
    std::uint8_t *dst = static_cast<std::uint8_t *>(buf);
    const std::uint32_t cluster_bytes = static_cast<std::uint32_t>(spc_) * kSectorSize;

    while (len) {
        Error e = locate(f, f.pos_, false);
        if (e != Error::kOk) return e;
        const std::uint32_t off = f.pos_ % cluster_bytes;
        const std::uint32_t so = off % kSectorSize;
        std::uint32_t chunk = kSectorSize - so;
        if (chunk > len) chunk = len;
        const std::uint32_t lba = cluster_lba(f.cur_) + off / kSectorSize;

        if (so == 0 && chunk == kSectorSize && lba != cache_lba_) {
            if (!dev_->read_sector(lba, dst)) return Error::kIo;  // 整セクタは直接読む
        } else {
            const std::uint8_t *p = load(lba);
            if (!p) return Error::kIo;
            std::memcpy(dst, p + so, chunk);
        }
        dst += chunk;
        f.pos_ += chunk;
        n += chunk;
        len -= chunk;
    }
    return Error::kOk;
}

Error Fat32::file_write(File &f, const void *buf, std::uint32_t len, std::uint32_t &n) {
    if (!(f.flags_ & kOpenWrite)) return Error::kDenied;
    if (len > 0xFFFFFFFFu - f.pos_) len = 0xFFFFFFFFu - f.pos_;
    const std::uint8_t *src = static_cast<const std::uint8_t *>(buf);
    const std::uint32_t cluster_bytes = static_cast<std::uint32_t>(spc_) * kSectorSize;

    while (len) {
        Error e = locate(f, f.pos_, true);
        if (e != Error::kOk) return e;
        const std::uint32_t off = f.pos_ % cluster_bytes;
        const std::uint32_t so = off % kSectorSize;
        std::uint32_t chunk = kSectorSize - so;
        if (chunk > len) chunk = len;
        const std::uint32_t lba = cluster_lba(f.cur_) + off / kSectorSize;

        if (so == 0 && chunk == kSectorSize) {
            if (lba == cache_lba_) drop_cache();  // 直接書くのでキャッシュは破棄
            if (!dev_->write_sector(lba, src)) return Error::kIo;
        } else {
            std::uint8_t *p = load(lba);
            if (!p) return Error::kIo;
            std::memcpy(p + so, src, chunk);
            mark_dirty();
        }
        src += chunk;
        f.pos_ += chunk;
        n += chunk;
        len -= chunk;
        if (f.pos_ > f.size_) f.size_ = f.pos_;
        f.dirty_ = true;
    }
    return Error::kOk;
}

// 先頭クラスタとサイズを親ディレクトリのエントリへ書き戻す
Error Fat32::file_flush(File &f) {
    if (!f.dirty_ || f.short_index_ == kNoIndex) return Error::kOk;
    DirCursor c;
    dir_seek(c, f.parent_, f.short_index_);
    std::uint8_t *e;
    const Error err = dir_entry(c, false, e);
    if (err != Error::kOk) return err;
    put16(e + 20, static_cast<std::uint16_t>(f.first_ >> 16));
    put16(e + 26, static_cast<std::uint16_t>(f.first_));
    put32(e + 28, f.size_);
    put16(e + 24, kDefaultDate);
    mark_dirty();
    f.dirty_ = false;
    return Error::kOk;
}

// ---------------------------------------------------------------------------
// 公開 API
// ---------------------------------------------------------------------------

Error Fat32::mount(BlockDevice &dev) {
    dev_ = &dev;
    drop_cache();
    next_free_ = 2;

    std::uint8_t *b = load(0);
    if (!b) {
        dev_ = nullptr;
        return Error::kIo;
    }
    std::uint32_t part = 0;
    if (!is_fat32_boot_sector(b) && !is_exfat_boot_sector(b)) {
        // MBR のパーティションテーブルから FAT32 (0x0B / 0x0C) か exFAT (0x07) を探す
        bool found = false;
        if (get16(b + 510) == 0xAA55) {
            for (unsigned i = 0; i < 4 && !found; ++i) {
                const std::uint8_t *pe = b + 446 + 16 * i;
                if (pe[4] == 0x0B || pe[4] == 0x0C || pe[4] == 0x07) {
                    part = get32(pe + 8);
                    found = true;
                }
            }
        }
        b = found ? load(part) : nullptr;
        if (!b || (!is_fat32_boot_sector(b) && !is_exfat_boot_sector(b))) {
            dev_ = nullptr;
            return Error::kBadFs;
        }
    }

    exfat_ = is_exfat_boot_sector(b);
    if (exfat_) {
        // exFAT のブートセクタ。オフセットはすべてパーティション先頭からのセクタ数
        spc_ = 1u << b[109];
        num_fats_ = b[110];
        fat_size_ = get32(b + 84);
        fat_lba_ = part + get32(b + 80);
        if (num_fats_ == 2 && (get16(b + 106) & 1)) fat_lba_ += fat_size_;  // VolumeFlags.ActiveFat = 2 面目
        data_lba_ = part + get32(b + 88);
        cluster_count_ = get32(b + 92);
        root_cluster_ = get32(b + 96);
        if (cluster_count_ == 0 || cluster_count_ > kExMaxClusters || fat_size_ == 0 ||
            static_cast<std::uint64_t>(cluster_count_ + 2) * 4 > static_cast<std::uint64_t>(fat_size_) * kSectorSize ||
            static_cast<std::uint64_t>(data_lba_) + static_cast<std::uint64_t>(cluster_count_) * spc_ > 0x100000000ull ||
            root_cluster_ < 2 || root_cluster_ >= cluster_count_ + 2) {
            dev_ = nullptr;
            exfat_ = false;
            return Error::kBadFs;
        }
        return Error::kOk;
    }

    const std::uint16_t reserved = get16(b + 14);  // 以下は BPB (ブートセクタ) の値
    spc_ = b[13];
    num_fats_ = b[16];
    fat_size_ = get32(b + 36);
    root_cluster_ = get32(b + 44);
    const std::uint32_t total = get32(b + 32);
    fat_lba_ = part + reserved;
    data_lba_ = fat_lba_ + num_fats_ * fat_size_;
    if (num_fats_ == 0 || total <= reserved + num_fats_ * fat_size_) {
        dev_ = nullptr;
        return Error::kBadFs;
    }
    cluster_count_ = (total - reserved - num_fats_ * fat_size_) / spc_;
    if (cluster_count_ < kMinClusters || root_cluster_ < 2 || root_cluster_ >= cluster_count_ + 2) {
        dev_ = nullptr;
        return Error::kBadFs;
    }
    return Error::kOk;
}

Error Fat32::sync() {
    return dev_ ? flush_cache() : Error::kNotMounted;
}

Error Fat32::unmount() {
    if (!dev_) return Error::kOk;
    const Error e = flush_cache();
    dev_ = nullptr;
    drop_cache();
    return e;
}

Error Fat32::open(const char *path, std::uint8_t flags, File &file) {
    if ((flags & (kOpenCreate | kOpenTruncate | kOpenAppend)) && !(flags & kOpenWrite)) return Error::kInvalidArg;
    if (!(flags & (kOpenRead | kOpenWrite))) return Error::kInvalidArg;
    file.fs_ = nullptr;

    char leaf[kMaxNameUtf8 + 1];
    std::uint32_t parent, parent_contig;
    Error e = resolve_parent(path, parent, parent_contig, leaf);
    if (e != Error::kOk) return e;
    if (exfat_ && (flags & kOpenWrite)) return Error::kDenied;  // exFAT は読み込みのみ
    if (leaf[0] == '\0') return Error::kIsDir;

    char16_t name[kNameBuf];
    const int n = utf8_to_utf16(leaf, name, 255);
    if (n <= 0) return Error::kInvalidName;

    Entry ent;
    e = find(parent, parent_contig, name, static_cast<unsigned>(n), ent);
    bool dirty = false;
    if (e == Error::kOk) {
        if (ent.attr & kAttrDir) return Error::kIsDir;
        if (flags & kOpenTruncate) {
            if (ent.cluster) {
                e = free_chain(ent.cluster);
                if (e != Error::kOk) return e;
            }
            ent.cluster = 0;
            ent.size = 0;
            dirty = true;
        }
    } else if (e == Error::kNotFound && (flags & kOpenCreate)) {
        e = create_entry(parent, leaf, 0, 0, ent);
        if (e != Error::kOk) return e;
    } else {
        return e;
    }

    file.parent_ = parent;
    file.short_index_ = ent.short_index;
    file.first_ = ent.cluster;
    file.size_ = ent.size;
    file.pos_ = (flags & kOpenAppend) ? ent.size : 0;
    file.cur_ = 0;
    file.cur_idx_ = 0;
    file.contig_ = ent.contig;
    file.flags_ = flags;
    file.dirty_ = dirty;
    file.fs_ = this;
    return Error::kOk;
}

Error Fat32::open_dir(const char *path, Dir &dir) {
    Entry ent;
    std::uint32_t parent;
    const Error e = lookup(path, ent, parent);
    if (e != Error::kOk) return e;
    if (!(ent.attr & kAttrDir)) return Error::kNotDir;
    dir.fs_ = this;
    dir_seek(dir.cur_, ent.cluster, 0, ent.contig);
    return Error::kOk;
}

Error Fat32::mkdir(const char *path) {
    char leaf[kMaxNameUtf8 + 1];
    std::uint32_t parent, parent_contig;
    Error e = resolve_parent(path, parent, parent_contig, leaf);
    if (e != Error::kOk) return e;
    if (exfat_) return Error::kDenied;  // exFAT は読み込みのみ
    if (leaf[0] == '\0') return Error::kExists;

    char16_t name[kNameBuf];
    const int n = utf8_to_utf16(leaf, name, 255);
    if (n <= 0) return Error::kInvalidName;
    Entry ent;
    e = find(parent, parent_contig, name, static_cast<unsigned>(n), ent);
    if (e == Error::kOk) return Error::kExists;
    if (e != Error::kNotFound) return e;

    std::uint32_t c;
    e = alloc_cluster(c);
    if (e != Error::kOk) return e;
    e = zero_cluster(c);
    if (e == Error::kOk) e = create_entry(parent, leaf, kAttrDir, c, ent);
    if (e != Error::kOk) {
        free_chain(c);
        return e;
    }

    // 新しいディレクトリに "." と ".." を作る (親がルートなら ".." のクラスタは 0)
    std::uint8_t *p = load(cluster_lba(c));
    if (!p) return Error::kIo;
    std::uint8_t dot[11], dotdot[11];
    std::memset(dot, ' ', 11);
    std::memset(dotdot, ' ', 11);
    dot[0] = '.';
    dotdot[0] = dotdot[1] = '.';
    fill_short_entry(p, dot, kAttrDir, c, 0);
    fill_short_entry(p + kEntrySize, dotdot, kAttrDir, parent == root_cluster_ ? 0 : parent, 0);
    mark_dirty();
    return flush_cache();
}

Error Fat32::remove(const char *path) {
    Entry ent;
    std::uint32_t parent;
    Error e = lookup(path, ent, parent);
    if (e != Error::kOk) return e;
    if (exfat_) return Error::kDenied;  // exFAT は読み込みのみ
    if (ent.short_index == kNoIndex) return Error::kInvalidArg;  // ルートは消せない
    if ((ent.name_len == 1 && ent.name[0] == u'.') || (ent.name_len == 2 && ent.name[0] == u'.' && ent.name[1] == u'.')) {
        return Error::kInvalidArg;
    }
    if (ent.attr & kAttrDir) {
        bool empty;
        e = dir_is_empty(ent.cluster, empty);
        if (e != Error::kOk) return e;
        if (!empty) return Error::kNotEmpty;
    }
    if (ent.cluster) {
        e = free_chain(ent.cluster);
        if (e != Error::kOk) return e;
    }

    // LFN エントリから短縮名エントリまで削除済みにする
    DirCursor c;
    dir_seek(c, parent, ent.start_index);
    for (std::uint32_t i = ent.start_index; i <= ent.short_index; ++i) {
        std::uint8_t *p;
        e = dir_entry(c, false, p);
        if (e != Error::kOk) return e;
        p[0] = kDeleted;
        mark_dirty();
        ++c.index;
    }
    return flush_cache();
}

Error Fat32::stat(const char *path, FileInfo &info) {
    Entry ent;
    std::uint32_t parent;
    const Error e = lookup(path, ent, parent);
    if (e != Error::kOk) return e;
    utf16_to_utf8(ent.name, ent.name_len, info.name, sizeof info.name);
    info.size = ent.size;
    info.is_dir = (ent.attr & kAttrDir) != 0;
    return Error::kOk;
}

Error Fat32::free_bytes(std::uint64_t &bytes) {
    if (!dev_) return Error::kNotMounted;
    std::uint32_t free_clusters = 0;
    if (exfat_) {
        // exFAT は FAT を使わないファイルがあるので、ルートにある割り当てビットマップの 0 のビットを数える
        DirCursor c;
        dir_seek(c, root_cluster_, 0);
        File bm;
        for (;;) {
            std::uint8_t *e;
            const Error err = dir_entry(c, false, e);
            if (err == Error::kNotFound) return Error::kBadFs;
            if (err != Error::kOk) return err;
            if (e[0] == 0) return Error::kBadFs;
            ++c.index;
            if (e[0] != kExBitmap) continue;
            bm.first_ = get32(e + 20);
            bm.size_ = get64_sat(e + 24);
            break;
        }
        const std::uint32_t need = (cluster_count_ + 7) / 8;
        if (bm.size_ < need) return Error::kBadFs;
        bm.size_ = need;
        bm.flags_ = kOpenRead;
        bm.fs_ = this;
        std::uint32_t bit = 0;
        while (bit < cluster_count_) {
            std::uint8_t buf[64];
            std::uint32_t n = 0;
            const Error err = file_read(bm, buf, sizeof buf, n);
            if (err != Error::kOk) return err;
            if (n == 0) return Error::kBadFs;
            for (std::uint32_t i = 0; i < n && bit < cluster_count_; ++i) {
                for (unsigned k = 0; k < 8 && bit < cluster_count_; ++k, ++bit) {
                    if (!(buf[i] & (1u << k))) ++free_clusters;
                }
            }
        }
    } else {
        for (std::uint32_t c = 2; c < cluster_count_ + 2; ++c) {
            std::uint32_t v;
            const Error e = fat_get(c, v);
            if (e != Error::kOk) return e;
            if (v == 0) ++free_clusters;
        }
    }
    bytes = static_cast<std::uint64_t>(free_clusters) * spc_ * kSectorSize;
    return Error::kOk;
}

// ---------------------------------------------------------------------------
// フォーマット
// ---------------------------------------------------------------------------

Error Fat32::format(BlockDevice &dev, const char *label) {
    const std::uint32_t total = dev.sector_count();
    if (total < kPartStart + 66000) return Error::kTooSmall;
    const std::uint32_t part_total = total - kPartStart;

    // 容量に応じたクラスタサイズ (Microsoft の推奨値)。クラスタ数が足りなければ縮める
    std::uint32_t spc = part_total <= 532480 ? 1 : part_total <= 16777216 ? 8 : part_total <= 33554432 ? 16
                      : part_total <= 67108864 ? 32 : 64;
    std::uint32_t fat = 1, clusters = 0;
    for (;;) {
        fat = 1;
        for (int i = 0; i < 4; ++i) {
            clusters = (part_total - kReserved - 2 * fat) / spc;
            fat = (clusters + 2) * 4 / kSectorSize + (((clusters + 2) * 4) % kSectorSize ? 1 : 0);
        }
        clusters = (part_total - kReserved - 2 * fat) / spc;
        if (clusters >= kMinClusters) break;
        if (spc == 1) return Error::kTooSmall;
        spc >>= 1;
    }

    const std::uint32_t part = kPartStart;
    const std::uint32_t fat_lba = part + kReserved;
    const std::uint32_t data_lba = fat_lba + 2 * fat;
    std::uint8_t buf[kSectorSize];

    // 予約領域 / FAT 2 面 / ルートクラスタをゼロクリア
    if (!zero_range(dev, buf, part, kReserved) || !zero_range(dev, buf, fat_lba, 2 * fat) ||
        !zero_range(dev, buf, data_lba, spc)) {
        return Error::kIo;
    }

    // FAT の先頭 3 エントリ (メディア記述子、予約、ルートの終端)
    std::memset(buf, 0, kSectorSize);
    put32(buf, 0x0FFFFFF8);
    put32(buf + 4, kEoc);
    put32(buf + 8, kEoc);
    if (!dev.write_sector(fat_lba, buf) || !dev.write_sector(fat_lba + fat, buf)) return Error::kIo;

    // ボリュームラベル (11 文字、大文字、ASCII 以外は '_')
    std::uint8_t lab[11];
    std::memset(lab, ' ', 11);
    if (label) {
        for (unsigned i = 0; i < 11 && label[i]; ++i) {
            char ch = label[i];
            if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 32);
            lab[i] = static_cast<std::uint8_t>((static_cast<std::uint8_t>(ch) < 0x20 || static_cast<std::uint8_t>(ch) > 0x7E) ? '_' : ch);
        }
        std::memset(buf, 0, kSectorSize);
        fill_short_entry(buf, lab, kAttrVolume, 0, 0);
        if (!dev.write_sector(data_lba, buf)) return Error::kIo;
    } else {
        std::memcpy(lab, "NO NAME    ", 11);
    }

    // ブートセクタ (BPB)
    std::memset(buf, 0, kSectorSize);
    buf[0] = 0xEB;
    buf[1] = 0x58;
    buf[2] = 0x90;
    std::memcpy(buf + 3, "MSWIN4.1", 8);
    put16(buf + 11, kSectorSize);
    buf[13] = static_cast<std::uint8_t>(spc);
    put16(buf + 14, kReserved);
    buf[16] = 2;
    buf[21] = 0xF8;
    put16(buf + 24, 63);
    put16(buf + 26, 255);
    put32(buf + 28, part);
    put32(buf + 32, part_total);
    put32(buf + 36, fat);
    put32(buf + 44, 2);  // ルートクラスタ
    put16(buf + 48, 1);  // FSInfo
    put16(buf + 50, 6);  // バックアップブートセクタ
    buf[64] = 0x80;
    buf[66] = 0x29;
    put32(buf + 67, 0x5A5ABD00u ^ total);
    std::memcpy(buf + 71, lab, 11);
    std::memcpy(buf + 82, "FAT32   ", 8);
    put16(buf + 510, 0xAA55);
    if (!dev.write_sector(part, buf) || !dev.write_sector(part + 6, buf)) return Error::kIo;

    // FSInfo (空き数は不明として 0xFFFFFFFF)
    std::memset(buf, 0, kSectorSize);
    put32(buf, 0x41615252);
    put32(buf + 484, 0x61417272);
    put32(buf + 488, 0xFFFFFFFF);
    put32(buf + 492, 0xFFFFFFFF);
    put32(buf + 508, 0xAA550000);
    if (!dev.write_sector(part + 1, buf) || !dev.write_sector(part + 7, buf)) return Error::kIo;

    // MBR (パーティション 1 つ、タイプ 0x0C = FAT32 LBA)
    std::memset(buf, 0, kSectorSize);
    std::uint8_t *pe = buf + 446;
    pe[1] = pe[5] = 0xFE;
    pe[2] = pe[3] = pe[6] = pe[7] = 0xFF;
    pe[4] = 0x0C;
    put32(pe + 8, part);
    put32(pe + 12, part_total);
    put16(buf + 510, 0xAA55);
    return dev.write_sector(0, buf) ? Error::kOk : Error::kIo;
}

}  // namespace file_sys

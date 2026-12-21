// フォント領域 (外付け Flash の先頭) からのグリフ読み出し。宣言は font.hpp。
// ヘッダ 32 バイトの直後に半角グリフ (ASCII 0x20〜0x7E、続けて半角カナ) が並ぶ。
// 全角の索引表と全角グリフの位置は、ヘッダが持つ。
#include "font.hpp"

#include <cstddef>

#include "../chips/w25q16.hpp"

namespace display::font {
namespace {

constexpr std::uint32_t kHeaderBytes = 32;                        // フォント領域のヘッダの大きさ (バイト)
constexpr std::uint8_t kMagic[4] = {'A', '5', 'F', 'N'};          // ヘッダ先頭のマジック
constexpr std::uint32_t kHalfBytes = 12;                          // 半角グリフ 1 つのバイト数 (1 行 1 バイト × 12 行)
constexpr std::uint32_t kFullBytes = 24;                          // 全角グリフ 1 つのバイト数 (1 行 2 バイト × 12 行)
constexpr std::uint32_t kAsciiFirst = 0x20;                       // 半角グリフの ASCII の範囲 (先頭)
constexpr std::uint32_t kAsciiLast = 0x7E;                        // 半角グリフの ASCII の範囲 (末尾)
constexpr std::uint32_t kKanaFirst = 0xFF61;                      // 半角カナの範囲 (先頭)
constexpr std::uint32_t kKanaLast = 0xFF9F;                       // 半角カナの範囲 (末尾)
constexpr std::uint32_t kKanaBase = kAsciiLast - kAsciiFirst + 1;  // 半角カナは ASCII の直後

// ヘッダから読んだ配置 (外付け Flash 上のオフセット)。
struct Layout {
    bool valid = false;                // ヘッダが読めて、下の値が有効か
    std::uint32_t index_off = 0;       // 全角の索引表の位置
    std::uint32_t index_count = 0;     // 索引表の件数
    std::uint32_t full_off = 0;        // 全角グリフの先頭の位置
};
Layout g_layout;  // 成功したヘッダの配置のキャッシュ

// リトルエンディアンの 2 バイトを読む。
// 引数: p = 先頭 (2 バイト以上、NULL 不可)
// 戻り値: 読んだ値
std::uint32_t le16(const std::uint8_t *p) { return p[0] | (p[1] << 8); }

// リトルエンディアンの 4 バイトを読む。
// 引数: p = 先頭 (4 バイト以上、NULL 不可)
// 戻り値: 読んだ値
std::uint32_t le32(const std::uint8_t *p) { return le16(p) | (le16(p + 2) << 16); }

// 成功したヘッダだけ覚える。失敗 (未書き込み) は毎回読み直すので、フォント書き込み後もすぐ使える。
// ヘッダ内では、オフセット 14 が索引表の位置、18 が全角グリフの先頭の位置。
// 引数: なし
// 戻り値: 配置 (valid が false ならフォントが読めない。呼び出し側で valid を確認すること)
const Layout &layout() {
    if (g_layout.valid) return g_layout;
    std::uint8_t head[kHeaderBytes];
    chips::w25q16::read(0, head, sizeof head);
    for (unsigned i = 0; i < 4; ++i) {
        if (head[i] != kMagic[i]) return g_layout;
    }
    g_layout.index_off = le32(head + 14);
    g_layout.full_off = le32(head + 18);
    if (g_layout.full_off <= g_layout.index_off) return g_layout;
    g_layout.index_count = (g_layout.full_off - g_layout.index_off) / 4;
    g_layout.valid = true;
    return g_layout;
}

// 半角 (1 行 1 バイト) / 全角 (1 行 2 バイト、上位バイトが左) のビットマップを Glyph に展開する。
// 引数: data = ビットマップ (半角 kHalfBytes、全角 kFullBytes バイト、NULL 不可)、
//       width = 文字幅 (kHalfWidth または kFullWidth)、g = 出力 (グリフ)
// 戻り値: なし
void unpack(const std::uint8_t *data, unsigned width, Glyph *g) {
    g->width = static_cast<std::uint8_t>(width);
    for (unsigned y = 0; y < kHeight; ++y) {
        g->rows[y] = width == kHalfWidth
                         ? static_cast<std::uint16_t>(data[y] << 8)
                         : static_cast<std::uint16_t>((data[2 * y] << 8) | data[2 * y + 1]);
    }
}

// 半角グリフを Flash から読む。
// 引数: slot = 半角グリフの番号 (ASCII は cp - 0x20、半角カナは kKanaBase からの続き番号)、g = 出力 (グリフ)
// 戻り値: true (常に成功する)
bool read_half(std::uint32_t slot, Glyph *g) {
    std::uint8_t data[kHalfBytes];
    chips::w25q16::read(kHeaderBytes + slot * kHalfBytes, data, sizeof data);
    unpack(data, kHalfWidth, g);
    return true;
}

// 索引表 ([Unicode u16, グリフ添字 u16]、Unicode 昇順) を二分探索して、全角グリフを Flash から読む。
// 引数: cp = Unicode のコードポイント、l = 有効な配置、g = 出力 (見つかったときだけ書く)
// 戻り値: true = 索引表に見つかった、false = 収録外
bool read_full(std::uint32_t cp, const Layout &l, Glyph *g) {
    std::uint32_t lo = 0;
    std::uint32_t hi = l.index_count;
    while (lo < hi) {
        const std::uint32_t mid = (lo + hi) / 2;
        std::uint8_t entry[4];
        chips::w25q16::read(l.index_off + mid * 4, entry, sizeof entry);
        const std::uint32_t u = le16(entry);
        if (u == cp) {
            std::uint8_t data[kFullBytes];
            chips::w25q16::read(l.full_off + le16(entry + 2) * kFullBytes, data, sizeof data);
            unpack(data, kFullWidth, g);
            return true;
        }
        if (u < cp) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return false;
}

}  // namespace

const char *next_codepoint(const char *utf8, std::uint32_t *cp) {
    const auto *p = reinterpret_cast<const std::uint8_t *>(utf8);
    unsigned extra = 0;
    std::uint32_t v = 0;
    if (p[0] < 0x80) {
        *cp = p[0];
        return utf8 + 1;
    } else if ((p[0] & 0xE0) == 0xC0) {
        extra = 1;
        v = p[0] & 0x1F;
    } else if ((p[0] & 0xF0) == 0xE0) {
        extra = 2;
        v = p[0] & 0x0F;
    } else {
        *cp = '?';  // 4 バイト (BMP 外) と不正な先頭バイト
        return utf8 + 1;
    }
    for (unsigned i = 1; i <= extra; ++i) {
        if ((p[i] & 0xC0) != 0x80) {  // 途中で終わった。NUL も含めて、そのバイトは消費しない
            *cp = '?';
            return utf8 + i;
        }
        v = (v << 6) | (p[i] & 0x3F);
    }
    *cp = v;
    return utf8 + 1 + extra;
}

bool read_glyph(std::uint32_t cp, Glyph *glyph) {
    const Layout &l = layout();
    if (!l.valid) return false;
    // ASCII → 半角カナ → 全角 (索引表) の順に探し、どれにも無ければ '?' にする
    if (cp >= kAsciiFirst && cp <= kAsciiLast) return read_half(cp - kAsciiFirst, glyph);
    if (cp >= kKanaFirst && cp <= kKanaLast) return read_half(kKanaBase + (cp - kKanaFirst), glyph);
    if (cp >= 0x80 && read_full(cp, l, glyph)) return true;
    return read_half('?' - kAsciiFirst, glyph);
}

}  // namespace display::font

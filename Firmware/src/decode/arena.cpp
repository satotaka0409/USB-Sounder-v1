// デコーダ共通の作業領域 (Arena) の実装。overlay 領域を先頭から切り出すバンプアロケータ。

#include "arena.hpp"

#include <cstdint>
#include <cstring>

#include "../util/overlay.hpp"

namespace decode {

namespace {

constexpr std::size_t kHeader = 8;  // 直前に size を置く (8 バイト境界を保つ)

// ld の .arena (固定番地)。ゲームのロード先や USB 用バッファと共用する (util/overlay.hpp)
std::uint8_t *const g_pool = util::overlay_base();
static_assert(Arena::kBytes == util::kOverlayBytes, "Arena は .arena 全体");
std::size_t g_used = 0;  // 使用済みバイト数 (ヘッダを含む)
std::size_t g_last = 0;  // 直近に確保した領域の先頭 (ヘッダ位置)。0 = なし

// n を 8 の倍数に切り上げる。
// 引数: n = バイト数
// 戻り値: 切り上げたバイト数
inline std::size_t align8(std::size_t n) { return (n + 7) & ~static_cast<std::size_t>(7); }

// 確保済み領域のヘッダに置いたサイズ (8 バイト境界に切り上げ済み) への参照を返す。
// 引数: p = Arena::alloc() が返したポインタ (nullptr 不可)
// 戻り値: そのサイズの参照 (書き換え可)
inline std::size_t &size_of(void *p) { return *reinterpret_cast<std::size_t *>(static_cast<std::uint8_t *>(p) - kHeader); }

}  // namespace

void Arena::reset() {
    g_used = 0;
    g_last = 0;
}

void *Arena::alloc(std::size_t bytes) {
    const std::size_t need = kHeader + align8(bytes);
    if (need > kBytes - g_used) return nullptr;
    std::uint8_t *base = g_pool + g_used;
    g_last = g_used;
    g_used += need;
    *reinterpret_cast<std::size_t *>(base) = align8(bytes);
    return base + kHeader;
}

void *Arena::realloc(void *p, std::size_t bytes) {
    if (!p) return alloc(bytes);
    const std::size_t old = size_of(p);
    const std::size_t want = align8(bytes);
    if (want <= old) return p;

    // 直近の領域ならその場で伸ばす
    if (static_cast<std::uint8_t *>(p) - kHeader == g_pool + g_last && want - old <= kBytes - g_used) {
        g_used += want - old;
        size_of(p) = want;
        return p;
    }
    void *n = alloc(bytes);
    if (n) std::memcpy(n, p, old);
    return n;
}

void Arena::free(void *p) {
    if (p && static_cast<std::uint8_t *>(p) - kHeader == g_pool + g_last) {
        g_used = g_last;
        g_last = 0;
    }
}

}  // namespace decode

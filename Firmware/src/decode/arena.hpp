#pragma once

// デコーダ共通の作業領域 (Arena) の宣言。

#include <cstddef>

// デコーダ共通の作業領域 (ヒープを使わないための静的バンプアロケータ)。
// 同時に開けるデコーダは 1 つだけで、Decoder::open() の先頭で reset() される。
// 前の open() で確保した領域は無効になる。
namespace decode {

class Arena {
public:
    static constexpr std::size_t kBytes = 40 * 1024;  // FLAC 4096 サンプル x 2ch (約 36KB) が入る大きさ

    // 確保済みの領域をすべて破棄して、作業領域を空に戻す (以前の確保ポインタは無効になる)。
    // 引数: なし
    // 戻り値: なし
    static void reset();

    // 作業領域から bytes バイトを切り出す (直前に 8 バイトのサイズ情報を置く。0 埋めはしない)。
    // 引数: bytes = 要求サイズ (バイト)
    // 戻り値: 8 バイト境界の先頭アドレス。残りが足りなければ nullptr
    static void *alloc(std::size_t bytes);

    // 領域の大きさを bytes に変える。縮める場合は何もしない。直近の確保ならその場で伸ばし、
    // そうでなければ新しく確保して内容をコピーする (古い領域は回収されない)。
    // 引数: p = alloc() で得たポインタ (nullptr なら alloc(bytes) と同じ)、bytes = 新しいサイズ (バイト)
    // 戻り値: 新しい先頭アドレス (p と同じとは限らない)。足りなければ nullptr (p の領域は有効のまま)
    static void *realloc(void *p, std::size_t bytes);

    // 領域を解放する。直近に確保した領域のときだけ回収し、それ以外は何もしない。
    // 引数: p = alloc() / realloc() で得たポインタ (nullptr 可)
    // 戻り値: なし
    static void free(void *p);
};

}  // namespace decode

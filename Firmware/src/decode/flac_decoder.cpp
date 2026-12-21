// FLAC デコーダの実装。dr_flac のコールバックを ByteSource と Arena につなぐ。

#include "flac_decoder.hpp"

#include "arena.hpp"
#include "dr_flac.h"

namespace decode {

namespace {

// dr_flac のコールバックの user 引数から ByteSource を取り出す。
// 引数: user = drflac_open() に渡した ByteSource へのポインタ
// 戻り値: その ByteSource の参照
ByteSource &source(void *user) { return *static_cast<ByteSource *>(user); }

// dr_flac の読み出しコールバック。
// 引数: user = ByteSource へのポインタ、buf = 読み込み先 (出力)、len = 読みたいバイト数
// 戻り値: 読めたバイト数 (0 = 終端またはエラー)
size_t on_read(void *user, void *buf, size_t len) { return source(user).read(buf, len); }

// dr_flac のシークコールバック。基準位置 + offset がファイル範囲外なら失敗にする。
// 引数: user = ByteSource へのポインタ、offset = 基準位置からのバイト数 (負も可)、
//       origin = 基準位置 (DRFLAC_SEEK_SET / CUR / END)
// 戻り値: DRFLAC_TRUE = 成功、DRFLAC_FALSE = 範囲外またはシーク失敗
drflac_bool32 on_seek(void *user, int offset, drflac_seek_origin origin) {
    ByteSource &s = source(user);
    std::int64_t base = 0;
    if (origin == DRFLAC_SEEK_CUR) base = s.tell();
    else if (origin == DRFLAC_SEEK_END) base = s.size();
    const std::int64_t pos = base + offset;
    if (pos < 0 || pos > static_cast<std::int64_t>(s.size())) return DRFLAC_FALSE;
    return s.seek(static_cast<std::uint32_t>(pos)) ? DRFLAC_TRUE : DRFLAC_FALSE;
}

// dr_flac の現在位置取得コールバック。
// 引数: user = ByteSource へのポインタ、cursor = 現在位置の書き込み先 (出力、先頭からのバイト数)
// 戻り値: 常に DRFLAC_TRUE
drflac_bool32 on_tell(void *user, drflac_int64 *cursor) {
    *cursor = source(user).tell();
    return DRFLAC_TRUE;
}

// dr_flac のメモリ確保コールバック (Arena から確保する)。
// 引数: sz = 要求サイズ (バイト)、第 2 引数 = 未使用
// 戻り値: 確保した領域の先頭 (足りなければ nullptr)
void *on_malloc(size_t sz, void *) { return Arena::alloc(sz); }

// dr_flac の再確保コールバック (Arena::realloc)。
// 引数: p = 既存の領域 (nullptr 可)、sz = 新しいサイズ (バイト)、第 3 引数 = 未使用
// 戻り値: 新しい領域の先頭 (足りなければ nullptr)
void *on_realloc(void *p, size_t sz, void *) { return Arena::realloc(p, sz); }

// dr_flac の解放コールバック (Arena::free。直近の確保分だけ回収される)。
// 引数: p = 解放する領域 (nullptr 可)、第 2 引数 = 未使用
// 戻り値: なし
void on_free(void *p, void *) { Arena::free(p); }

constexpr std::int32_t kLow8 = ~static_cast<std::int32_t>(0xFF);  // 下位 8bit を落とすマスク (24bit 左詰め用)

}  // namespace

bool FlacDecoder::open(ByteSource &src) {
    close();
    Arena::reset();

    drflac_allocation_callbacks alloc = {nullptr, on_malloc, on_realloc, on_free};
    drflac *f = drflac_open(on_read, on_seek, on_tell, &src, &alloc);
    if (!f) return false;
    if (f->channels == 0 || f->channels > 2) {
        drflac_close(f);
        return false;
    }
    flac_ = f;
    hz_ = f->sampleRate;
    channels_ = f->channels;
    total_ = f->totalPCMFrameCount;
    return true;
}

void FlacDecoder::close() {
    if (flac_) drflac_close(static_cast<drflac *>(flac_));
    flac_ = nullptr;
    hz_ = channels_ = 0;
    total_ = 0;
}

std::size_t FlacDecoder::read_frames(std::int32_t *out, std::size_t frames) {
    if (!flac_) return 0;
    drflac *f = static_cast<drflac *>(flac_);
    const std::size_t n = static_cast<std::size_t>(
        drflac_read_pcm_frames_s32(f, frames, reinterpret_cast<drflac_int32 *>(out)));

    // dr_flac は 32bit フルスケールで返す。I2S は 24bit なので下位 8bit は落とす
    if (channels_ == 2) {
        for (std::size_t i = 0; i < n * 2; ++i) out[i] &= kLow8;
    } else {
        for (std::size_t i = n; i-- > 0;) {  // 後ろから L = R に展開する
            const std::int32_t v = out[i] & kLow8;
            out[i * 2] = v;
            out[i * 2 + 1] = v;
        }
    }
    return n;
}

bool FlacDecoder::seek(std::uint64_t frame) {
    return flac_ && drflac_seek_to_pcm_frame(static_cast<drflac *>(flac_), frame);
}

}  // namespace decode

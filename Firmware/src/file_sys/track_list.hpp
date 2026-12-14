#pragma once

#include <cstddef>
#include <cstdint>

#include "fat32.hpp"

namespace file_sys {

// SD カードのルートから MP3 / FLAC / WAV を探した「ディレクトリ/ファイル名」(UTF-8、'/' 区切り、
// 先頭に '/' は付けない) の一覧。呼び出し側が渡したバッファだけを使い、ヒープは使わない。
//
// バッファの使い方: 先頭から NUL 終端のパス文字列を詰め、末尾から 2 バイトずつ文字列のオフセット
// (整列済みの索引) を詰める。両者がぶつかったらそこで探索を打ち切り、truncated() が true になる。
// 8KB なら、パスが平均 30 バイトの曲で約 230 曲分。
class TrackList {
public:
    static constexpr std::size_t kRecommendedBufferSize = 8 * 1024;
    static constexpr unsigned kMaxDepth = 4;      // ルートの下へたどる階層の上限
    static constexpr unsigned kMaxPathBytes = 255;  // これを超えるパスは無視する

    // buf は size バイト (kRecommendedBufferSize が目安。最大 65534 バイトまで使う)
    TrackList(std::uint8_t *buf, std::size_t size);

    // 一覧を作り直す。パス全体 (ディレクトリ名を含む) の降順 (ASCII の大文字小文字は区別しない、UTF-8 のバイト順) に並べる。
    // ドットで始まる名前 (macOS の "._xxx" など) と "System Volume Information" は除く。
    // 読み込みエラーのときは一覧を空にしてそのエラーを返す
    Error scan(Fat32 &fs);

    void clear();

    std::size_t count() const { return count_; }

    // i 番目のパス。範囲外は nullptr。scan() をやり直すまで有効
    const char *path(std::size_t i) const;

    // バッファが足りず、見つけた分の一部しか入っていないとき true
    bool truncated() const { return truncated_; }

private:
    Error walk(Fat32 &fs, char *path, unsigned len, unsigned depth);
    bool add(const char *path, unsigned len);
    void sort();
    std::uint16_t offset(std::size_t i) const;
    void set_offset(std::size_t i, std::uint16_t value);

    std::uint8_t *buf_;
    std::size_t size_;
    std::size_t used_ = 0;   // 文字列領域の使用バイト数
    std::size_t count_ = 0;
    bool truncated_ = false;
};

}  // namespace file_sys

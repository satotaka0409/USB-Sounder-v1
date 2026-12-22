#pragma once

// SD カード上の音声ファイル (MP3 / FLAC / WAV) のパス一覧 (TrackList) の宣言。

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
    static constexpr std::size_t kRecommendedBufferSize = 8 * 1024;  // バッファサイズの目安 (バイト)
    static constexpr unsigned kMaxDepth = 4;      // ルートの下へたどる階層の上限
    static constexpr unsigned kMaxPathBytes = 255;  // これを超えるパスは無視する

    // 一覧用のバッファを受け取る (一覧は空の状態で始まる。scan() で作る)。
    // 引数: buf = 一覧の保存先 (呼び出し側が確保し、TrackList より長く有効なこと)、
    //       size = buf のバイト数 (kRecommendedBufferSize が目安。最大 65534 バイトまで使い、奇数なら切り捨てる)
    // 戻り値: なし
    TrackList(std::uint8_t *buf, std::size_t size);

    // 一覧を作り直す。パス全体 (ディレクトリ名を含む) の降順 (ASCII の大文字小文字は区別しない、UTF-8 のバイト順) に並べる。
    // ドットで始まる名前 (macOS の "._xxx" など) と "System Volume Information" は除く。
    // 読み込みエラーのときは一覧を空にしてそのエラーを返す
    // 引数: fs = マウント済みの Fat32
    // 戻り値: Error::kOk = 成功 (バッファ不足で打ち切った場合も kOk で、truncated() が true)、
    //         それ以外 = ディレクトリ読み込みのエラー (一覧は空)
    Error scan(Fat32 &fs);

    // 一覧を空にする (truncated() も false に戻る)。
    // 引数: なし
    // 戻り値: なし
    void clear();

    // 曲数を返す。
    // 引数: なし
    // 戻り値: 一覧に入っている曲数
    std::size_t count() const { return count_; }

    // i 番目のパスを返す。scan() をやり直すまで有効。
    // 引数: i = 曲の番号 (0 〜 count() - 1。並び順は scan() のとおり)
    // 戻り値: NUL 終端の UTF-8 パス ('/' 区切り、先頭に '/' なし)。範囲外は nullptr
    const char *path(std::size_t i) const;

    // バッファが足りず、見つけた分の一部しか入っていないかを返す。
    // 引数: なし
    // 戻り値: true = 一部しか入っていない
    bool truncated() const { return truncated_; }

private:
    // path (長さ len) のディレクトリ以下を再帰的に探し、音声ファイルを add() する。
    // 引数: fs = Fat32、path = パスの作業用バッファ (入出力。kMaxPathBytes + 1 バイト以上。path[0..len) が現在のパス)、
    //       len = path の現在の長さ (0 = ルート)、depth = 現在の階層 (ルート = 0)
    // 戻り値: Error::kOk = 成功 (バッファ不足で打ち切った場合を含む)、それ以外 = 読み込みエラー
    Error walk(Fat32 &fs, char *path, unsigned len, unsigned depth);

    // パスを文字列領域の末尾へ追加し、索引を 1 つ増やす。
    // 引数: path = 追加するパス (NUL 終端)、len = path の長さ (NUL を除く)
    // 戻り値: true = 追加した、false = 領域が足りない (truncated_ を true にする)
    bool add(const char *path, unsigned len);

    // 索引をパスの降順に並べ替える。
    // 引数: なし
    // 戻り値: なし
    void sort();

    // 索引から文字列のオフセットを読む。
    // 引数: i = 索引の番号 (0 〜 count_ - 1)
    // 戻り値: buf_ 先頭からの文字列のオフセット (バイト)
    std::uint16_t offset(std::size_t i) const;

    // 索引へ文字列のオフセットを書く。
    // 引数: i = 索引の番号、value = buf_ 先頭からの文字列のオフセット (バイト)
    // 戻り値: なし
    void set_offset(std::size_t i, std::uint16_t value);

    std::uint8_t *buf_;  // 呼び出し側から渡されたバッファ
    std::size_t size_;   // 使うバイト数 (偶数、最大 65534)
    std::size_t used_ = 0;   // 文字列領域の使用バイト数
    std::size_t count_ = 0;  // 登録済みの曲数
    bool truncated_ = false;
};

}  // namespace file_sys

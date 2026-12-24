#pragma once

#include <cstdint>

#include "flash_store.hpp"

// SD カードを使わず、PC (USB) から少しずつ届くデータで FONT / GAME / FIRM を書き込む。
// 内容は SD 用の FONT.BIN / GAME.BIN / FIRM.BIN と同じで、検証の考え方も write_from_sd / stage_from_sd と同じ。
//   FONT / GAME: ヘッダ (先頭 32 バイト) は RAM に取っておき、データの読み戻し照合が済んでから最後に書く
//                (途中で止まっても領域は未書き込み扱いになる)
//   FIRM: 外付け Flash の退避領域 (self_update::kStageBase) へ書き、finish() のあと self_update::apply() を呼ぶ
// データは kChunkBytes (= 1 セクタ) ごとに先頭から順に受け取り、受け取るたびにそのセクタを消して書く。
namespace flash_store {

// 書き込み先。
enum class Target : std::uint8_t { kNone = 0, kFont = 1, kGame = 2, kFirm = 3 };

class StreamWriter {
public:
    // 書き込みを始める。大きさの範囲を調べて状態を初期化するだけで、Flash には触らない。
    // 前の書き込みが途中なら捨てる。
    // 引数: target = 書き込み先 (kNone 以外)、total = 全体の大きさ (バイト)、crc = 全体の CRC32 (ヘッダ込み)
    // 戻り値: kOk = 開始した、kBadFile = target / 大きさが不正
    Result begin(Target target, std::uint32_t total, std::uint32_t crc);

    // 次の 1 塊を書く (そのセクタを消してから書く)。offset は written() と同じで、len は
    // min(kChunkBytes, total - offset) であること。FONT / GAME は最初の塊でヘッダを検査する。
    // 引数: offset = 全体の中の位置 (バイト)、data = データ (len バイト、NULL 不可)、len = バイト数
    // 戻り値: kOk = 書いた、kBadFile = 順序・長さ・ヘッダが不正 (書き込みは中止)、kFlashFail = 消去 / 書き込みに失敗
    Result write(std::uint32_t offset, const std::uint8_t *data, std::uint32_t len);

    // 全体を受け取ったあとで検証して仕上げる。受信データの CRC32 を begin() の値と比べ、Flash を読み戻して照合する。
    // FONT / GAME はそのあとヘッダを書く。FIRM は成功したら呼び出し側が self_update::apply(total()) を呼ぶ。
    // 成功しても失敗しても書き込み中の状態は終わる。
    // 引数: buf = 作業バッファ (kChunkBytes 以上、NULL 不可)
    // 戻り値: kOk = 成功、kBadFile = 未完了 / CRC32 不一致 (ヘッダのデータ CRC32 との不一致を含む)、
    //         kFlashFail = 読み戻し不一致 / ヘッダの書き込み失敗
    Result finish(std::uint8_t *buf);

    // 書き込み中の状態を捨てる。消したセクタは戻らない (FONT / GAME はヘッダが無いので未書き込み扱い)。
    // 引数: なし
    // 戻り値: なし
    void abort() { target_ = Target::kNone; }

    // 書き込み中か。
    // 引数: なし
    // 戻り値: true = begin() 済みで finish() / abort() 前
    bool active() const { return target_ != Target::kNone; }

    // 書き込み先。
    // 引数: なし
    // 戻り値: Target (書き込み中でなければ kNone)
    Target target() const { return target_; }

    // 書き込み済みのバイト数。
    // 引数: なし
    // 戻り値: バイト数 (次の write() の offset)
    std::uint32_t written() const { return written_; }

    // 全体の大きさ。
    // 引数: なし
    // 戻り値: begin() で指定したバイト数
    std::uint32_t total() const { return total_; }

    // 書き込み先が受け付ける最大の大きさ。
    // 引数: target = 書き込み先
    // 戻り値: バイト数 (kNone は 0)
    static std::uint32_t max_bytes(Target target);

private:
    // 書き込み先の外付け Flash 上の先頭アドレス。
    // 引数: なし
    // 戻り値: アドレス
    std::uint32_t base() const;

    Target target_ = Target::kNone;
    std::uint32_t total_ = 0;
    std::uint32_t crc_ = 0;       // begin() で受け取った全体の CRC32
    std::uint32_t rx_crc_ = 0;    // 受け取ったデータの CRC32 (途中経過)
    std::uint32_t data_crc_ = 0;  // 受け取ったデータのうちヘッダを除いた部分の CRC32 (FONT / GAME の照合用)
    std::uint32_t written_ = 0;
    std::uint8_t header_[kHeaderBytes];  // FONT / GAME のヘッダ (最後に書く)
};

}  // namespace flash_store

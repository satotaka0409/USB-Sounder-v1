#pragma once

// デコーダの共通インタフェース (ByteSource / Decoder) の宣言。

#include <cstddef>
#include <cstdint>

// 圧縮音声のデコード側 (MP3 / FLAC)。ヒープは使わず、作業領域は decode::Arena から取る。
namespace decode {

// 入力データの供給元 (ファイルなど)。デコーダは読み出しと位置指定だけを使う
class ByteSource {
public:
    virtual ~ByteSource() = default;

    // 現在位置から最大 len バイトを読み、読んだ分だけ現在位置を進める。
    // 引数: buf = 読み込み先 (出力、len バイト以上)、len = 読みたいバイト数
    // 戻り値: 読めたバイト数 (0 = 終端またはエラー)
    virtual std::size_t read(void *buf, std::size_t len) = 0;

    // 現在位置を移す。
    // 引数: pos = 先頭からの絶対位置 (バイト)
    // 戻り値: true = 成功、false = 失敗
    virtual bool seek(std::uint32_t pos) = 0;

    // 現在位置を返す。
    // 引数: なし
    // 戻り値: 先頭からの現在位置 (バイト)
    virtual std::uint32_t tell() const = 0;

    // 全体のサイズを返す。
    // 引数: なし
    // 戻り値: データ全体のバイト数
    virtual std::uint32_t size() const = 0;
};

// 出力は常にステレオのインターリーブ (L, R, L, R...)。
// 各サンプルは I2sOut::buffer() と同じ 24bit 左詰めの 32bit (下位 8bit は 0)。モノラルは L = R にする
class Decoder {
public:
    virtual ~Decoder() = default;

    // 入力を解析してデコードできる状態にする。開いたあと、前に開いたデコーダは使えなくなる (Arena を共用するため)。
    // 引数: src = 入力の供給元 (close() まで有効であること)
    // 戻り値: true = 成功、false = 非対応の形式またはエラー
    virtual bool open(ByteSource &src) = 0;

    // デコーダを閉じて状態を初期化する (開いていなくても呼べる)。
    // 引数: なし
    // 戻り値: なし
    virtual void close() = 0;

    // サンプリング周波数を返す。
    // 引数: なし
    // 戻り値: サンプリング周波数 (Hz)
    virtual std::uint32_t sample_rate() const = 0;

    // 元ファイルのチャンネル数を返す (出力は常にステレオ)。
    // 引数: なし
    // 戻り値: チャンネル数
    virtual std::uint32_t channels() const = 0;

    // 全フレーム数を返す。
    // 引数: なし
    // 戻り値: 全フレーム数 (不明なときは 0)
    virtual std::uint64_t total_frames() const = 0;

    // 最大 frames フレームをデコードして out へ書く。
    // 引数: out = 出力先 (出力、frames x 2 サンプル分)、frames = 要求フレーム数
    // 戻り値: 書いたフレーム数 (0 = 終端またはエラー)
    virtual std::size_t read_frames(std::int32_t *out, std::size_t frames) = 0;

    // frame 番目のフレームへ移動する。
    // 引数: frame = 移動先のフレーム番号 (先頭 = 0)
    // 戻り値: true = 成功、false = 対応しない位置またはエラー
    virtual bool seek(std::uint64_t frame) = 0;
};

}  // namespace decode

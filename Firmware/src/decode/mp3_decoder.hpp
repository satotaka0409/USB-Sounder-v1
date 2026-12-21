#pragma once

// MP3 デコーダ (Decoder の実装) の宣言。

#include "decoder.hpp"

namespace decode {

// MP3 (MPEG-1/2/2.5 Layer I/II/III)。minimp3 (CC0) を使う。
//   - 先頭の ID3v2 タグは読み飛ばす
//   - seek() は先頭 (frame = 0) だけ対応 (VBR のシークテーブルは未対応)
//   - total_frames() は不明 (0)
//   - minimp3 は float 演算を使う。CPU の単精度 FPU (hard-float, -mabi=ilp32f) で計算する
class Mp3Decoder final : public Decoder {
public:
    // ID3v2 タグを読み飛ばして先頭の MP3 フレームをデコードし、サンプリング周波数とチャンネル数を確定する。
    // Arena を reset() してデコーダの作業領域 (Impl) を確保する。
    // 引数: src = 入力の供給元 (close() まで有効であること)
    // 戻り値: true = 成功、false = 作業領域が足りない、または MP3 フレームが見つからない
    bool open(ByteSource &src) override;

    // 状態を初期化する (Arena の領域は解放しない。開いていなくても呼べる)。
    // 引数: なし
    // 戻り値: なし
    void close() override;

    // 直近にデコードしたフレームのサンプリング周波数を返す。
    // 引数: なし
    // 戻り値: サンプリング周波数 (Hz)。open() 前は 0
    std::uint32_t sample_rate() const override { return hz_; }

    // 直近にデコードしたフレームのチャンネル数を返す。
    // 引数: なし
    // 戻り値: チャンネル数 (1 または 2)。open() 前は 0
    std::uint32_t channels() const override { return channels_; }

    // 全フレーム数を返す (MP3 では求めない)。
    // 引数: なし
    // 戻り値: 常に 0 (不明)
    std::uint64_t total_frames() const override { return 0; }

    // 最大 frames フレームをデコードして 24bit 左詰めのステレオで out へ書く (モノラルは L = R)。
    // 引数: out = 出力先 (出力、frames x 2 サンプル分)、frames = 要求フレーム数
    // 戻り値: 書いたフレーム数 (0 = 終端、または open() していない)
    std::size_t read_frames(std::int32_t *out, std::size_t frames) override;

    // 先頭 (frame = 0) へ巻き戻す。それ以外の位置は未対応。
    // 引数: frame = 移動先のフレーム番号 (0 のみ対応)
    // 戻り値: true = 成功、false = frame が 0 でない、open() していない、または入力のシークに失敗
    bool seek(std::uint64_t frame) override;

private:
    struct Impl;  // デコード用の作業データ (Arena 上に置く。mp3_decoder.cpp で定義)

    // 次の MP3 フレームを 1 つデコードして Impl の pcm に置く。
    // 引数: なし
    // 戻り値: true = 成功、false = 終端またはデータ不良で見つからない
    bool next_frame();

    // 入力バッファの未処理分を先頭へ詰め、バッファがいっぱいになるか入力が終わるまで読み足す。
    // 引数: なし
    // 戻り値: なし
    void refill();

    Impl *impl_ = nullptr;  // Arena 上の作業データ。nullptr = 未オープン
    ByteSource *src_ = nullptr;
    std::uint32_t hz_ = 0;
    std::uint32_t channels_ = 0;
    std::uint32_t data_start_ = 0;  // ID3v2 の次の位置
};

}  // namespace decode

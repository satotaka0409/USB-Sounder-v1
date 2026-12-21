#pragma once

// WAV デコーダ (Decoder の実装) の宣言。

#include "decoder.hpp"

namespace decode {

// WAV (RIFF/WAVE)。リニア PCM 8/16/24/32bit と IEEE float 32bit、1〜2ch に対応 (WAVE_FORMAT_EXTENSIBLE も可)。
// データはデコードせず読み出しながら 24bit 左詰めへ変換する。seek() は任意のフレームへ移動できる。
class WavDecoder final : public Decoder {
public:
    // RIFF/WAVE ヘッダを解析し、fmt チャンクと data チャンクの位置から再生の準備をする。
    // Arena を reset() して作業領域 (Impl) を確保する。
    // 引数: src = 入力の供給元 (close() まで有効であること)
    // 戻り値: true = 成功、false = 非対応の形式 (3ch 以上など)、壊れたヘッダ、または作業領域不足
    bool open(ByteSource &src) override;

    // 状態を初期化する (Arena の領域は解放しない。開いていなくても呼べる)。
    // 引数: なし
    // 戻り値: なし
    void close() override;

    // サンプリング周波数を返す。
    // 引数: なし
    // 戻り値: サンプリング周波数 (Hz)。open() 前は 0
    std::uint32_t sample_rate() const override { return hz_; }

    // チャンネル数を返す。
    // 引数: なし
    // 戻り値: チャンネル数 (1 または 2)。open() 前は 0
    std::uint32_t channels() const override { return channels_; }

    // 全フレーム数を返す (data チャンクのサイズから求めた値)。
    // 引数: なし
    // 戻り値: 全フレーム数。open() 前は 0
    std::uint64_t total_frames() const override { return total_; }

    // 最大 frames フレームを読んで 24bit 左詰めのステレオへ変換し、out へ書く (モノラルは L = R)。
    // 引数: out = 出力先 (出力、frames x 2 サンプル分)、frames = 要求フレーム数
    // 戻り値: 書いたフレーム数 (0 = 終端またはエラー、または open() していない)
    std::size_t read_frames(std::int32_t *out, std::size_t frames) override;

    // 任意のフレーム位置へ移動する。frame == total_frames() (終端) も可。
    // 引数: frame = 移動先のフレーム番号 (先頭 = 0)
    // 戻り値: true = 成功、false = 範囲外、open() していない、または入力のシークに失敗
    bool seek(std::uint64_t frame) override;

private:
    struct Impl;  // 読み出し用の作業データ (Arena 上に置く。wav_decoder.cpp で定義)
    Impl *impl_ = nullptr;  // nullptr = 未オープン
    ByteSource *src_ = nullptr;
    std::uint32_t hz_ = 0;
    std::uint32_t channels_ = 0;
    std::uint64_t total_ = 0;  // 全フレーム数
};

}  // namespace decode

#pragma once

// FLAC デコーダ (Decoder の実装) の宣言。

#include "decoder.hpp"

namespace decode {

// FLAC (ネイティブ FLAC のみ。Ogg FLAC は未対応)。dr_flac (パブリックドメイン / MIT-0) を使う。
//   - 作業領域は decode::Arena。最大ブロックサイズ x チャンネル x 4B が必要なため、
//     4096 サンプルのステレオまで (Arena::kBytes に収まらないファイルは open() が false)
//   - 2ch 以下のみ対応 (3ch 以上は open() が false)
//   - CRC の検査は無効 (DR_FLAC_NO_CRC)
//   - seek() は SEEKTABLE があればそれを使い、なければ先頭から読み進める
class FlacDecoder final : public Decoder {
public:
    // dr_flac でストリームを開く。Arena を reset() して dr_flac の作業領域を確保させる。
    // 引数: src = 入力の供給元 (close() まで有効であること)
    // 戻り値: true = 成功、false = FLAC として開けない、3ch 以上、または作業領域 (Arena) が足りない
    bool open(ByteSource &src) override;

    // dr_flac を閉じて状態を初期化する (開いていなくても呼べる)。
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

    // 全フレーム数を返す (STREAMINFO の値)。
    // 引数: なし
    // 戻り値: 全フレーム数 (不明なときは 0)
    std::uint64_t total_frames() const override { return total_; }

    // 最大 frames フレームをデコードして 24bit 左詰めのステレオで out へ書く (モノラルは L = R)。
    // 引数: out = 出力先 (出力、frames x 2 サンプル分)、frames = 要求フレーム数
    // 戻り値: 書いたフレーム数 (0 = 終端またはエラー、または open() していない)
    std::size_t read_frames(std::int32_t *out, std::size_t frames) override;

    // 指定フレームへ移動する (SEEKTABLE があれば利用する)。
    // 引数: frame = 移動先のフレーム番号 (先頭 = 0)
    // 戻り値: true = 成功、false = 失敗または open() していない
    bool seek(std::uint64_t frame) override;

private:
    void *flac_ = nullptr;  // drflac*。nullptr = 未オープン
    std::uint32_t hz_ = 0;
    std::uint32_t channels_ = 0;
    std::uint64_t total_ = 0;  // 全フレーム数
};

}  // namespace decode

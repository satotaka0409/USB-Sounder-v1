#pragma once

#include <cstdint>

#include "../io/i2s_in.hpp"

namespace sound {

// I2S 受信 (ADC → MCU) と USB 録音 (MCU → PC) をつなぐ橋渡し。
//   I2sIn の DMA (常時サーキュラ) → リング → read() (USB 割り込み) → 録音パケット
// I2S 側のクロック (TAC5212 または MCU のマスタ) と USB の SOF はずれるので、読み出し位置と DMA の書き込み位置の差
// (充填量) を kTargetFrames 付近に保つよう、1 パケットのフレーム数を公称値 ±1 で調整する (非同期 IN)。
//   - 開始時 / 再同期時は、書き込み位置の kTargetFrames 手前から読み始める
//   - 充填量が尽きた / DMA に追い越されそうになったら (xrun) 回数を数えて再同期する
// 使い方: init() → start() (I2S のクロックが出てから) → USB 割り込みで read() → stop()
class UsbCapture {
public:
    static constexpr std::uint32_t kRingFrames = 1024;  // 192kHz で約 5.3ms
    static constexpr std::uint32_t kTargetFrames = kRingFrames / 2;  // 目標の充填量 (フレーム)
    static constexpr std::uint32_t kSlackFrames = 64;   // 目標からこれ以上ずれたらフレーム数を ±1 する

    // I2sIn をこのリングで初期化する (受信はまだ始めない)。
    // 引数: なし
    // 戻り値: true = 成功、false = I2sIn の初期化に失敗
    bool init();

    // 受信を始めて、読み出しを有効にする。I2S のクロック (WS / BCLK) が出ている状態で呼ぶ。
    // 引数: なし
    // 戻り値: true = 開始した、false = WS が来ない (読み出しは無音のまま)
    bool start();

    // 読み出しを無効にして (以後 read() は無音)、受信を止める。
    // 引数: なし
    // 戻り値: なし
    void stop();

    // 録音ストリームの開始で、読み出し位置を再同期する。割り込みコンテキストから呼ばれる。
    // 引数: なし
    // 戻り値: なし
    void resync() { resync_ = true; }

    // 1 パケット分のフレームを読む (UsbAudioListener::on_capture_frames から呼ぶ。割り込みコンテキスト)。
    // 受信していなければ nominal フレームの無音を返す。
    // 引数: lr = 書き込み先 (出力。L/R 交互、上位に左詰めした 32bit)、nominal = 公称のフレーム数、
    //       max_frames = 書いてよい最大フレーム数
    // 戻り値: 書いたフレーム数 (nominal - 1 〜 nominal + 1、max_frames 以下)
    unsigned read(std::int32_t *lr, unsigned nominal, unsigned max_frames);

    // 取りこぼし / 追い越し (xrun) の回数。
    // 引数: なし
    // 戻り値: 回数 (起動からの累計)
    std::uint32_t xruns() const { return xruns_; }

private:
    io::I2sIn in_;
    alignas(4) std::int32_t ring_[kRingFrames * 2] = {};  // DMA の書き込み先 (上下 16bit が入れ替わった形)
    std::uint32_t tail_ = 0;         // 次に読むフレーム (read() だけが更新する)
    volatile bool running_ = false;  // true の間だけ read() がリングを読む
    volatile bool resync_ = true;    // 次の read() で読み出し位置を合わせ直す
    volatile std::uint32_t xruns_ = 0;
};

}  // namespace sound

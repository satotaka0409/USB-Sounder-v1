#pragma once

#include <cstdint>

#include "../io/i2s_out.hpp"
#include "../usb/usb_audio.hpp"

namespace sound {

// USB 再生 (PC → DAC) と I2S 送信をつなぐ橋渡し。
// I2S (TAC5212 側のクロック) がマスターで、USB は非同期モード (フィードバック付き) で追従する。
//   USB 受信 (割り込み)  → リングバッファ → service() (メインループ) → I2sOut の空き面
// リングの充填量を kTargetFrames に保つようにフィードバック値を毎マイクロフレーム更新する。
// 充填量が目標より多ければ PC へ送る量を減らし、少なければ増やす。
//   - 開始時や枯渇後は、目標量が溜まるまで無音を出す (プリバッファ)
//   - 枯渇 (underrun) / 溢れ (overrun) は回数を数える
// 使い方: UsbAudioDevice::set_listener(&playback) とし、メインループで service(i2s) を呼ぶ
class UsbPlayback final : public usb::UsbAudioListener {
public:
    static constexpr std::uint32_t kRingFrames = 2048;  // 2 のべき乗。192kHz で約 10.7ms
    static constexpr std::uint32_t kTargetFrames = kRingFrames / 2;  // リングの目標充填量 (フレーム)

    // UsbAudioDevice に紐付けて作る。公称フィードバック値を現在のサンプルレートから求めて設定する。
    // 引数: device = フィードバック値の設定先 (呼び出し側が寿命を保証する)
    // 戻り値: なし
    explicit UsbPlayback(usb::UsbAudioDevice &device);

    // I2sOut の空き面があればリングから埋める (なければ何もしない)。
    // メインループ、または I2sOut のフック (DMA 割り込み) のどちらか一方から呼ぶ。
    // 引数: i2s = 出力先の I2sOut
    // 戻り値: なし
    void service(io::I2sOut &i2s);

    // 枯渇 (underrun) の回数。
    // 引数: なし
    // 戻り値: 回数 (起動からの累計)
    std::uint32_t underruns() const { return underruns_; }

    // 溢れ (overrun) の回数。
    // 引数: なし
    // 戻り値: 回数 (起動からの累計。溢れたパケットを捨てた数)
    std::uint32_t overruns() const { return overruns_; }

    // --- UsbAudioListener の実装 (割り込みコンテキスト) ---

    // 再生の開始時に、リングを捨てる要求とフィードバック値の初期化を行う。
    // 引数: active = true で開始、false で停止 (停止では何もしない)
    // 戻り値: なし
    void on_playback_state(bool active) override;

    // サンプルレートの変更で、公称フィードバック値を計算し直す。リングも捨てる。
    // 引数: hz = サンプルレート (Hz)
    // 戻り値: なし
    void on_sample_rate(std::uint32_t hz) override;

    // 受信したフレーム (上位に左詰めした 32bit、L/R 交互) をリングへ書く。溢れるときはパケットごと捨てる。
    // 書いたあとでフィードバック値を更新する。
    // 引数: lr = 受信したサンプル、frames = フレーム数
    // 戻り値: なし
    void on_playback_frames(const std::int32_t *lr, unsigned frames) override;

private:
    // リングの充填量から、フィードバック値を更新する (移動平均を取り、目標との差に比例して公称値を補正)。
    // 引数: fill = 現在の充填量 (フレーム)
    // 戻り値: なし
    void update_feedback(std::uint32_t fill);

    // I2sOut の 1 面を、リングまたは無音で埋めて commit() する。
    // 引数: i2s = 出力先の I2sOut、h = 書き込む面
    // 戻り値: なし
    void fill_half(io::I2sOut &i2s, io::I2sOut::Half h);

    usb::UsbAudioDevice &device_;

    // 1 フレーム = L, R の 2 サンプル (24bit を上位に左詰めした 32bit)
    std::int32_t ring_[kRingFrames * 2] = {};
    volatile std::uint32_t head_ = 0;  // 書き込み側 (USB 割り込み) だけが更新する、通し番号のフレーム数
    volatile std::uint32_t tail_ = 0;  // 読み出し側 (service) だけが更新する
    volatile bool flush_ = false;      // 再生開始時にリングを捨てる要求 (service が処理する)
    bool prebuffering_ = true;  // 目標量が溜まるまで無音を出している (service 側だけが更新する)

    std::uint32_t nominal_ = 6u << 16;  // 公称のフィードバック値 (Q16.16、1 マイクロフレームあたりのサンプル数)
    std::int32_t fill_avg_q8_ = 0;      // 充填量 (フレーム) の移動平均、Q8
    volatile std::uint32_t underruns_ = 0;
    volatile std::uint32_t overruns_ = 0;
};

}  // namespace sound

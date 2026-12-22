#pragma once

#include <cstdint>

#include "usb_function.hpp"

// DAC / ADC モード用の USB Audio Class 2.0 機能 (2ch / 24bit PCM)。
//   再生 (PC → DAC): 等時 OUT (EP1) + フィードバック IN (EP2)。非同期モード
//   録音 (ADC → PC): 等時 IN (EP1)
//   サンプルレートは 44.1 / 48 / 88.2 / 96 / 176.4 / 192kHz (24bit)。
//   ハイスピード (480Mbps) 前提で、等時転送は 125us のマイクロフレームごとに 1 パケット (最大 150B)。
// 測定器モードなど別の機能は UsbFunction を継承して追加し、UsbDevice へ渡し替える。
namespace usb {

// アプリケーション側が実装する通知先。割り込みコンテキストから呼ばれる。
// 各メソッドは既定で何もしない (必要なものだけ override する)
class UsbAudioListener {
public:
    // 破棄する。
    // 引数: なし
    virtual ~UsbAudioListener() = default;

    // 再生ストリーム (PC → DAC) の開始 / 停止を通知する。割り込みコンテキストから呼ばれる。
    // 引数: active = true で開始 (alt 1)、false で停止 (alt 0・バスリセット・構成解除)
    // 戻り値: なし
    virtual void on_playback_state(bool /*active*/) {}

    // 録音ストリーム (ADC → PC) の開始 / 停止を通知する。割り込みコンテキストから呼ばれる。
    // 引数: active = true で開始 (alt 1)、false で停止 (alt 0・バスリセット・構成解除)
    // 戻り値: なし
    virtual void on_capture_state(bool /*active*/) {}

    // ホストがサンプルレートを変更したことを通知する (kRates のいずれか)。割り込みコンテキストから呼ばれる。
    // 引数: hz = 新しいサンプルレート (Hz)
    // 戻り値: なし
    virtual void on_sample_rate(std::uint32_t /*hz*/) {}

    // ホストが音量を変更したことを通知する。割り込みコンテキストから呼ばれる。
    // 引数: percent = 音量 (0〜100 %。-90dB〜0dB を直線的に割り当てた値)
    // 戻り値: なし
    virtual void on_volume(std::uint8_t /*percent*/) {}

    // ホストがミュートを変更したことを通知する。割り込みコンテキストから呼ばれる。
    // 引数: mute = true でミュート
    // 戻り値: なし
    virtual void on_mute(bool /*mute*/) {}

    // 再生データ (24bit リトルエンディアン、L/R 交互のパック形式)。1 マイクロフレームごとに受信する。
    // 割り込みコンテキストから呼ばれる。
    // 引数: data = 受信データ (この呼び出しの間だけ有効)、len = データのバイト数 (kBytesPerFrame 単位、最大 kMaxPacket)
    // 戻り値: なし
    virtual void on_playback_data(const std::uint8_t * /*data*/, std::uint16_t /*len*/) {}

    // 録音データ (同形式) を buf に最大 bytes バイト書く。割り込みコンテキストから呼ばれる。
    // 書いたバイト数が bytes に満たない分は 0 で送られる。
    // 引数: buf = 書き込み先 (出力。bytes バイト以上)、bytes = 書いてよい最大バイト数 (6 の倍数)
    // 戻り値: 実際に書いたバイト数 (bytes を超える値は bytes に丸められる)
    virtual std::uint16_t on_capture_data(std::uint8_t * /*buf*/, std::uint16_t /*bytes*/) { return 0; }
};

// USB Audio Class 2.0 の機能 (再生・録音・サンプルレート・音量 / ミュート・フィードバック)。
// ディスクリプタと、AudioControl のクラスリクエスト (EP0) も受け持つ。通知は UsbAudioListener へ渡す。
// UsbFunction のコールバックは割り込みコンテキストから呼ばれる
class UsbAudioDevice : public UsbFunction {
public:
    static constexpr std::uint8_t kEpPlayback = 0x01;  // OUT
    static constexpr std::uint8_t kEpCapture = 0x81;   // IN
    static constexpr std::uint8_t kEpFeedback = 0x82;  // IN
    static constexpr unsigned kBytesPerFrame = 6;         // 2ch x 24bit
    static constexpr std::uint32_t kUframesPerSec = 8000;  // ハイスピードのマイクロフレーム数/秒
    // 192kHz = 24 サンプル/マイクロフレーム = 144B。端数の繰り上がり (1 サンプル) を足した最大値
    static constexpr std::uint16_t kMaxPacket = 150;
    // 対応サンプルレート (Hz)
    static constexpr std::uint32_t kRates[] = {44100, 48000, 88200, 96000, 176400, 192000};
    static constexpr unsigned kRateCount = sizeof(kRates) / sizeof(kRates[0]);

    // 通知先を指定して作る。
    // 引数: listener = 通知先 (NULL 可。後から set_listener() で設定してもよい)
    // 戻り値: なし
    explicit UsbAudioDevice(UsbAudioListener *listener = nullptr) : listener_(listener) {}

    // 通知先を設定する。
    // 引数: l = 通知先 (NULL 可。NULL なら通知しない)
    // 戻り値: なし
    void set_listener(UsbAudioListener *l) { listener_ = l; }

    // 現在のサンプルレート (ホストが設定した値。初期値は 48000)。
    // 引数: なし
    // 戻り値: サンプルレート (Hz)
    std::uint32_t sample_rate() const { return rate_; }

    // 再生ストリームが有効か。
    // 引数: なし
    // 戻り値: true = 再生 (alt 1) 中
    bool playback_active() const { return playback_; }

    // 録音ストリームが有効か。
    // 引数: なし
    // 戻り値: true = 録音 (alt 1) 中
    bool capture_active() const { return capture_; }

    // フィードバック値 (1 マイクロフレーム = 125us あたりのサンプル数、Q16.16)。I2S の実レートから算出して渡す。
    // 次にフィードバックを送るときから反映される。例: 48kHz ちょうどなら 6 << 16
    // 引数: q16_16 = 1 マイクロフレームあたりのサンプル数 (Q16.16)
    // 戻り値: なし
    void set_feedback(std::uint32_t q16_16) { feedback_ = q16_16; }

    // --- UsbFunction の実装 ---

    // デバイスディスクリプタ (18B) を返す。
    // 引数: len = 長さ (出力、バイト)
    // 戻り値: ディスクリプタ (static な配列。NULL にはならない)
    const std::uint8_t *device_descriptor(std::uint16_t &len) override;

    // 構成ディスクリプタ (IAD + AudioControl + 再生 / 録音 AudioStreaming を含む全体) を返す。
    // 引数: len = 全体の長さ (出力、バイト)
    // 戻り値: ディスクリプタ (static な配列。NULL にはならない)
    const std::uint8_t *config_descriptor(std::uint16_t &len) override;

    // 文字列ディスクリプタ用の ASCII 文字列を返す。
    // 引数: index = 文字列インデックス (1 = 製造元、2 = 製品名)
    // 戻り値: 文字列 (static)。該当なしは NULL
    const char *string(std::uint8_t index) override;

    // バスリセットで、再生 / 録音を停止する。
    // 引数: なし
    // 戻り値: なし
    void on_bus_reset() override;

    // 構成が解除されたら (cfg = 0)、再生 / 録音を停止する。
    // 引数: cfg = 構成値 (0 = 未構成)
    // 戻り値: なし
    void on_configured(std::uint8_t cfg) override;

    // AudioStreaming の alt 切り替え (alt 1 でエンドポイントを開いて送受信を始める、alt 0 で閉じる)。
    // 引数: itf = インターフェース番号 (0 = AudioControl、1 = 再生、2 = 録音)、alt = 代替設定 (0 または 1)
    // 戻り値: true = 受け付けた、false = 範囲外 (STALL になる)
    bool on_set_interface(std::uint8_t itf, std::uint8_t alt) override;

    // 現在の代替設定を返す。
    // 引数: itf = インターフェース番号 (1 = 再生、2 = 録音。それ以外は 0 を返す)
    // 戻り値: 0 または 1
    std::uint8_t get_interface(std::uint8_t itf) override;

    // AudioControl のクラスリクエスト (GET) を処理する。
    // クロックソース (サンプルレートの CUR / RANGE、有効性) と、
    // フィーチャユニット (ミュート・音量の CUR / RANGE) に対応する。
    // 引数: s = SETUP パケット、data = 返すデータ (出力。内部バッファ)、len = データのバイト数 (出力)
    // 戻り値: kOk = 応答あり、kStall = 未対応
    ControlResult on_control_in(const SetupPacket &s, const std::uint8_t *&data, std::uint16_t &len) override;

    // AudioControl のクラスリクエスト (SET_CUR) を処理する。サンプルレート・ミュート・音量を設定して通知する。
    // 引数: s = SETUP パケット、data = 受信データ、len = データのバイト数
    // 戻り値: kOk = 受け付けた、kStall = 未対応・長さ不一致・非対応のサンプルレート
    ControlResult on_control_out(const SetupPacket &s, const std::uint8_t *data, std::uint16_t len) override;

    // IN 送信完了で、次のフィードバック / 録音パケットを予約する。
    // 引数: ep = 完了した IN エンドポイントのアドレス
    // 戻り値: なし
    void on_in_complete(std::uint8_t ep) override;

    // 再生データを受信したら、リスナーへ渡す。
    // 引数: ep = エンドポイントのアドレス、data = 受信データ、len = バイト数
    // 戻り値: なし
    void on_out_complete(std::uint8_t ep, const std::uint8_t *data, std::uint16_t len) override;

private:
    // 再生 / 録音のエンドポイントを閉じて、有効なストリームを停止する (リスナーへ通知する)。
    // 引数: なし
    // 戻り値: なし
    void stop_streams();

    // フィードバック値 (feedback_) を EP2 IN へ予約する。
    // 引数: なし
    // 戻り値: なし
    void send_feedback();

    // 録音データ 1 パケット (1 マイクロフレーム分) を EP1 IN へ予約する。
    // 引数: なし
    // 戻り値: なし
    void send_capture_packet();

    // サンプルレートを設定する。フィードバック値を公称値に戻し、リスナーへ通知する。
    // 引数: hz = サンプルレート (Hz。kRates のいずれか)
    // 戻り値: true = 設定した、false = 非対応のレート
    bool set_rate(std::uint32_t hz);

    // 現在の音量を 0〜100 % にして返す。
    // 引数: なし
    // 戻り値: 音量 (%。-90dB〜0dB を 0〜100 に直線で割り当てた値)
    std::uint8_t volume_percent() const;

    UsbAudioListener *listener_;
    std::uint32_t rate_ = 48000;  // 現在のサンプルレート (Hz)
    std::uint32_t feedback_ = 6u << 16;  // 48kHz / 8000
    std::int16_t volume_db256_ = -16128;  // 1/256 dB 単位 (初期は 30%)
    bool mute_ = false;
    bool playback_ = false;  // 再生ストリームが有効 (alt 1)
    bool capture_ = false;   // 録音ストリームが有効 (alt 1)
    std::uint32_t capture_acc_ = 0;  // 1 マイクロフレームあたりのサンプル数の端数 (rate/8000) を持ち越す

    std::uint8_t ctl_buf_[80];  // サンプルレートの RANGE 応答 (2 + 12 x 6 = 74B) が入る大きさ
    std::uint8_t cap_buf_[kMaxPacket];  // 録音パケットの組み立て用
    std::uint8_t fb_buf_[4];            // フィードバック値 (Q16.16、リトルエンディアン) の送信用
};

}  // namespace usb

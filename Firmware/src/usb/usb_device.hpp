#pragma once

#include <cstdint>

#include "usb_function.hpp"
#include "usb_port.hpp"

namespace usb {

// USB デバイスの共通部分 (列挙と EP0 の制御転送)。
// 標準リクエストを処理し、機能固有の部分は UsbFunction へ委譲する。
// UsbPortListener のコールバックは割り込みコンテキストから呼ばれる。
// 使い方: UsbDevice dev(port); dev.start(audio_function);
//   モード切替: dev.stop() → dev.start(別の UsbFunction) で再列挙する
class UsbDevice : public UsbPortListener {
public:
    // デバイスの状態 (USB 2.0 の 9.1 節)
    enum class State : std::uint8_t { kDetached, kDefault, kAddressed, kConfigured };

    // コントローラを指定して作る。
    // 引数: port = USB デバイスコントローラ (呼び出し側が寿命を保証する)
    // 戻り値: なし
    explicit UsbDevice(UsbPort &port) : port_(port) {}

    // fn を機能として接続する (ホストから見えるようになる)。
    // すでに接続中なら先に stop() する。コントローラの初期化に失敗すると接続しない。
    // 引数: fn = 接続する機能 (呼び出し側が寿命を保証する)
    // 戻り値: true = 接続した、false = コントローラの初期化に失敗
    bool start(UsbFunction &fn);

    // 切り離す (ホストからはデバイスが抜けたように見える)。接続していなければ何もしない。
    // 引数: なし
    // 戻り値: なし
    void stop();

    // 現在の状態。
    // 引数: なし
    // 戻り値: State (kDetached = 未接続、kDefault = アドレス未設定、kAddressed = 未構成、kConfigured = 構成済み)
    State state() const { return state_; }

    // 構成済みか。
    // 引数: なし
    // 戻り値: true = SET_CONFIGURATION で構成済み
    bool configured() const { return state_ == State::kConfigured; }

    // --- UsbPortListener の実装 (割り込みコンテキスト) ---

    // バスリセット: 構成を破棄して Default 状態 (アドレス 0) に戻す。
    // 引数: なし
    // 戻り値: なし
    void on_bus_reset() override;

    // SETUP パケットの受信: 標準リクエストは自分で、クラス / ベンダリクエストは UsbFunction で処理して
    // データステージ / ステータスステージへ進む。処理できなければ EP0 を STALL する。
    // 引数: s = 受信した SETUP パケット
    // 戻り値: なし
    void on_setup(const SetupPacket &s) override;

    // IN 送信完了: EP0 はデータステージの続きの送信とアドレスの反映、それ以外は UsbFunction へ渡す (構成済みのときだけ)。
    // 引数: ep = 完了した IN エンドポイントのアドレス
    // 戻り値: なし
    void on_in_complete(std::uint8_t ep) override;

    // OUT 受信: EP0 はデータステージの蓄積と処理、その他は UsbFunction へ渡す (構成済みのときだけ)。
    // 引数: ep = エンドポイント番号、data = 受信データ (この呼び出しの間だけ有効)、len = バイト数
    // 戻り値: なし
    void on_out_complete(std::uint8_t ep, const std::uint8_t *data, std::uint16_t len) override;

    // SOF: 構成済みのとき UsbFunction へ渡す。
    // 引数: なし
    // 戻り値: なし
    void on_sof() override;

private:
    // EP0 の制御転送の段階
    enum class Ep0Phase : std::uint8_t { kIdle, kDataIn, kDataOut, kStatusIn };

    // 標準リクエストを処理する (IN の応答は data / len へ返す)。
    // 引数: s = SETUP パケット、data = 返すデータ (出力。IN のとき)、len = データのバイト数 (出力)
    // 戻り値: true = 処理した、false = 未対応 (STALL にする)
    bool handle_standard(const SetupPacket &s, const std::uint8_t *&data, std::uint16_t &len);

    // GET_DESCRIPTOR を処理する (デバイス / 構成 / BOS / 文字列 / デバイスクオリファイア)。
    // 引数: s = SETUP パケット、data = 返すディスクリプタ (出力)、len = そのバイト数 (出力)
    // 戻り値: true = 処理した、false = 未対応 (STALL にする)
    bool handle_get_descriptor(const SetupPacket &s, const std::uint8_t *&data, std::uint16_t &len);

    // EP0 の IN データステージを開始する。
    // 引数: data = 送るデータ (送信完了まで有効)、len = バイト数
    // 戻り値: なし
    void send_control_data(const std::uint8_t *data, std::uint16_t len);

    // 次の IN パケット (最大 kEp0Size バイト、または終端のゼロ長パケット) を EP0 へ予約する。
    // 引数: なし
    // 戻り値: なし
    void send_next_chunk();

    // ステータスステージのゼロ長 IN を予約する。
    // 引数: なし
    // 戻り値: なし
    void send_status();

    // EP0 の IN / OUT を STALL して、制御転送を終える。
    // 引数: なし
    // 戻り値: なし
    void stall_ep0();

    UsbPort &port_;
    UsbFunction *fn_ = nullptr;  // 接続中の機能 (未接続なら NULL)
    State state_ = State::kDetached;
    Ep0Phase phase_ = Ep0Phase::kIdle;
    SetupPacket setup_{};  // 処理中の SETUP パケット

    // EP0 IN データステージ
    const std::uint8_t *tx_ptr_ = nullptr;  // 送信データ
    std::uint16_t tx_len_ = 0;              // 送信データの全体バイト数
    std::uint16_t tx_sent_ = 0;             // 送信予約済みのバイト数
    bool tx_zlp_pending_ = false;           // 最後にゼロ長パケットを送る必要がある

    // EP0 OUT データステージ (SET_CUR 等の短いデータのみ)
    std::uint8_t rx_buf_[kEp0Size];
    std::uint16_t rx_len_ = 0;

    std::uint8_t pending_address_ = 0;  // SET_ADDRESS で指定されたアドレス (ステータスステージ完了後に反映)
    bool address_pending_ = false;
    std::uint8_t config_ = 0;  // 現在の構成値 (0 = 未構成)
    std::uint8_t scratch_[64];  // 小さな応答 / 文字列ディスクリプタの組み立て用
};

}  // namespace usb

#pragma once

// USB デバイスコントローラの抽象 (UsbPort) と、そこからの通知を受ける側 (UsbPortListener)。

#include <cstdint>

#include "usb_defs.hpp"

namespace usb {

// USB ペリフェラルからの通知を受ける側 (UsbDevice が実装する)。
// ドライバの割り込みコンテキストから呼ばれるので、処理は軽く保つこと
class UsbPortListener {
public:
    // 破棄する。
    // 引数: なし
    virtual ~UsbPortListener() = default;

    // バスリセットを検出した。
    // 引数: なし
    // 戻り値: なし
    virtual void on_bus_reset() = 0;

    // EP0 で SETUP パケットを受信した。
    // 引数: setup = 受信した SETUP パケット
    // 戻り値: なし
    virtual void on_setup(const SetupPacket &setup) = 0;

    // IN パケットをホストが受け取った (次のパケットを write() してよい)。
    // 引数: ep = IN エンドポイントのアドレス (EP0 は kEpDirIn)
    // 戻り値: なし
    virtual void on_in_complete(std::uint8_t ep) = 0;

    // OUT パケットを受信した。data はコールバックの間だけ有効。
    // 引数: ep = エンドポイント番号 (EP0 は 0)、data = 受信データ、len = バイト数 (0 ならゼロ長パケット)
    // 戻り値: なし
    virtual void on_out_complete(std::uint8_t ep, const std::uint8_t *data, std::uint16_t len) = 0;

    // SOF (フレーム開始) を受信した。既定は何もしない。
    // 引数: なし
    // 戻り値: なし
    virtual void on_sof() {}

    // バスのサスペンドを検出した。既定は何もしない。
    // 引数: なし
    // 戻り値: なし
    virtual void on_suspend() {}

    // バスのレジューム (サスペンド解除) を検出した。既定は何もしない。
    // 引数: なし
    // 戻り値: なし
    virtual void on_resume() {}
};

// USB デバイスコントローラの抽象。SoC 固有の実装 (例: CH32V307 の USBHS) がこれを継承する。
// EP0 (制御) はコントローラ初期化時に自動で開き、SETUP を on_setup() で通知する
class UsbPort {
public:
    // 破棄する。
    // 引数: なし
    virtual ~UsbPort() = default;

    // コントローラを初期化して、通知先を登録する (まだホストには見えない)。
    // 引数: listener = 通知先 (割り込みコンテキストから呼ばれる。寿命は呼び出し側が保証する)
    // 戻り値: true = 成功、false = 失敗
    virtual bool init(UsbPortListener *listener) = 0;

    // D+ プルアップを有効にしてホストに接続を見せる。
    // 引数: なし
    // 戻り値: なし
    virtual void connect() = 0;

    // 切り離す (モード切替時の再列挙に使う)。
    // 引数: なし
    // 戻り値: なし
    virtual void disconnect() = 0;

    // デバイスアドレスを設定する。
    // 引数: address = アドレス (0〜127)
    // 戻り値: なし
    virtual void set_address(std::uint8_t address) = 0;

    // エンドポイントを開く。
    // 引数: ep = エンドポイントアドレス (bit7 = IN)、type = 転送タイプ、mps = 最大パケットサイズ (バイト)
    // 戻り値: true = 開いた、false = 失敗
    virtual bool open_endpoint(std::uint8_t ep, EpType type, std::uint16_t mps) = 0;

    // エンドポイントを閉じる。
    // 引数: ep = エンドポイントアドレス (bit7 = IN)
    // 戻り値: なし
    virtual void close_endpoint(std::uint8_t ep) = 0;

    // IN エンドポイントへ 1 パケット送信を予約する (data は内部バッファへコピーされる)。
    // len=0 でゼロ長パケット。
    // 引数: ep = IN エンドポイントのアドレス、data = 送信データ (len = 0 なら NULL 可)、len = バイト数
    // 戻り値: true = 予約した、false = 前のパケットが未送信
    virtual bool write(std::uint8_t ep, const std::uint8_t *data, std::uint16_t len) = 0;

    // エンドポイントを STALL にする。
    // 引数: ep = エンドポイントアドレス (bit7 = IN)
    // 戻り値: なし
    virtual void stall(std::uint8_t ep) = 0;
};

}  // namespace usb

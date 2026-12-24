#pragma once

// USB の機能 (オーディオ、測定器など) の基底クラス UsbFunction。UsbDevice が標準リクエストを処理し、機能固有の部分を委譲する。

#include <cstdint>

#include "usb_defs.hpp"
#include "usb_port.hpp"

namespace usb {

// 制御転送 (クラス / ベンダリクエスト) の処理結果
enum class ControlResult : std::uint8_t { kOk, kStall };  // kOk = 受け付けた、kStall = EP0 を STALL する

// USB の「機能」(オーディオ、測定器など) の基底クラス。
// UsbDevice は列挙 (標準リクエスト) を担当し、機能固有の内容はこのクラスへ委譲する。
// 動作モードを切り替えるときは別の UsbFunction を UsbDevice に渡して再列挙する。
// コールバックは割り込みコンテキストから呼ばれる
class UsbFunction {
public:
    // 破棄する。
    // 引数: なし
    virtual ~UsbFunction() = default;

    // --- ディスクリプタ (static な配列を返す) ---

    // デバイスディスクリプタを返す。
    // 引数: len = ディスクリプタのバイト数 (出力)
    // 戻り値: ディスクリプタ (呼び出しのあとも有効な配列)。無ければ NULL (STALL になる)
    virtual const std::uint8_t *device_descriptor(std::uint16_t &len) = 0;

    // 構成ディスクリプタ (インターフェース・エンドポイントを含む全体) を返す。
    // 引数: len = ディスクリプタ全体のバイト数 (出力)
    // 戻り値: ディスクリプタ (呼び出しのあとも有効な配列)。無ければ NULL (STALL になる)
    virtual const std::uint8_t *config_descriptor(std::uint16_t &len) = 0;

    // 文字列ディスクリプタ用の文字列 (ASCII)。index 0 は言語 ID なので呼ばれない。
    // 引数: index = 文字列インデックス (1 以上)
    // 戻り値: 文字列 (終端あり)。無ければ NULL (STALL になる)
    virtual const char *string(std::uint8_t index) = 0;

    // BOS ディスクリプタ (デバイス能力を含む全体) を返す。bcdUSB を 0x0201 以上にした機能だけが返す。
    // 引数: len = ディスクリプタ全体のバイト数 (出力)
    // 戻り値: ディスクリプタ (呼び出しのあとも有効な配列)。無ければ NULL (既定。STALL になる)
    virtual const std::uint8_t *bos_descriptor(std::uint16_t & /*len*/) { return nullptr; }

    // --- 状態通知 ---

    // バスリセットを通知する (構成は UsbDevice が on_configured(0) で解除済み)。
    // 引数: なし
    // 戻り値: なし
    virtual void on_bus_reset() {}

    // SET_CONFIGURATION。cfg = 0 は未構成に戻る。エンドポイントは必要に応じて port() で開閉する。
    // 引数: cfg = 構成値 (0 = 未構成、1 = 構成済み)
    // 戻り値: なし
    virtual void on_configured(std::uint8_t /*cfg*/) {}

    // SET_INTERFACE。
    // 引数: itf = インターフェース番号、alt = 代替設定
    // 戻り値: true = 受け付けた、false = 受け付けられない (STALL を返す)
    virtual bool on_set_interface(std::uint8_t /*itf*/, std::uint8_t /*alt*/) { return false; }

    // GET_INTERFACE。
    // 引数: itf = インターフェース番号
    // 戻り値: 現在の代替設定
    virtual std::uint8_t get_interface(std::uint8_t /*itf*/) { return 0; }

    // CLEAR_FEATURE(ENDPOINT_HALT) を通知する (構成済みのときだけ)。バルクのデータトグルを DATA0 に戻すのに使う。
    // 引数: ep = エンドポイントアドレス (bit7 = IN、EP0 は通知しない)
    // 戻り値: なし
    virtual void on_clear_halt(std::uint8_t /*ep*/) {}

    // --- クラス / ベンダリクエスト (EP0) ---

    // デバイス → ホストのリクエスト: data / len に返すデータを設定する (次のリクエストまで有効にしておく)。
    // 引数: setup = SETUP パケット、data = 返すデータ (出力)、len = そのバイト数 (出力)
    // 戻り値: kOk = 応答あり、kStall = 未対応 (既定)
    virtual ControlResult on_control_in(const SetupPacket & /*setup*/, const std::uint8_t *& /*data*/,
                                        std::uint16_t & /*len*/) {
        return ControlResult::kStall;
    }

    // ホスト → デバイスのリクエスト: データステージ受信後 (データなしなら len=0) に呼ばれる。
    // 引数: setup = SETUP パケット、data = 受信データ (データなしなら NULL)、len = そのバイト数
    // 戻り値: kOk = 受け付けた、kStall = 未対応 (既定)
    virtual ControlResult on_control_out(const SetupPacket & /*setup*/, const std::uint8_t * /*data*/,
                                         std::uint16_t /*len*/) {
        return ControlResult::kStall;
    }

    // --- データエンドポイント ---

    // IN パケットをホストが受け取った (次のパケットを port() で write() してよい)。
    // 引数: ep = IN エンドポイントのアドレス (bit7 = 1)
    // 戻り値: なし
    virtual void on_in_complete(std::uint8_t /*ep*/) {}

    // OUT パケットを受信した。
    // 引数: ep = OUT エンドポイントのアドレス、data = 受信データ (この呼び出しの間だけ有効)、len = バイト数
    // 戻り値: なし
    virtual void on_out_complete(std::uint8_t /*ep*/, const std::uint8_t * /*data*/, std::uint16_t /*len*/) {}

    // SOF (フレーム開始) を通知する (構成済みのときだけ)。
    // 引数: なし
    // 戻り値: なし
    virtual void on_sof() {}

    // UsbDevice が start() で設定する。
    // 引数: port = USB デバイスコントローラ
    // 戻り値: なし
    void attach(UsbPort *port) { port_ = port; }

protected:
    // 接続先のコントローラ (エンドポイントの開閉や write() に使う)。
    // 引数: なし
    // 戻り値: UsbPort (attach() 前は NULL)
    UsbPort *port() { return port_; }

private:
    UsbPort *port_ = nullptr;
};

}  // namespace usb

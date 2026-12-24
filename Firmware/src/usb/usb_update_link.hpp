#pragma once

#include <cstdint>

#include "update_protocol.hpp"
#include "usb_function.hpp"

// 更新ツール用のベンダインターフェース (クラス 0xFF、バルク OUT / IN 1 本ずつ) の通信部分。
// UsbFunction を継承した機能 (UsbAudioDevice など) が、構成ディスクリプタへ USB_UPDATE_ITF_DESC を入れ、
// BOS・ベンダリクエスト・バルクのコールバックをこのクラスへ渡して使う。
// Windows は BOS の MS OS 2.0 ディスクリプタ (CompatibleID "WINUSB") を見て、ドライバなしで WinUSB を割り当てる。
// 要求の組み立て (割り込み) と処理 (メインループ) を分けたストップ・アンド・ウェイト方式。
// 処理中に届いたパケットは捨てる (PC は応答を受け取るまで次を送らない約束)。
namespace usb {

class UsbUpdateLink {
public:
    static constexpr std::uint8_t kEpOut = 0x03;          // バルク OUT (PC → 本体)
    static constexpr std::uint8_t kEpIn = 0x83;           // バルク IN (本体 → PC)
    static constexpr std::uint16_t kMaxPacket = 512;      // ハイスピードのバルクの最大パケット
    static constexpr std::uint8_t kVendorCode = 0x20;     // MS OS 2.0 ディスクリプタを返すベンダリクエストの bRequest
    static constexpr std::uint16_t kItfDescBytes = 23;    // USB_UPDATE_ITF_DESC の長さ (インターフェース + EP x 2)
    static constexpr std::uint16_t kMsOsBytes = 178;      // MS OS 2.0 ディスクリプタセットの長さ
    static constexpr std::uint16_t kBosBytes = 40;        // BOS ディスクリプタの長さ

    // インターフェース番号を指定して作る (MS OS 2.0 の機能サブセットに使う)。
    // 引数: itf = このベンダインターフェースの番号 (構成ディスクリプタの USB_UPDATE_ITF_DESC と同じ値)
    // 戻り値: なし
    explicit UsbUpdateLink(std::uint8_t itf);

    // --- UsbFunction から呼ぶ (割り込みコンテキスト) ---

    // BOS ディスクリプタ (USB 2.0 拡張 + MS OS 2.0 プラットフォーム能力) を返す。
    // 引数: len = 長さ (出力、バイト)
    // 戻り値: ディスクリプタ (static な配列)
    static const std::uint8_t *bos_descriptor(std::uint16_t &len);

    // MS OS 2.0 ディスクリプタセットを返すベンダリクエスト (bRequest = kVendorCode、wIndex = 7) なら応答する。
    // 引数: s = SETUP パケット、data = 返すデータ (出力)、len = そのバイト数 (出力)
    // 戻り値: true = 処理した (kOk を返すこと)、false = このクラスの要求ではない
    bool on_control_in(const SetupPacket &s, const std::uint8_t *&data, std::uint16_t &len);

    // 構成 / 構成解除で、バルクのエンドポイントを開閉して受信状態を初期化する。
    // 引数: port = USB コントローラ、configured = true で構成済み (開く)、false で解除 (閉じる)
    // 戻り値: なし
    void on_configured(UsbPort &port, bool configured);

    // CLEAR_FEATURE(ENDPOINT_HALT) で、そのエンドポイントを開き直してデータトグルを DATA0 に戻す。
    // 引数: port = USB コントローラ、ep = エンドポイントアドレス (kEpOut / kEpIn 以外は無視)
    // 戻り値: なし
    void on_clear_halt(UsbPort &port, std::uint8_t ep);

    // バルク OUT のパケットを要求バッファへ積む。ヘッダのペイロード長まで揃うか、途中で短いパケットが来たら完成。
    // 引数: data = 受信データ (この呼び出しの間だけ有効)、len = バイト数
    // 戻り値: なし
    void on_out_complete(const std::uint8_t *data, std::uint16_t len);

    // バルク IN (応答) の送信完了を記録する。
    // 引数: なし
    // 戻り値: なし
    void on_in_complete() { tx_busy_ = false; }

    // --- メインループから呼ぶ ---

    // 処理待ちの要求があるか。
    // 引数: なし
    // 戻り値: true = request() で取り出せる
    bool ready() const { return ready_; }

    // 処理待ちの要求を返す。respond() を呼ぶまで中身は変わらない。
    // respond() の前なら、要求を読み終えたあとの作業バッファとして書き換えてもよい (kMaxRequestBytes)。
    // 引数: len = 受信したバイト数 (出力)、ok = 出力。false なら長さが不正 (ヘッダのペイロード長と不一致)
    // 戻り値: 要求の先頭 (ready() が false のときも有効なバッファを返す)
    std::uint8_t *request(std::uint32_t &len, bool &ok) {
        len = rx_len_;
        ok = !bad_;
        return buf_;
    }

    // 応答 (kResponseBytes) をバルク IN へ予約し、次の要求を受け付ける。
    // 引数: resp = 応答 (update::kResponseBytes バイト、NULL 不可)
    // 戻り値: なし
    void respond(const std::uint8_t *resp);

    // 予約した応答を PC が受け取ったか。
    // 引数: なし
    // 戻り値: true = 送信済み (または未構成で送れない)
    bool response_sent() const { return !tx_busy_ || !configured_; }

private:
    // 受信状態を空にする。
    // 引数: なし
    // 戻り値: なし
    void reset_rx();

    UsbPort *port_ = nullptr;
    volatile bool configured_ = false;
    volatile bool ready_ = false;   // 要求が揃った (メインループの処理待ち)
    volatile bool bad_ = false;     // 揃った要求の長さが不正
    volatile bool tx_busy_ = false; // 応答を送信中
    volatile std::uint32_t rx_len_ = 0;
    std::uint8_t msos_[kMsOsBytes];                  // MS OS 2.0 ディスクリプタセット (構築時に組み立てる)
    std::uint8_t buf_[update::kMaxRequestBytes];     // 要求の組み立て / 処理中の作業バッファ
};

}  // namespace usb

// 構成ディスクリプタへ入れるベンダインターフェース (alt 0、EP 2 本、クラス 0xFF) の記述 (kItfDescBytes バイト)。
// itf = インターフェース番号、istr = インターフェース名の文字列インデックス (0 = なし)
#define USB_UPDATE_ITF_DESC(itf, istr)                                                                 \
    9, ::usb::kDescInterface, (itf), 0, 2, 0xFF, 0x00, 0x00, (istr),                                   \
    7, ::usb::kDescEndpoint, ::usb::UsbUpdateLink::kEpOut, 0x02, USB_LE16(::usb::UsbUpdateLink::kMaxPacket), 0, \
    7, ::usb::kDescEndpoint, ::usb::UsbUpdateLink::kEpIn, 0x02, USB_LE16(::usb::UsbUpdateLink::kMaxPacket), 0

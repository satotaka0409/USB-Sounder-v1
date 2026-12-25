#pragma once

#include <cstdint>

#include "../usb/usb_port.hpp"

namespace io {

// CH32V307 内蔵 USBHS (480Mbps、内蔵 PHY: PB6=DM / PB7=DP) のデバイスコントローラ。
// usb::UsbPort を実装する。インスタンスは 1 つだけで、割り込みハンドラから handle_irq() が呼ばれる。
//   - エンドポイントは EP1〜kMaxEndpoint (IN / OUT 独立)。バッファは内部に静的確保 (各 kEpBufSize)
//   - IN / OUT ともソフトウェアのダブルバッファ (各 2 面)
//   - IN: write() は送信中でももう 1 パケットだけ予約できる (3 つ目は false)
//   - OUT: 受信完了で DMA 先を反転してから on_out_complete() を呼ぶので、
//     コールバック中に次のパケットが来ても上書きされない (渡したバッファは次の OUT 完了まで有効)
//   - 基準クロックに HSE (8MHz) が必要。init() で HSE を起動する
//   - SOF / サスペンド / レジュームの通知 (on_sof / on_suspend / on_resume) は未対応 (サスペンド割り込みはフラグを消すだけ)
class UsbHs final : public usb::UsbPort {
public:
    static constexpr unsigned kMaxEndpoint = 4;       // 使えるエンドポイント番号の最大値 (EP1〜kMaxEndpoint)
    static constexpr std::uint16_t kEpBufSize = 512;  // 1 エンドポイント・1 面あたりのバッファ (バイト) = 最大パケットサイズの上限

    // 唯一のインスタンスを返す (初回呼び出し時に生成する)。
    // 引数: なし
    // 戻り値: UsbHs のインスタンスへの参照
    static UsbHs &instance();

    // HSE と USBHS PHY の PLL を起動し、USBHS コントローラを初期化して割り込みを許可する。
    // D+ プルアップはまだ有効にしない (connect() で行う)。EP0 は有効になる。
    // 引数: listener = 通知の送り先 (割り込みコンテキストから呼ばれる。NULL の場合は通知しない)
    // 戻り値: true = 成功、false = HSE が起動しなかった (タイムアウト)
    bool init(usb::UsbPortListener *listener) override;

    // D+ プルアップを有効にしてホストに接続を見せる。
    // 引数: なし
    // 戻り値: なし
    void connect() override;

    // D+ プルアップを無効にして切り離す。
    // 引数: なし
    // 戻り値: なし
    void disconnect() override;

    // デバイスアドレスを設定する。
    // 引数: address = USB デバイスアドレス (0〜127)
    // 戻り値: なし
    void set_address(std::uint8_t address) override;

    // エンドポイントを開く。IN は送信バッファを (NAK 状態で)、OUT は受信を (ACK 状態で) 準備する。
    // 引数: ep = エンドポイントアドレス (bit7 = IN、下位 4bit = 番号 1〜kMaxEndpoint)、
    //       type = 転送タイプ (等時のときはデータトグルを使わない)、
    //       mps = 最大パケットサイズ (バイト、kEpBufSize 以下。レジスタへ設定するのは OUT のみ)
    // 戻り値: true = 開いた、false = 番号が範囲外 (EP0 を含む) または mps が kEpBufSize を超える
    bool open_endpoint(std::uint8_t ep, usb::EpType type, std::uint16_t mps) override;

    // エンドポイントを無効にして NAK 状態にする。
    // 引数: ep = エンドポイントアドレス (bit7 = IN、下位 4bit = 番号 1〜kMaxEndpoint。範囲外は何もしない)
    // 戻り値: なし
    void close_endpoint(std::uint8_t ep) override;

    // IN エンドポイントへ 1 パケット送信を予約する (data は内部バッファへコピーされる)。
    // 送信中でももう 1 パケットだけ予約できる (EP0 は予約できず、送信中は false)。
    // 引数: ep = IN エンドポイントアドレス (bit7 = 1、番号 0〜kMaxEndpoint)、data = 送信データ、
    //       len = バイト数 (EP0 は kEp0Size 以下、他は kEpBufSize 以下。0 でゼロ長パケット)
    // 戻り値: true = 送信を開始または予約した、
    //         false = OUT 指定・番号や長さが範囲外・エンドポイント未オープン・予約済みで空きなし
    bool write(std::uint8_t ep, const std::uint8_t *data, std::uint16_t len) override;

    // エンドポイントを STALL 状態にする (ホストへ STALL を返す)。
    // 引数: ep = エンドポイントアドレス (bit7 = IN、番号 0〜kMaxEndpoint。範囲外は何もしない)
    // 戻り値: なし
    void stall(std::uint8_t ep) override;

    // USBHS 割り込みハンドラから呼ぶ。割り込みコンテキストで、転送完了・SETUP・バスリセットを処理してリスナーへ通知する
    // (サスペンドは割り込みフラグを消すだけで、リスナーへは通知しない)。
    // 引数: なし
    // 戻り値: なし
    void handle_irq();

private:
    // コンストラクタ。instance() 経由でのみ生成する。
    // 引数: なし
    UsbHs() = default;

    // エンドポイント関連のレジスタと内部状態を初期化し、EP0 だけを有効にする (init() とバスリセットで呼ぶ)。
    // 引数: なし
    // 戻り値: なし
    void reset_endpoints();

    // SETUP 受信を処理してリスナーへ渡す (割り込みコンテキスト)。
    // 引数: なし
    // 戻り値: なし
    void on_setup();

    // IN トークン完了 (ホストが IN パケットを受け取った) を処理する (割り込みコンテキスト)。
    // 引数: ep = エンドポイント番号 (0〜kMaxEndpoint。範囲外は何もしない)
    // 戻り値: なし
    void on_token_in(unsigned ep);

    // OUT パケットの受信完了を処理する (割り込みコンテキスト)。
    // 引数: ep = エンドポイント番号 (0〜kMaxEndpoint。範囲外は何もしない)、
    //       status = INT_ST レジスタの値 (データトグルの判定に使う)
    // 戻り値: なし
    void on_token_out(unsigned ep, std::uint8_t status);

    usb::UsbPortListener *listener_ = nullptr;  // 通知の送り先 (init() で設定)

    // tx_cur_ の面 (EP0 は ep0_buf_) を len バイトで送信開始する。
    // 引数: ep = エンドポイント番号 (0〜kMaxEndpoint)、len = 送信バイト数
    // 戻り値: なし
    void start_tx(unsigned ep, std::uint16_t len);

    bool tx_busy_[kMaxEndpoint + 1] = {};  // IN 送信中 (ホストが受け取るまで true)。添字はエンドポイント番号
    bool tx_iso_[kMaxEndpoint + 1] = {};   // IN が等時転送
    bool rx_iso_[kMaxEndpoint + 1] = {};   // OUT が等時転送
    // ダブルバッファ: tx_cur_ / rx_cur_ が現在ハードが使っている面
    std::uint8_t tx_cur_[kMaxEndpoint + 1] = {};
    std::uint8_t rx_cur_[kMaxEndpoint + 1] = {};
    bool tx_pending_[kMaxEndpoint + 1] = {};  // 反対面に次の送信データが待機中
    std::uint16_t tx_pending_len_[kMaxEndpoint + 1] = {};  // 待機中の送信データのバイト数

    alignas(4) std::uint8_t ep0_buf_[usb::kEp0Size];  // EP0 の DMA バッファ (SETUP / データ / ステータスで共用)
    alignas(4) std::uint8_t tx_buf_[kMaxEndpoint + 1][2][kEpBufSize];  // IN バッファ [EP 番号][面]
    alignas(4) std::uint8_t rx_buf_[kMaxEndpoint + 1][2][kEpBufSize];  // OUT バッファ [EP 番号][面]
};

}  // namespace io

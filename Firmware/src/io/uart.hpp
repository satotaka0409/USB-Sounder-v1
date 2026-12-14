#pragma once

#include <cstddef>
#include <cstdint>

// USART1 (PA9=TX / PA10=RX)。送受信はポーリング。受信は enable_rx_interrupt() で割り込み方式にもできる。
namespace io {

class Uart {
public:
    // USART1 を 8N1 で初期化する。baud は bps
    void init(std::uint32_t baud);

    // --- 送信 ---

    // 1 バイト送信 (送信レジスタが空くまで待つ)
    void write_byte(std::uint8_t byte);

    // len バイト送信し、最後のバイトのシフトが完了するまで待つ
    void write(const std::uint8_t *data, std::size_t len);

    // NUL 終端の文字列を送信する (終端は送らない)
    void write_string(const char *str);

    // --- 受信 ---

    // 受信済みのデータがあるか
    bool available() const;

    // 受信済みなら 1 バイトを byte に入れて true。無ければ待たずに false
    bool try_read(std::uint8_t &byte);

    // 1 バイト受信する。timeout_ms が 0 なら無期限に待つ。タイムアウト時は false
    bool read_byte(std::uint8_t &byte, std::uint32_t timeout_ms = 0);

    // 最大 len バイトを受信して、受信できたバイト数を返す。
    // バイト間の待ち時間が timeout_ms を超えた時点で打ち切る。
    std::size_t read(std::uint8_t *data, std::size_t len, std::uint32_t timeout_ms);

    // 受信エラー (オーバーラン・フレーミング・ノイズ・パリティ) が発生していたら true。
    // 呼ぶとエラー状態をクリアする。
    bool take_error();

    // --- 受信割り込み (未使用。呼ばなければ従来どおりポーリング) ---

    // 受信割り込み (USART1 RXNE) を許可/禁止する。許可すると、ハンドラが受信バイトを内部のリングバッファ
    // (kRxBufferSize バイト) へ積み、available / try_read / read_byte / read はそこから取り出す。
    // バッファが満杯のときは新しいバイトを捨てて take_error() で true を返す。
    void enable_rx_interrupt(bool enable);

    static constexpr std::size_t kRxBufferSize = 64;
};

}  // namespace io

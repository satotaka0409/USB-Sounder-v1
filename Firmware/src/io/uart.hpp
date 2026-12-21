#pragma once

#include <cstddef>
#include <cstdint>

// USART1 (PA9=TX / PA10=RX)。送受信はポーリング。受信は enable_rx_interrupt() で割り込み方式にもできる。
namespace io {

// USART1 のドライバ。レジスタ・受信リングバッファの状態は全インスタンスで共有される (実体は 1 つだけ使うこと)。
class Uart {
public:
    // USART1 を 8N1 で初期化する。baud は bps
    // 引数: baud = ボーレート (bps、0 は不可)
    // 戻り値: なし
    void init(std::uint32_t baud);

    // --- 送信 ---

    // 1 バイト送信 (送信レジスタが空くまで待つ)
    // 引数: byte = 送信する 1 バイト
    // 戻り値: なし
    void write_byte(std::uint8_t byte);

    // len バイト送信し、最後のバイトのシフトが完了するまで待つ
    // 引数: data = 送信データ、len = 送信バイト数
    // 戻り値: なし
    void write(const std::uint8_t *data, std::size_t len);

    // NUL 終端の文字列を送信する (終端は送らない)。送信完了まで待つ。
    // 引数: str = NUL 終端の文字列 (nullptr なら何もしない)
    // 戻り値: なし
    void write_string(const char *str);

    // --- 受信 ---

    // 受信済みのデータがあるか
    // 引数: なし
    // 戻り値: true = 1 バイト以上受信済み (割り込み方式ではリングバッファに有り)、false = なし
    bool available() const;

    // 受信済みなら 1 バイトを byte に入れて true。無ければ待たずに false
    // 引数: byte = 受信した 1 バイトの格納先 (出力。false のときは更新されない)
    // 戻り値: true = 1 バイト受信した、false = 受信済みのデータなし
    bool try_read(std::uint8_t &byte);

    // 1 バイト受信する。timeout_ms が 0 なら無期限に待つ。タイムアウト時は false
    // 引数: byte = 受信した 1 バイトの格納先 (出力)、timeout_ms = 待ち時間 (ms、0 で無期限。省略時は 0)
    // 戻り値: true = 1 バイト受信した、false = タイムアウト
    bool read_byte(std::uint8_t &byte, std::uint32_t timeout_ms = 0);

    // 最大 len バイトを受信して、受信できたバイト数を返す。
    // バイト間の待ち時間が timeout_ms を超えた時点で打ち切る。
    // 引数: data = 受信データの格納先 (出力、len バイト以上)、len = 最大受信バイト数、
    //       timeout_ms = 1 バイトごとの待ち時間 (ms、0 で無期限)
    // 戻り値: 受信できたバイト数 (0〜len)
    std::size_t read(std::uint8_t *data, std::size_t len, std::uint32_t timeout_ms);

    // 受信エラー (オーバーラン・フレーミング・ノイズ・パリティ) が発生していたら true。
    // 呼ぶとエラー状態をクリアする。割り込み方式ではリングバッファ溢れまたは受信エラーのフラグを返してクリアする。
    // 引数: なし
    // 戻り値: true = エラーがあった、false = なかった
    bool take_error();

    // --- 受信割り込み (未使用。呼ばなければ従来どおりポーリング) ---

    // 受信割り込み (USART1 RXNE) を許可/禁止する。許可すると、ハンドラが受信バイトを内部のリングバッファ
    // (kRxBufferSize バイト) へ積み、available / try_read / read_byte / read はそこから取り出す。
    // バッファが満杯のとき、または受信エラーのときは新しいバイトを捨てて take_error() で true を返す。
    // 許可するとバッファを空にする。禁止してもバッファの内容は読み出せない (ポーリング方式に戻る)。
    // 引数: enable = true で割り込み方式にする、false でポーリング方式に戻す
    // 戻り値: なし
    void enable_rx_interrupt(bool enable);

    // 受信リングバッファの大きさ (バイト。満杯判定のために実際に溜められるのは kRxBufferSize - 1 バイト)
    static constexpr std::size_t kRxBufferSize = 64;
};

}  // namespace io

// io::Uart の実装 (USART1。送受信はポーリング、受信のみ割り込み + リングバッファも選べる)。
#include "uart.hpp"

#include "../board.hpp"
#include "mmio.hpp"

namespace io {
namespace {

using namespace hw;

constexpr std::uintptr_t kUsart1 = 0x40013800;
constexpr std::uintptr_t kStatr = kUsart1 + 0x00;
constexpr std::uintptr_t kDatar = kUsart1 + 0x04;
constexpr std::uintptr_t kBrr = kUsart1 + 0x08;   // ボーレートレジスタ
constexpr std::uintptr_t kCtlr1 = kUsart1 + 0x0C;

// STATR
constexpr std::uint32_t kStatrPe = 1u << 0;    // パリティエラー
constexpr std::uint32_t kStatrFe = 1u << 1;    // フレーミングエラー
constexpr std::uint32_t kStatrNe = 1u << 2;    // ノイズエラー
constexpr std::uint32_t kStatrOre = 1u << 3;   // オーバーランエラー
constexpr std::uint32_t kStatrRxne = 1u << 5;  // 受信データあり
constexpr std::uint32_t kStatrTc = 1u << 6;    // 送信完了
constexpr std::uint32_t kStatrTxe = 1u << 7;   // 送信データレジスタ空
constexpr std::uint32_t kStatrErrors = kStatrPe | kStatrFe | kStatrNe | kStatrOre;

// CTLR1
constexpr std::uint32_t kCtlr1Re = 1u << 2;    // 受信有効
constexpr std::uint32_t kCtlr1Te = 1u << 3;    // 送信有効
constexpr std::uint32_t kCtlr1Ue = 1u << 13;   // USART 有効

constexpr unsigned kTxPin = 9;   // PA9
constexpr unsigned kRxPin = 10;  // PA10

constexpr std::uint32_t kCtlr1Rxneie = 1u << 5;  // CTLR1: 受信割り込み許可 (RXNE / ORE)

// PFIC: IENR2 は IRQ 32〜63、IRER2 は禁止用。USART1 = 53
constexpr std::uintptr_t kPficIenr2 = 0xE000E104;
constexpr std::uintptr_t kPficIrer2 = 0xE000E184;
constexpr unsigned kIrqUsart1 = 53;

// 受信リングバッファ。ハンドラが head を、メインが tail を進める (1 生産者・1 消費者)
std::uint8_t g_rx[Uart::kRxBufferSize];
volatile std::size_t g_head = 0;
volatile std::size_t g_tail = 0;
volatile bool g_rx_irq = false;       // true = 受信割り込み方式 (リングバッファ経由で読む)
volatile bool g_rx_overflow = false;  // 割り込み方式で、バッファ溢れまたは受信エラーがあった

// USART1 の受信割り込みの処理。割り込みコンテキストで呼ばれ、受信バイトをリングバッファへ積む。
// 受信エラーまたはバッファ満杯のときは、そのバイトを捨てて g_rx_overflow を立てる。
// 引数: なし
// 戻り値: なし
void on_rx_irq() {
    const std::uint32_t sts = reg(kStatr);
    if (!(sts & (kStatrRxne | kStatrOre))) return;
    const std::uint8_t byte = static_cast<std::uint8_t>(reg(kDatar));  // 読み出しでフラグがクリアされる
    if (sts & kStatrErrors) {
        g_rx_overflow = true;
        return;
    }
    const std::size_t next = (g_head + 1) % Uart::kRxBufferSize;
    if (next == g_tail) {
        g_rx_overflow = true;
        return;
    }
    g_rx[g_head] = byte;
    g_head = next;
}

}  // namespace

void Uart::init(std::uint32_t baud) {
    reg(kRccApb2Enr) |= kApb2Afio | kApb2IopA | kApb2Usart1;
    gpio_config(kPortA, kTxPin, kGpioAfPp);
    gpio_config(kPortA, kRxPin, kGpioInFloat);

    reg(kBrr) = (board::kPclk2Hz + baud / 2) / baud;  // USART1 は APB2 (115200 で BRR = 625)
    reg(kCtlr1) = kCtlr1Ue | kCtlr1Te | kCtlr1Re;
}

void Uart::write_byte(std::uint8_t byte) {
    while (!(reg(kStatr) & kStatrTxe)) {
    }
    reg(kDatar) = byte;
}

void Uart::write(const std::uint8_t *data, std::size_t len) {
    for (std::size_t i = 0; i < len; ++i) write_byte(data[i]);
    while (!(reg(kStatr) & kStatrTc)) {
    }
}

void Uart::write_string(const char *str) {
    if (!str) return;
    while (*str) write_byte(static_cast<std::uint8_t>(*str++));
    while (!(reg(kStatr) & kStatrTc)) {
    }
}

bool Uart::available() const {
    if (g_rx_irq) return g_head != g_tail;
    return reg(kStatr) & kStatrRxne;
}

bool Uart::try_read(std::uint8_t &byte) {
    if (g_rx_irq) {
        if (g_head == g_tail) return false;
        byte = g_rx[g_tail];
        g_tail = (g_tail + 1) % kRxBufferSize;
        return true;
    }
    if (!available()) return false;
    byte = static_cast<std::uint8_t>(reg(kDatar));
    return true;
}

bool Uart::read_byte(std::uint8_t &byte, std::uint32_t timeout_ms) {
    if (try_read(byte)) return true;
    // 1ms 単位で待つ。timeout_ms=0 は無期限
    for (std::uint32_t t = 0; timeout_ms == 0 || t < timeout_ms; ++t) {
        board::delay_ms(1);
        if (try_read(byte)) return true;
    }
    return false;
}

std::size_t Uart::read(std::uint8_t *data, std::size_t len, std::uint32_t timeout_ms) {
    std::size_t n = 0;
    while (n < len && read_byte(data[n], timeout_ms)) ++n;
    return n;
}

bool Uart::take_error() {
    if (g_rx_irq) {
        const bool e = g_rx_overflow;
        g_rx_overflow = false;
        return e;
    }
    const std::uint32_t sts = reg(kStatr);
    if (!(sts & kStatrErrors)) return false;
    // STATR の読み出し後に DATAR を読むとエラーフラグがクリアされる。
    // 受信待ちのデータは失われる。
    const std::uint32_t discard = reg(kDatar);
    static_cast<void>(discard);
    return true;
}

void Uart::enable_rx_interrupt(bool enable) {
    if (enable) {
        g_head = 0;
        g_tail = 0;
        g_rx_overflow = false;
        g_rx_irq = true;
        reg(kCtlr1) |= kCtlr1Rxneie;
        reg(kPficIenr2) = 1u << (kIrqUsart1 - 32);
    } else {
        reg(kPficIrer2) = 1u << (kIrqUsart1 - 32);
        reg(kCtlr1) &= ~kCtlr1Rxneie;
        g_rx_irq = false;
    }
}

}  // namespace io

// startup.S の入口 (HPE + mret) から呼ばれる割り込みハンドラ (割り込みコンテキスト)。interrupt 属性は付けない。
// 受信処理は on_rx_irq() に任せる。
// 引数: なし
// 戻り値: なし
extern "C" void USART1_IRQHandler() { io::on_rx_irq(); }

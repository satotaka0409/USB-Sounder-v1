// io::sd_detect の実装 (EXTI3 で挿抜を検出し、TIM2 のワンショットで LED を消灯する)。
#include "sd_detect.hpp"

#include "../board.hpp"
#include "mmio.hpp"
#include "pins.hpp"

namespace io::sd_detect {
namespace {

using namespace hw;

constexpr std::uintptr_t kGpioIndr = 0x08;  // GPIO 入力データレジスタ (INDR) のオフセット

// AFIO_EXTICR1: PC3 を EXTI3 に割り当てる (EXTICR1 の bit15:12 が EXTI3、ポート C = 2)
constexpr std::uintptr_t kAfioExticr1 = 0x40010000 + 0x08;
constexpr unsigned kExticrShift = (pins::kSdDetPin % 4) * 4;

// EXTI のレジスタ。kExtiLine は PC3 のライン (bit3)
constexpr std::uintptr_t kExti = 0x40010400;
constexpr std::uintptr_t kExtiIntenr = kExti + 0x00;  // 割り込み許可
constexpr std::uintptr_t kExtiRtenr = kExti + 0x08;   // 立ち上がりエッジ許可
constexpr std::uintptr_t kExtiFtenr = kExti + 0x0C;   // 立ち下がりエッジ許可
constexpr std::uintptr_t kExtiIntfr = kExti + 0x14;   // 割り込みフラグ (1 を書いてクリア)
constexpr std::uint32_t kExtiLine = 1u << pins::kSdDetPin;

// TIM2 (APB1)。LED 点灯の長さを測るワンショットに使う。PSC は 16bit なので 10kHz (0.1ms/カウント) にする
constexpr std::uint32_t kTimTickHz = 10000;
constexpr std::uint32_t kTicksPerMs = kTimTickHz / 1000;
constexpr std::uintptr_t kTim2 = 0x40000000;
constexpr std::uintptr_t kTimCtlr1 = kTim2 + 0x00;
constexpr std::uintptr_t kTimDmaIntenr = kTim2 + 0x0C;  // DMA / 割り込み許可 (bit0 = 更新割り込み)
constexpr std::uintptr_t kTimIntfr = kTim2 + 0x10;      // 割り込みフラグ
constexpr std::uintptr_t kTimSwevgr = kTim2 + 0x14;     // ソフトウェアイベント生成
constexpr std::uintptr_t kTimCnt = kTim2 + 0x24;        // カウンタ
constexpr std::uintptr_t kTimPsc = kTim2 + 0x28;        // プリスケーラ
constexpr std::uintptr_t kTimAtrlr = kTim2 + 0x2C;      // 自動リロード値 (カウント上限)
constexpr std::uint32_t kApb1Tim2 = 1u << 0;            // kRccApb1Enr の TIM2 クロック許可
constexpr std::uint32_t kCtlrCen = 1u << 0;  // TIM2_CTLR1: カウンタ有効
constexpr std::uint32_t kCtlrOpm = 1u << 3;  // TIM2_CTLR1: ワンパルスモード (更新イベントで停止)
constexpr std::uint32_t kCtlrUrs = 1u << 2;  // 更新イベントはオーバーフローだけを割り込みにする

// PFIC: IENR1 は IRQ 0〜31、IENR2 は IRQ 32〜63。EXTI3 = 25、TIM2 = 44
constexpr std::uintptr_t kPficIenr1 = 0xE000E100;
constexpr std::uintptr_t kPficIenr2 = 0xE000E104;
constexpr unsigned kIrqExti3 = 25;
constexpr unsigned kIrqTim2 = 44;

volatile bool g_removed = false;  // 取り外しを検出した (EXTI3 ハンドラが立て、take_removed() が下ろす)

// SD アクセス LED を点灯 / 消灯する。
// 引数: on = true で点灯 (High)、false で消灯
// 戻り値: なし
void led(bool on) { gpio_write(pins::kSdLedPort, pins::kSdLedPin, on); }

}  // namespace

bool present() {
    const bool high = reg(gpio_base(pins::kSdDetPort) + kGpioIndr) & (1u << pins::kSdDetPin);
    return high != pins::kSdDetActiveLow;
}

bool take_removed() {
    // g_removed の読み出しとクリアの間に割り込みが入らないよう、割り込みを止める
    std::uint32_t prev;
    asm volatile("csrrci %0, mstatus, 8" : "=r"(prev)::"memory");
    const bool removed = g_removed;
    g_removed = false;
    if (prev & 8) asm volatile("csrsi mstatus, 8" ::: "memory");
    return removed;
}

void pulse_led(unsigned ms) {
    reg(kTimCtlr1) &= ~kCtlrCen;
    reg(kTimCnt) = 0;
    reg(kTimAtrlr) = ms * kTicksPerMs;
    led(true);
    reg(kTimCtlr1) |= kCtlrCen;
}

void init() {
    reg(kRccApb1Enr) |= kApb1Tim2;
    reg(kTimCtlr1) = kCtlrOpm | kCtlrUrs;
    reg(kTimPsc) = board::kTim2ClockHz / kTimTickHz - 1;  // 10kHz
    reg(kTimAtrlr) = kInsertLedMs * kTicksPerMs;
    reg(kTimSwevgr) = 1;  // PSC を反映する (URS により割り込みフラグは立たない)
    reg(kTimIntfr) = 0;
    reg(kTimDmaIntenr) = 1;

    reg(kAfioExticr1) = (reg(kAfioExticr1) & ~(0xFu << kExticrShift)) | (0x2u << kExticrShift);
    reg(kExtiRtenr) |= kExtiLine;
    reg(kExtiFtenr) |= kExtiLine;
    reg(kExtiIntfr) = kExtiLine;
    reg(kExtiIntenr) |= kExtiLine;

    reg(kPficIenr1) = 1u << kIrqExti3;
    reg(kPficIenr2) = 1u << (kIrqTim2 - 32);
}

namespace {

// EXTI3 (PC3 の両エッジ) の処理。割り込みコンテキストで呼ばれる。
// 挿入なら LED を kInsertLedMs 点灯し、取り外しなら LED を消してフラグを立てる。
// 引数: なし
// 戻り値: なし
void on_edge() {
    reg(kExtiIntfr) = kExtiLine;
    if (present()) {
        pulse_led(kInsertLedMs);  // 再挿入やチャタリングでは 200ms を数え直す
    } else {
        led(false);
        reg(kTimCtlr1) &= ~kCtlrCen;
        g_removed = true;
    }
}

// TIM2 のタイムアウト (LED 点灯時間の経過) の処理。割り込みコンテキストで呼ばれ、LED を消灯する。
// 引数: なし
// 戻り値: なし
void on_led_timeout() {
    reg(kTimIntfr) = 0;
    led(false);
}

}  // namespace

}  // namespace io::sd_detect

// startup.S の入口 (HPE + mret) から呼ばれる割り込みハンドラ (割り込みコンテキスト)。interrupt 属性は付けない。
// EXTI3 は on_edge()、TIM2 は on_led_timeout() に処理を渡す。
// 引数: なし
// 戻り値: なし
extern "C" void EXTI3_IRQHandler() { io::sd_detect::on_edge(); }
extern "C" void TIM2_IRQHandler() { io::sd_detect::on_led_timeout(); }

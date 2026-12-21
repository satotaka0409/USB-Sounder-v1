#include "sd_detect.hpp"

#include "../board.hpp"
#include "mmio.hpp"
#include "pins.hpp"

namespace io::sd_detect {
namespace {

using namespace hw;

constexpr std::uintptr_t kGpioIndr = 0x08;

// AFIO_EXTICR2: PC4 を EXTI4 に割り当てる (EXTICR2 の bit3:0 が EXTI4、ポート C = 2)
constexpr std::uintptr_t kAfioExticr2 = 0x40010000 + 0x0C;

constexpr std::uintptr_t kExti = 0x40010400;
constexpr std::uintptr_t kExtiIntenr = kExti + 0x00;
constexpr std::uintptr_t kExtiRtenr = kExti + 0x08;
constexpr std::uintptr_t kExtiFtenr = kExti + 0x0C;
constexpr std::uintptr_t kExtiIntfr = kExti + 0x14;
constexpr std::uint32_t kExtiLine = 1u << pins::kSdDetPin;

// TIM2 (APB1)。LED 点灯の長さを測るワンショットに使う。PSC は 16bit なので 10kHz (0.1ms/カウント) にする
constexpr std::uint32_t kTimTickHz = 10000;
constexpr std::uint32_t kTicksPerMs = kTimTickHz / 1000;
constexpr std::uintptr_t kTim2 = 0x40000000;
constexpr std::uintptr_t kTimCtlr1 = kTim2 + 0x00;
constexpr std::uintptr_t kTimDmaIntenr = kTim2 + 0x0C;
constexpr std::uintptr_t kTimIntfr = kTim2 + 0x10;
constexpr std::uintptr_t kTimSwevgr = kTim2 + 0x14;
constexpr std::uintptr_t kTimCnt = kTim2 + 0x24;
constexpr std::uintptr_t kTimPsc = kTim2 + 0x28;
constexpr std::uintptr_t kTimAtrlr = kTim2 + 0x2C;
constexpr std::uint32_t kApb1Tim2 = 1u << 0;
constexpr std::uint32_t kCtlrCen = 1u << 0;
constexpr std::uint32_t kCtlrOpm = 1u << 3;
constexpr std::uint32_t kCtlrUrs = 1u << 2;  // 更新イベントはオーバーフローだけを割り込みにする

// PFIC: IENR1 は IRQ 0〜31、IENR2 は IRQ 32〜63。EXTI4 = 26、TIM2 = 44
constexpr std::uintptr_t kPficIenr1 = 0xE000E100;
constexpr std::uintptr_t kPficIenr2 = 0xE000E104;
constexpr unsigned kIrqExti4 = 26;
constexpr unsigned kIrqTim2 = 44;

volatile bool g_removed = false;

void led(bool on) { gpio_write(pins::kSdLedPort, pins::kSdLedPin, on); }

}  // namespace

bool present() {
    const bool high = reg(gpio_base(pins::kSdDetPort) + kGpioIndr) & (1u << pins::kSdDetPin);
    return high != pins::kSdDetActiveLow;
}

bool take_removed() {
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

    reg(kAfioExticr2) = (reg(kAfioExticr2) & ~0xFu) | 0x2u;
    reg(kExtiRtenr) |= kExtiLine;
    reg(kExtiFtenr) |= kExtiLine;
    reg(kExtiIntfr) = kExtiLine;
    reg(kExtiIntenr) |= kExtiLine;

    reg(kPficIenr1) = 1u << kIrqExti4;
    reg(kPficIenr2) = 1u << (kIrqTim2 - 32);
}

namespace {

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

void on_led_timeout() {
    reg(kTimIntfr) = 0;
    led(false);
}

}  // namespace

}  // namespace io::sd_detect

// startup.S の入口 (HPE + mret) から呼ばれる。interrupt 属性は付けない
extern "C" void EXTI4_IRQHandler() { io::sd_detect::on_edge(); }
extern "C" void TIM2_IRQHandler() { io::sd_detect::on_led_timeout(); }

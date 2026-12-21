// 基板の基本機能 (クロック設定・UART・LED・ミリ秒カウンタ・newlib のシスコール) の実装。
#include "board.hpp"

#include <cerrno>
#include <cstddef>
#include <sys/types.h>

#include "io/mmio.hpp"

namespace {

using namespace io::hw;

io::Uart g_uart;  // stdio (_write / _read) と Board::uart() で共有する

constexpr std::uintptr_t kGpioOutDr = 0x0C;  // GPIO の出力データレジスタ (OUTDR) のオフセット
constexpr Port kLedPortId = static_cast<Port>(board::kLedPort);

// SysTick (QingKe V4): CNTL を HCLK で自走カウントさせて時間計測に使う
constexpr std::uintptr_t kSysTick = 0xE000F000;
constexpr std::uintptr_t kStkCtlr = kSysTick + 0x00;
constexpr std::uintptr_t kStkCntl = kSysTick + 0x08;
constexpr std::uint32_t kStkEnableHclk = (1u << 0) | (1u << 2);

std::uint32_t g_millis_last = 0;  // SysTick の前回値
std::uint32_t g_millis_rem = 0;   // 1ms 未満の端数 (ティック)
std::uint32_t g_millis = 0;       // 積算したミリ秒 (millis() の戻り値)

// RCC。HSE 8MHz → PLL ×18 = 144MHz。分周は board.hpp の kPclk1Hz / kPclk2Hz / kAdcClockHz と合わせる
constexpr std::uintptr_t kRccCtlr = kRcc + 0x00;
constexpr std::uintptr_t kRccCfgr0 = kRcc + 0x04;
constexpr std::uint32_t kCtlrHseOn = 1u << 16;
constexpr std::uint32_t kCtlrHseRdy = 1u << 17;
constexpr std::uint32_t kCtlrPllOn = 1u << 24;
constexpr std::uint32_t kCtlrPllRdy = 1u << 25;
constexpr std::uint32_t kCfgrSwMask = 0x3;
constexpr std::uint32_t kCfgrSwPll = 0x2;
constexpr std::uint32_t kCfgrSwsMask = 0xC;
constexpr std::uint32_t kCfgrSwsPll = 0x8;
// HPRE[7:4] / PPRE1[10:8] / PPRE2[13:11] / ADCPRE[15:14] / PLLSRC[16] / PLLXTPRE[17] / PLLMUL[21:18]
constexpr std::uint32_t kCfgrBusMask = (0xFu << 4) | (0x7u << 8) | (0x7u << 11) | (0x3u << 14);
constexpr std::uint32_t kCfgrPllMask = (1u << 16) | (1u << 17) | (0xFu << 18);
constexpr std::uint32_t kCfgrPpre1Div4 = 0x5u << 8;   // PCLK1 = HCLK / 4
constexpr std::uint32_t kCfgrPpre2Div2 = 0x4u << 11;  // PCLK2 = HCLK / 2
constexpr std::uint32_t kCfgrAdcPreDiv6 = 0x2u << 14; // ADC = PCLK2 / 6
constexpr std::uint32_t kCfgrPllSrcHse = 1u << 16;    // PLLXTPRE = 0 (HSE を分周しない)、PLLMUL = 0000 (CH32V305 は ×18)

// HSE を起動し、PLL (×18) 経由で SYSCLK = 144MHz に切り替える。各待ちは kSpinLimit 回までで、
// HSE 起動待ちの上限は HSI 8MHz で数十 ms。どこかで時間切れになったらそこで中断する (途中まで設定済みのことがある)。
// 引数: なし
// 戻り値: true = 144MHz に切り替わった、false = HSE / PLL / クロック切り替えのいずれかが時間切れ
bool set_system_clock() {
    reg(kRccCtlr) |= kCtlrHseOn;
    std::uint32_t spin = kSpinLimit;
    while (!(reg(kRccCtlr) & kCtlrHseRdy)) {
        if (--spin == 0) return false;
    }

    // 分周を先に決める (まだ HSI で動いているので速度は上がらない)。PLL の設定は PLL 停止中に行う
    std::uint32_t cfgr = reg(kRccCfgr0);
    cfgr &= ~(kCfgrBusMask | kCfgrPllMask);
    cfgr |= kCfgrPpre1Div4 | kCfgrPpre2Div2 | kCfgrAdcPreDiv6 | kCfgrPllSrcHse;
    reg(kRccCfgr0) = cfgr;

    reg(kRccCtlr) |= kCtlrPllOn;
    spin = kSpinLimit;
    while (!(reg(kRccCtlr) & kCtlrPllRdy)) {
        if (--spin == 0) return false;
    }

    reg(kRccCfgr0) = (reg(kRccCfgr0) & ~kCfgrSwMask) | kCfgrSwPll;
    spin = kSpinLimit;
    while ((reg(kRccCfgr0) & kCfgrSwsMask) != kCfgrSwsPll) {
        if (--spin == 0) return false;
    }
    return true;
}

// クロックを設定できなかったときの合図。HSI 8MHz のまま、LED をゆっくり点滅して止まる。
// 引数: なし
// 戻り値: 戻らない
[[noreturn]] void clock_fault() {
    reg(kRccApb2Enr) |= kApb2IopC;
    gpio_config(kLedPortId, board::kLedPin, kGpioOutPp);
    for (bool on = true;; on = !on) {
        gpio_write(kLedPortId, board::kLedPin, on);
        for (volatile std::uint32_t i = 0; i < 400000; ++i) {
        }
    }
}

}  // namespace

extern "C" {

// リンカスクリプトが定義する、静的データの終端 (ヒープの開始) とスタックの下端
extern char _end;
extern char _stack_bottom;

// newlib の stdio (printf など) の出力先。UART へ送る。
// 引数: 第 1 引数 = ファイル記述子 (無視する)、buf = 送信するバイト列、len = バイト数
// 戻り値: len (常に全バイトを送ったとして返す)
int _write(int, const char *buf, size_t len) {
    g_uart.write(reinterpret_cast<const std::uint8_t *>(buf), len);
    return static_cast<int>(len);
}

// newlib の stdio の入力元。UART から 1 バイト受信するまで待ち (無期限)、その 1 バイトを返す。
// 引数: 第 1 引数 = ファイル記述子 (無視する)、buf = 出力。受信した 1 バイトを buf[0] に書き込む、len = 読みたいバイト数
// 戻り値: 0 = len が 0 以下で何も読まなかった、1 = 1 バイト読んだ (len が 2 以上でも 1)
int _read(int, char *buf, int len) {
    if (len <= 0) return 0;
    std::uint8_t byte = 0;
    g_uart.read_byte(byte);
    buf[0] = static_cast<char>(byte);
    return 1;
}

// newlib の malloc / new が使うヒープの拡張。_end からスタック下端 (_stack_bottom) までを順に切り出す。
// 引数: incr = ヒープを増やすバイト数
// 戻り値: 拡張前のヒープ末尾へのポインタ。_stack_bottom を超えるときは errno = ENOMEM にして (void *)-1
void *_sbrk(ptrdiff_t incr) {
    static char *brk = &_end;
    if (brk + incr > &_stack_bottom) {
        errno = ENOMEM;
        return reinterpret_cast<void *>(-1);
    }
    char *prev = brk;
    brk += incr;
    return prev;
}

// 以下は newlib が要求する未使用シスコールのスタブ。引数は使わない。
// 引数: 無視する (_close / _isatty は fd、_fstat は fd と stat 構造体のポインタ、_lseek は fd・offset・whence)
// 戻り値: _close / _fstat は -1 (失敗)、_isatty は 1 (常に端末とみなす)、_lseek は 0
int _close(int) { return -1; }
int _fstat(int, void *) { return -1; }
int _isatty(int) { return 1; }
int _lseek(int, int, int) { return 0; }

}  // extern "C"

namespace board {

void Board::init() {
    if (!set_system_clock()) clock_fault();

    reg(kRccApb2Enr) |= kApb2Afio | kApb2IopC;

    g_uart.init(kUartBaud);

    gpio_config(kLedPortId, kLedPin, kGpioOutPp);
    led_set(false);

    reg(kStkCtlr) = kStkEnableHclk;
    g_millis_last = reg(kStkCntl);
}

std::uint32_t millis() {
    constexpr std::uint32_t kTicksPerMs = kSysClockHz / 1000;
    const std::uint32_t now = reg(kStkCntl);
    // 前回との差 (32 ビットの引き算なので折り返しても正しい) を端数に足し、1ms 分ごとに g_millis へ繰り上げる
    g_millis_rem += now - g_millis_last;
    g_millis_last = now;
    g_millis += g_millis_rem / kTicksPerMs;
    g_millis_rem %= kTicksPerMs;
    return g_millis;
}

void Board::led_set(bool on) {
    gpio_write(kLedPortId, kLedPin, on);
}

void Board::led_toggle() {
    reg(gpio_base(kLedPortId) + kGpioOutDr) ^= 1u << kLedPin;
}

io::Uart &Board::uart() {
    return g_uart;
}

void delay_ms(std::uint32_t ms) {
    constexpr std::uint32_t kTicksPerMs = kSysClockHz / 1000;
    for (; ms > 0; --ms) {
        const std::uint32_t start = reg(kStkCntl);
        while (reg(kStkCntl) - start < kTicksPerMs) {
        }
    }
}

}  // namespace board

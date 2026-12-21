#pragma once

#include <cstdint>

#include "io/uart.hpp"

// 基板 (CH32V305CCT6 + 周辺回路) 全体の基本機能。クロック・UART(stdio)・LED・時間待ちをまとめる。
namespace board {

// クロック。HSE 8MHz (Y1) を PLL で ×18 にして SYSCLK = HCLK = 144MHz にする (Board::init() の最初で設定)。
// USB 使用時の CPU クロックは 48 / 96 / 144MHz に限られる (CH32V30x データシートのクロックツリー注記)
constexpr std::uint32_t kSysClockHz = 144'000'000;        // SYSCLK = HCLK。SysTick もこのクロック
constexpr std::uint32_t kPclk1Hz = kSysClockHz / 4;       // 36MHz: I2C (FREQ は 36 以下) / I2S2・I2S3 / TIM2
constexpr std::uint32_t kPclk2Hz = kSysClockHz / 2;       // 72MHz: USART1 / SPI1 / ADC / TIM1
constexpr std::uint32_t kTim1ClockHz = kPclk2Hz * 2;      // APB 分周が 1 でないので、タイマーのクロックは PCLK の 2 倍
constexpr std::uint32_t kTim2ClockHz = kPclk1Hz * 2;      // 同上 (72MHz)
constexpr std::uint32_t kAdcClockHz = kPclk2Hz / 6;       // 12MHz (上限 14MHz。分周は /2 /4 /6 /8 から選ぶ)
static_assert(kAdcClockHz <= 14'000'000, "ADC クロックは 14MHz 以下");

// 仮割り当て（基板確定後に変更する）
constexpr std::uint32_t kUartBaud = 115200;       // USART1: TX=PA9 / RX=PA10
constexpr unsigned kLedPort = 2;                  // 0=A, 1=B, 2=C
constexpr unsigned kLedPin = 1;                   // PC1 (CH32V305CCT6 に PC13 は無い。デバッグ用 LED/テストパッド)

// ミリ秒カウンタ (SysTick を積算する)。Board::init() の後に使い、約 29 秒より短い間隔で呼ぶこと。
// 引数: なし
// 戻り値: Board::init() からの経過時間 (ms)。32 ビットで、約 49.7 日で 0 に戻る
std::uint32_t millis();

// ミリ秒単位の待ち。Board::init() で SysTick を有効にした後に使うこと。待っている間は他の処理が止まる。
// 引数: ms = 待ち時間 (ms)。0 なら何もしない
// 戻り値: なし
void delay_ms(std::uint32_t ms);

// 基板の初期化と、デバッグ用 LED・UART へのアクセスをまとめたクラス。
class Board {
public:
    // クロック・UART(stdio)・LED・SysTick を初期化する。最初に 1 回だけ呼ぶ。
    // 最初に PLL で 144MHz にする。HSE が起動しないときは HSI 8MHz のままになり、LED をゆっくり点滅して止まる。
    // 引数: なし
    // 戻り値: なし (クロックの設定に失敗したときは戻らない)
    void init();

    // デバッグ用 LED (PC1) を点灯 / 消灯する。
    // 引数: on = true で点灯、false で消灯
    // 戻り値: なし
    void led_set(bool on);

    // デバッグ用 LED (PC1) の点灯 / 消灯を反転する。
    // 引数: なし
    // 戻り値: なし
    void led_toggle();

    // stdio (printf など) と共有している UART。直接の送受信にも使える。
    // 引数: なし
    // 戻り値: UART への参照 (Board::init() で初期化済み)
    io::Uart &uart();
};

}  // namespace board

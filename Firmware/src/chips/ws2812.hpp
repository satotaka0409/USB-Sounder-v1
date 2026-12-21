#pragma once

#include <cstdint>

// WS2812B (動作モード表示 LED 1 個)。PA8 = TIM1_CH1 の PWM を DMA1 ch2 (TIM1_CH1 要求) で更新して送信する。
namespace chips::ws2812 {

// ビット時間は 800kHz (1.25µs)。"0" は High 約 0.4µs、"1" は High 約 0.8µs
constexpr std::uint32_t kBitRateHz = 800000;
constexpr std::uint32_t kDuty0Percent = 30;  // "0" ビットの PWM デューティ (%)
constexpr std::uint32_t kDuty1Percent = 60;  // "1" ビットの PWM デューティ (%)

constexpr unsigned kBitsPerLed = 24;     // GRB 各 8bit
constexpr unsigned kResetSlots = 48;     // Low 50µs 以上 (48 x 1.25µs = 60µs)
constexpr unsigned kLedCount = 1;        // 接続している LED 数

// 電源 (抵抗+ツェナー) の電流余裕のため、全色の最大輝度をここで制限する (0〜255)
constexpr std::uint8_t kMaxBrightness = 32;

// タイマ・DMA・ピンを初期化し、全 LED に (0,0,0) を送って消灯する。
// 引数: なし
// 戻り値: なし
void init();

// 色を設定して送信する (各成分は kMaxBrightness に制限される)。DMA 転送の完了後、さらに 1ms 待つため、1ms 以上ブロックする。
// 引数: r = 赤 (0〜255)、g = 緑 (0〜255)、b = 青 (0〜255)
// 戻り値: なし
void set_color(std::uint8_t r, std::uint8_t g, std::uint8_t b);

}  // namespace chips::ws2812

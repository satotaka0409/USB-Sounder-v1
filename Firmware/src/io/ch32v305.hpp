#pragma once

namespace io::ch32v305 {

// MCU 側の共通初期化: GPIO/AFIO クロック有効化と、SPI の CS ピンを非選択 (High) にする。
// ±9V LDO の EN (PB4) は Low のままにする。他のチップ初期化より先に呼ぶこと。
void init();

// LT3045 / LT3094 の EN/UV。TAC5212 と MCP4651 (音量 0) の初期化から 100ms 後に true にする。
void set_pwr_en(bool on);

}  // namespace io::ch32v305

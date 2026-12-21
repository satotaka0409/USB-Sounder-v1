#pragma once

#include "mmio.hpp"

namespace io::pins {

// ±9V LDO の EN (PWR_EN、PB4)。アナログ基板の R1 / R3 (各 4.7kΩ) → LT3094 / LT3045。プルダウンは無い。
constexpr hw::Port kPwrEnPort = hw::kPortB;
constexpr unsigned kPwrEnPin = 4;

// TAC5212 の GPO1 (アナログ基板の R18 22Ω)。外付けプルアップは無いので内蔵プルアップ入力にする。
constexpr hw::Port kCodecGpoPort = hw::kPortB;
constexpr unsigned kCodecGpoPin = 0;

// SPI1 共有バスの CS (10kΩ プルアップ付き。常に片方のみ Low にする)
constexpr hw::Port kSdCsPort = hw::kPortA;
constexpr unsigned kSdCsPin = 4;
constexpr hw::Port kFlashCsPort = hw::kPortB;
constexpr unsigned kFlashCsPin = 2;

// SD カード検出 (SD_DET)。内蔵プルアップ入力。Low アクティブ (挿入で Low、抜くと High)
constexpr hw::Port kSdDetPort = hw::kPortC;
constexpr unsigned kSdDetPin = 4;
constexpr bool kSdDetActiveLow = true;

// SD アクセス LED (オレンジ、High 点灯、PC2)。アクセス時と挿入時の点灯・消灯は io/sd_detect が行う
constexpr hw::Port kSdLedPort = hw::kPortC;
constexpr unsigned kSdLedPin = 2;

// WS2812B データ (TIM1_CH1)
constexpr hw::Port kLedDataPort = hw::kPortA;
constexpr unsigned kLedDataPin = 8;

// タクトスイッチ (GND 接地、内蔵プルアップ)
constexpr hw::Port kSwPort = hw::kPortA;
constexpr unsigned kSwMainPin = 0;
constexpr unsigned kSwUpPin = 1;
constexpr unsigned kSwDownPin = 2;

}  // namespace io::pins

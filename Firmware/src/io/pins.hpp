#pragma once

#include "mmio.hpp"

// 基板の GPIO ピン割り当て (ポート・ピン番号) をまとめた定義。
namespace io::pins {

// ±9V LDO の EN (PWR_EN、PC7)。アナログ基板の R1 / R3 (各 4.7kΩ) → LT3094 / LT3045。プルダウンは無い。
constexpr hw::Port kPwrEnPort = hw::kPortC;
constexpr unsigned kPwrEnPin = 7;

// TAC5212 の GPO1 (PC6、アナログ基板の R18 22Ω)。外付けプルアップは無いので内蔵プルアップ入力にする。
constexpr hw::Port kCodecGpoPort = hw::kPortC;
constexpr unsigned kCodecGpoPin = 6;

// SPI1 共有バスの CS (10kΩ プルアップ付き。常に片方のみ Low にする)。SD = PA4、SPI Flash = PC4
constexpr hw::Port kSdCsPort = hw::kPortA;
constexpr unsigned kSdCsPin = 4;
constexpr hw::Port kFlashCsPort = hw::kPortC;
constexpr unsigned kFlashCsPin = 4;

// SD カード検出 (SD_DET、PC3)。内蔵プルアップ入力。Low アクティブ (挿入で Low、抜くと High)
constexpr hw::Port kSdDetPort = hw::kPortC;
constexpr unsigned kSdDetPin = 3;
constexpr bool kSdDetActiveLow = true;

// USB の VBUS 検出 (VUSB_DET、PC10)。VBUS を 10kΩ + 10kΩ で分圧する (5V → 約 2.5V)。High で PC などが接続されている。
// 入力 High の下限は約 1.9V (VDD=3.3V) なので、VBUS が約 3.8V 以上で High と読める。このピンから基板へは給電しない
constexpr hw::Port kVbusDetPort = hw::kPortC;
constexpr unsigned kVbusDetPin = 10;

// SD アクセス LED (オレンジ、High 点灯、PC2)。アクセス時と挿入時の点灯・消灯は io/sd_detect が行う
constexpr hw::Port kSdLedPort = hw::kPortC;
constexpr unsigned kSdLedPin = 2;

// WS2812B データ (TIM1_CH1、PA8)
constexpr hw::Port kLedDataPort = hw::kPortA;
constexpr unsigned kLedDataPin = 8;

// タクトスイッチ (GND 接地、内蔵プルアップ)。MAIN=PB0 / UP=PB1 / DOWN=PB4
// PB2 は BOOT1。UART (USART1) 書き込みのため 10kΩ で DGND へプルダウンしてあり、ファームウェアは触らない (リセット後の浮き入力のまま)
constexpr hw::Port kSwPort = hw::kPortB;
constexpr unsigned kSwMainPin = 0;
constexpr unsigned kSwUpPin = 1;
constexpr unsigned kSwDownPin = 4;

}  // namespace io::pins

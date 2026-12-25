#pragma once

// 基板上の MCU 周辺 (SPI CS・SD 検出・VBUS 検出・電源 EN など) の GPIO をまとめて初期化・制御する。
namespace io::ch32v307 {

// MCU 側の共通初期化: GPIO/AFIO クロック有効化と、SPI の CS ピンを非選択 (High) にする。
// ±9V LDO の EN (PC7) は Low のままにする。他のチップ初期化より先に呼ぶこと。
// 引数: なし
// 戻り値: なし
void init();

// LT3045 / LT3094 の EN/UV。TAC5212 と MCP4651 (音量 0) の初期化から 100ms 後に true にする。
// 引数: on = true で ±9V LDO を有効 (PC7 を High)、false で無効 (Low)
// 戻り値: なし
void set_pwr_en(bool on);

// USB の VBUS が来ているか (PC10 = VUSB_DET、High で接続)。io::ch32v307::init() の後で呼ぶ。
// 数 ms の間 High が続いたときだけ true (最大約 5ms ブロックする)
// 引数: なし
// 戻り値: true = VBUS を検出した、false = 検出しない (途中で Low を読んだ場合を含む)
bool vbus_present();

}  // namespace io::ch32v307

#pragma once

// SD カードの抜き差し検出 (PC4 = SD_DET、Low アクティブ)。EXTI4 の両エッジ割り込みで受ける。
// 割り込みでは SD にも FAT にも触れない。挿入で LED を 200ms 点灯 (TIM2 ワンショット)、
// 取り外しでフラグを立てるだけ。作業領域の初期化は take_removed() を見た側が行う。
namespace io::sd_detect {

constexpr unsigned kInsertLedMs = 200;  // 挿入時の LED 点灯時間 (ms)
constexpr unsigned kAccessLedMs = 40;  // 最後のアクセスからこの時間 (ms) は点灯を保つ (1 ブロックは数百 µs で短すぎるため)

// LED を点灯し、ms 後に TIM2 の割り込みで消灯する。点灯中に呼ぶと数え直す。割り込みと同時に呼んでもよい
// 引数: ms = 点灯時間 (ms)
// 戻り値: なし
void pulse_led(unsigned ms);

// TIM2 (LED 消灯用ワンショット) と EXTI4 (PC4 の両エッジ) を設定して割り込みを許可する。
// PC4 は io::ch32v305::init() で入力にしておくこと。保留中の割り込みを捨ててから許可する
// 引数: なし
// 戻り値: なし
void init();

// 現在カードが挿入されているか (PC4 の論理レベル)
// 引数: なし
// 戻り値: true = 挿入されている、false = 挿入されていない
bool present();

// 取り外しがあったら true を返してフラグを下ろす。取り外し後に再挿入されていても true
// 引数: なし
// 戻り値: true = 前回の呼び出し以降に取り外しがあった、false = なかった
bool take_removed();

}  // namespace io::sd_detect

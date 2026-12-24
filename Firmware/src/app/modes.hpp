#pragma once

#include "../display/display.hpp"
#include "../io/buttons.hpp"

// 各動作モードのエントリ関数と、モード間で共有する Env の宣言。実装は mode ごとの .cpp にある。
namespace app {

// 全モードが共有する、常駐のハードウェア (main が持つ)。参照は main のローカル変数を指す。
struct Env {
    display::Display &display;
    io::Buttons &buttons;
};

// ゲームモード: ゲームを選んで遊ぶ。ゲームは自分で終わるとゲーム選択へ戻り、選択画面の末尾の「Back」でモード選択へ戻る。
// 3 ボタンを 4 秒押し続けると、全モードで割り込みが緊急停止してリセットし、電源投入時と同じ USB / SD の判定でモードが決まる (app/all_buttons_reset.hpp)。
// モード選択へ戻るときはリセットする (戻らない)。chips::init_all() の後で呼ぶこと。
// 引数: env = 共有ハードウェア (表示装置とボタン)
// 戻り値: 戻らない
[[noreturn]] void run_game_mode(Env &env);

// SD プレイヤーモード: 入ったときにカードの FAT 情報を読み、曲の一覧 (降順) を作る。
// 実行中にカードを抜いたら、一覧と作業領域をリセットで捨ててモード選択へ戻る (カードには触らない)。
// 一覧のバッファは 8KB。モード選択へ戻るときはリセットする。
// 引数: env = 共有ハードウェア (表示装置とボタン)
// 戻り値: 戻らない
[[noreturn]] void run_sd_player_mode(Env &env);

// DAC/ADC モード (PC 接続)。電源投入時に USB が接続されていると入る。USB Audio 2.0 で再生 / 録音デバイスになる
// (44.1 / 48 / 96 / 192kHz、16 / 24bit)。44.1kHz は MCU、それ以外は TAC5212 (24.576MHz) が I2S のクロックを出す。
// 実行中に USB を抜く (VBUS が約 150ms 続けて検出できない) と、モードボタン長押しと同じくモード選択へ戻る (リセット)。
// 引数: env = 共有ハードウェア (表示装置とボタン)
// 戻り値: 戻らない
[[noreturn]] void run_dac_adc_mode(Env &env);

// バイパスモード。電源投入時に USB も SD カードも検出されないと入る。LINE-IN → ADC → MCU → DAC → LINE-OUT / ヘッドフォンを
// 192kHz / 24bit 固定で通す (TAC5212 がコントローラで 24.576MHz から I2S のクロックを出す)。UP / DOWN で音量を変える。
// モードボタン長押しでモード選択へ戻る (リセット)。
// 引数: env = 共有ハードウェア (表示装置とボタン)
// 戻り値: 戻らない
[[noreturn]] void run_bypass_mode(Env &env);

// モード選択: UP/DOWN で選び、メインで決定してそのモードへリセットする (戻らない)。
// 画面は 128x64 に収まる 4 行のリストで、選択中は反転、入りきらないときはスクロールバーを出す。
// 条件を満たさない項目は暗く表示してカーソルを止めず、決定もできない:
// DAC/ADC は USB (PC) の接続、SD PLAYER は SD カードの挿入、GAME は Flash のゲームデータが必要。
// 未実装のモードも選べない。USB と SD の抜き差しは表示中に追従する。
// 引数: env = 共有ハードウェア (表示装置とボタン)
// 戻り値: 戻らない
[[noreturn]] void run_menu(Env &env);

// フォントが未書き込みのときの書き込みモード。FONT.BIN は必須、GAME.BIN は無ければゲームなし。
// 表示装置は使わず LED だけで状態を示す。SD カードと FONT.BIN が揃うまで待ち続け、完了するとリセットする。
// 引数: なし
// 戻り値: 戻らない
[[noreturn]] void run_flash_write_mode();

// 起動直後に UP+DOWN が同時押しされ続けているか (500ms)。chips::init_all() と Buttons::init() の後で呼ぶ。
// 引数: env = 共有ハードウェア (ボタンを更新する)
// 戻り値: true = 500ms の間 UP+DOWN が押され続けた (裏モードを起動する)、false = それ以外
bool backdoor_requested(Env &env);

// 裏モード: 「全消去」「ゲームのみ書き込み」「本体 FW 更新」を表示装置で選んで実行する。
// メイン長押しでモード選択へ戻る (リセット)。
// 引数: env = 共有ハードウェア (表示装置とボタン)
// 戻り値: 戻らない
[[noreturn]] void run_backdoor_mode(Env &env);

}  // namespace app

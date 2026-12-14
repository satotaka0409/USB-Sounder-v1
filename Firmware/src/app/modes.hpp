#pragma once

#include "../display/display.hpp"
#include "../io/buttons.hpp"

namespace app {

// 全モードが共有する、常駐のハードウェア (main が持つ)
struct Env {
    display::Display &display;
    io::Buttons &buttons;
};

// ゲームモード: ゲームを選んで遊ぶ。モードボタン長押しでゲームからゲーム選択へ、選択画面からモード選択へ戻る。
// モード選択へ戻るときはリセットする (戻らない)。chips::init_all() の後で呼ぶこと
[[noreturn]] void run_game_mode(Env &env);

// SD プレイヤーモード: 入ったときにカードの FAT 情報を読み、曲の一覧 (降順) を作る。
// 抜かれたら一覧と作業領域を捨てるだけでカードは読まず、挿入されたら読み直す。
// 一覧のバッファは 8KB。モード選択へ戻るときはリセットする (戻らない)
[[noreturn]] void run_sd_player_mode(Env &env);

// モード選択: UP/DOWN で選び、メインで決定してそのモードへリセットする (戻らない)。
// ゲームが Flash に書かれていないときは「ゲーム」を選択肢に出さない
[[noreturn]] void run_menu(Env &env);

// フォントが未書き込みのときの書き込みモード。FONT.BIN は必須、GAME.BIN は無ければゲームなし。
// 表示装置は使わず LED だけで状態を示す。完了するとリセットする (戻らない)
[[noreturn]] void run_flash_write_mode();

// 起動直後に UP+DOWN が同時押しされ続けているか (500ms)。chips::init_all() と Buttons::init() の後で呼ぶ
bool backdoor_requested(Env &env);

// 裏モード: 「全消去」「ゲームのみ書き込み」を表示装置で選んで実行する。メイン長押しでモード選択へ戻る (リセット)
[[noreturn]] void run_backdoor_mode(Env &env);

}  // namespace app

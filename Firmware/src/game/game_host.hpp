#pragma once

#include "../display/display.hpp"
#include "../io/buttons.hpp"
#include "../sound/tone_synth.hpp"
#include "host_api.h"

// ゲームへ渡す GameHostApi を、本体の Display / Buttons / ToneSynth につなぐ。
// ゲームのコールバックは C の関数ポインタなので、結線先は内部の静的変数に持つ (同時に使えるのは 1 組だけ)。
// ボタンの更新は、ゲームが呼ぶ buttons() / millis() / delay_ms() / should_exit() のたびに行う。
namespace game {

// ゲームから使う本体の資源への参照。bind_host() に渡す。
struct HostContext {
    display::Display *display;  // 描画先 (NULL 不可)
    io::Buttons *buttons;       // ボタン入力 (NULL 不可。ゲームの呼び出しのたびに update() される)
    sound::ToneSynth *synth;    // 効果音 (NULL 不可)
};

// 結線して API 表を返す。終了要求は解除される。乱数の種に現在時刻 (board::millis()) を混ぜる。
// 引数: ctx = 結線先 (内容をコピーして保持するので、指す先のオブジェクトはゲーム終了まで有効であること)
// 戻り値: ゲームへ渡す API 表 (静的領域のもの。有効期間はプログラム全体)
const GameHostApi &bind_host(const HostContext &ctx);

// ゲーム実行中にメインボタンの長押しがあったか (should_exit() が真になった理由)
// 引数: なし
// 戻り値: true = 長押しによる終了要求がある、false = 無い (bind_host() で解除される)
bool exit_requested();

}  // namespace game

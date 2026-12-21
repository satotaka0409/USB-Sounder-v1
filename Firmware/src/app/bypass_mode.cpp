// バイパスモード (run_bypass_mode) の実装。
#include "../board.hpp"
#include "boot_request.hpp"
#include "modes.hpp"

namespace app {

// 電源投入時に USB も SD カードも検出されないと入る。
// 現状は入口だけで、表示のみ。LINE-IN → ADC (I2S3 受信) → SoC → DAC (I2S2 送信) → LINE-OUT / ヘッドフォンは未接続。
// 起動後に USB や SD カードを抜き差ししても、モードは自動では変わらない
[[noreturn]] void run_bypass_mode(Env &env) {
    env.display.clear();
    env.display.draw_text(0, 12, "BYPASS");
    env.display.draw_text(0, 28, "LINE IN-OUT");
    env.display.flush();

    while (true) {
        env.buttons.update(board::millis());
        if (env.buttons.long_pressed()) reset_into(ModeId::kMenu);
        board::delay_ms(5);
    }
}

}  // namespace app

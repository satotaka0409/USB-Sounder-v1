// DAC/ADC モード (run_dac_adc_mode) の実装。
#include "../board.hpp"
#include "../io/ch32v305.hpp"
#include "boot_request.hpp"
#include "modes.hpp"

namespace app {

// PC 接続の DAC/ADC モード。電源投入時に USB (VBUS) が来ていると入る。
// 実行中に USB を抜くと、モード選択へ戻る (リセット)。起動後に USB を挿しても、モードは自動では変わらない。
// 現状は入口だけで、表示と USB 接続の監視をする。USB Audio (再生 = I2S2 送信、録音 = I2S3 受信) は未接続。
[[noreturn]] void run_dac_adc_mode(Env &env) {
    constexpr std::uint32_t kPollMs = 50;  // VBUS を確認する間隔 (ms)
    constexpr unsigned kLostPolls = 3;  // 続けて検出できなかったときだけ抜かれたとみなす (約 150ms)

    env.display.clear();
    env.display.draw_text(0, 12, "DAC/ADC");
    env.display.draw_text(0, 28, "USB 接続");
    env.display.flush();

    unsigned lost = 0;
    std::uint32_t last_poll = board::millis();
    while (true) {
        const std::uint32_t now = board::millis();
        env.buttons.update(now);
        if (env.buttons.long_pressed()) reset_into(ModeId::kMenu);

        if (now - last_poll >= kPollMs) {
            last_poll = now;
            lost = io::ch32v305::vbus_present() ? 0 : lost + 1;
            if (lost >= kLostPolls) reset_into(ModeId::kMenu);
        }
        board::delay_ms(5);
    }
}

}  // namespace app

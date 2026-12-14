#include "ch32v305.hpp"

#include "pins.hpp"

namespace io::ch32v305 {

// 周辺チップで使う GPIO ポートのクロックを有効にし、SPI Flash / SD の CS を設定する
void init() {
    using namespace hw;
    reg(kRccApb2Enr) |= kApb2Afio | kApb2IopA | kApb2IopB | kApb2IopC;

    // CS を先に High にしてから出力にする (起動時の誤選択防止)
    gpio_write(pins::kSdCsPort, pins::kSdCsPin, true);
    gpio_write(pins::kFlashCsPort, pins::kFlashCsPin, true);
    gpio_config(pins::kSdCsPort, pins::kSdCsPin, kGpioOutPp);
    gpio_config(pins::kFlashCsPort, pins::kFlashCsPin, kGpioOutPp);

    gpio_write(pins::kSdLedPort, pins::kSdLedPin, false);
    gpio_config(pins::kSdLedPort, pins::kSdLedPin, kGpioOutPp);

    gpio_config(pins::kSdDetPort, pins::kSdDetPin, kGpioInPull);
    gpio_write(pins::kSdDetPort, pins::kSdDetPin, pins::kSdDetActiveLow);  // ODR=1 でプルアップ、0 でプルダウン

    // 出力にする前に Low を書いて、±9V をシャットダウンのままにする
    gpio_write(pins::kPwrEnPort, pins::kPwrEnPin, false);
    gpio_config(pins::kPwrEnPort, pins::kPwrEnPin, kGpioOutPp);

    // GPO1 が Hi-Z の間、PB0 を浮かさない
    gpio_config(pins::kCodecGpoPort, pins::kCodecGpoPin, kGpioInPull);
    gpio_write(pins::kCodecGpoPort, pins::kCodecGpoPin, true);
}

void set_pwr_en(bool on) {
    hw::gpio_write(pins::kPwrEnPort, pins::kPwrEnPin, on);
}

}  // namespace io::ch32v305

// ファームウェアのエントリポイント。ハードウェアを初期化し、起動要求 / 電源投入時の状態から動作モードを決めて実行する。
#include <cstdio>

#include "app/all_buttons_reset.hpp"
#include "app/boot_request.hpp"
#include "app/modes.hpp"
#include "board.hpp"
#include "chips/chips.hpp"
#include "display/display.hpp"
#include "flash_store/flash_store.hpp"
#include "io/buttons.hpp"
#include "io/ch32v307.hpp"
#include "io/sd_detect.hpp"
#include "version.h"

// startup.S から呼ばれる。各モードは戻らない (モードを抜けるときはリセットする) ので、main も戻らない。
// 引数: なし
// 戻り値: 戻らない (int だが、return に到達しない)
int main() {
    // ボード (クロック・UART・LED) を初期化し、ファームウェアのバージョンを出力する
    board::Board brd;
    brd.init();
    std::printf("USB-Sounder FW %s (%s)\r\n", USB_SOUNDER_FW_VERSION, USB_SOUNDER_FW_GIT_HASH);

    // 起動要求は他の初期化より先に読んで消す (.noinit を電源投入直後の不定値のまま残さない)。
    // 要求がある (モード選択などからのリセット) ときはその要求を優先し、電源投入直後だけ USB / SD を見て決める
    app::ModeId mode = app::ModeId::kMenu;
    const bool requested = app::take_boot_request(mode);

    // 周辺チップを初期化し、結果をログに出す
    const chips::Result r = chips::init_all();
    std::printf("init: mcp4651=%d tac5212=%d (sts0=%02X sts1=%02X) ssd1306=%d w25q16=%d (id=%02X %02X %02X)\r\n",
                r.mcp4651, r.tac5212, r.tac5212_status.dev_sts0, r.tac5212_status.dev_sts1,
                r.ssd1306, r.w25q16, r.flash_id.manufacturer, r.flash_id.memory_type,
                r.flash_id.capacity);
    std::printf("init: sd type=%d\r\n", static_cast<int>(r.sd.type));

    // フレームバッファ (1KB) をスタック (2KB) に取らないよう static にする (.bss に置かれる)
    static display::Display display;
    display.init();
    io::Buttons buttons;
    buttons.init();
    app::Env env{display, buttons};
    app::all_buttons_reset_init(env);  // 3 ボタンを 4 秒押し続けると、割り込みで緊急停止してリセットする (全モード共通)

    // フォントが無ければ書き込みモード (表示装置は使えない)。UP+DOWN 同時押し起動なら裏モード
    if (!flash_store::present(flash_store::kFont)) app::run_flash_write_mode();
    if (app::backdoor_requested(env)) app::run_backdoor_mode(env);

    // 電源投入直後は、USB (PC 接続) と SD カードの有無で起動モードを決める。両方あれば USB を優先する
    if (!requested) {
        const bool usb = io::ch32v307::vbus_present();
        const bool sd = io::sd_detect::present();
        mode = app::select_power_on_mode(usb, sd);
        std::printf("boot: usb=%d sd=%d mode=%u\r\n", usb, sd, static_cast<unsigned>(mode));
    }

    // ゲームが消えた状態でゲームモードの要求が残っていてもモード選択に戻す
    if (mode == app::ModeId::kGame && !flash_store::present(flash_store::kGame)) app::run_menu(env);

    // どの run_*() も戻らないので、case に break は要らない
    switch (mode) {
        case app::ModeId::kGame:
            app::run_game_mode(env);
        case app::ModeId::kSdPlayer:
            app::run_sd_player_mode(env);
        case app::ModeId::kDacAdc:
            app::run_dac_adc_mode(env);
        case app::ModeId::kBypass:
            app::run_bypass_mode(env);
        case app::ModeId::kMenu:
        default:
            app::run_menu(env);
    }
}

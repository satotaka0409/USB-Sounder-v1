#include <cstdio>

#include "app/boot_request.hpp"
#include "app/modes.hpp"
#include "board.hpp"
#include "chips/chips.hpp"
#include "display/display.hpp"
#include "flash_store/flash_store.hpp"
#include "io/buttons.hpp"
#include "version.h"

int main() {
    // ボード (クロック・UART・LED) を初期化し、ファームウェアのバージョンを出力する
    board::Board brd;
    brd.init();
    std::printf("USB-Sounder FW %s (%s)\r\n", USB_SOUNDER_FW_VERSION, USB_SOUNDER_FW_GIT_HASH);

    // 起動要求は他の初期化より先に読んで消す (.noinit を電源投入直後の不定値のまま残さない)
    const app::ModeId mode = app::take_boot_request();

    // 周辺チップを初期化し、結果をログに出す
    const chips::Result r = chips::init_all();
    std::printf("init: mcp4651=%d tac5212=%d (sts0=%02X sts1=%02X) ssd1306=%d w25q16=%d (id=%02X %02X %02X)\r\n",
                r.mcp4651, r.tac5212, r.tac5212_status.dev_sts0, r.tac5212_status.dev_sts1,
                r.ssd1306, r.w25q16, r.flash_id.manufacturer, r.flash_id.memory_type,
                r.flash_id.capacity);
    std::printf("init: sd type=%d\r\n", static_cast<int>(r.sd.type));

    display::Display display;
    display.init();
    io::Buttons buttons;
    buttons.init();
    app::Env env{display, buttons};

    // フォントが無ければ書き込みモード (表示装置は使えない)。UP+DOWN 同時押し起動なら裏モード
    if (!flash_store::present(flash_store::kFont)) app::run_flash_write_mode();
    if (app::backdoor_requested(env)) app::run_backdoor_mode(env);

    // ゲームが消えた状態でゲームモードの要求が残っていてもモード選択に戻す
    if (mode == app::ModeId::kGame && !flash_store::present(flash_store::kGame)) app::run_menu(env);

    switch (mode) {
        case app::ModeId::kGame:
            app::run_game_mode(env);
        case app::ModeId::kSdPlayer:
            app::run_sd_player_mode(env);
        case app::ModeId::kMenu:
        default:
            app::run_menu(env);
    }
}

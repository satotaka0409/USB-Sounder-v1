// ゲームモード (run_game_mode) の実装。ゲーム選択画面と、ゲームの起動・音の初期化を行う。
#include <cstdio>

#include "../board.hpp"
#include "../game/game_bundle.hpp"
#include "../game/game_host.hpp"
#include "../io/i2s_out.hpp"
#include "../sound/sound.hpp"
#include "../sound/tone_synth.hpp"
#include "../util/overlay.hpp"
#include "boot_request.hpp"
#include "modes.hpp"

namespace app {

namespace {

// .arena の先頭 16KB はゲームのロード先。その後ろに、ゲームモードの本体側オブジェクトを置く
struct GameModeMem {
    io::I2sOut i2s;
    sound::ToneSynth synth;
    sound::Sound snd;
    game::GameBundle bundle;
};
static_assert(game::kRamSize + sizeof(GameModeMem) <= util::kOverlayBytes, "ゲームモードのメモリが .arena に収まらない");

constexpr int kRowHeight = 12;        // 選択画面の 1 行の高さ (px)
constexpr unsigned kVisibleRows = 4;  // 選択画面に同時に出す行数

// ゲーム選択画面を描いて表示装置へ反映する。ゲームが 1 つもなければ「NO GAME」を出す。
// 選択中の行が見えるようにスクロールし、その行の左に「>」を付ける。
// 引数: d = 描画先の表示装置、m = ゲームモードのメモリ (一覧の取得に使う)、selected = 選択中のゲームの番号 (0 始まり)
// 戻り値: なし
void draw_list(display::Display &d, const GameModeMem &m, unsigned selected) {
    d.clear();
    d.draw_text(0, 0, "GAME");
    if (m.bundle.count() == 0) {
        d.draw_text(0, 20, "NO GAME");
    } else {
        const unsigned first = selected >= kVisibleRows ? selected - kVisibleRows + 1 : 0;
        for (unsigned row = 0; row < kVisibleRows && first + row < m.bundle.count(); ++row) {
            const int y = 14 + static_cast<int>(row) * kRowHeight;
            if (first + row == selected) d.draw_text(0, y, ">");
            d.draw_text(8, y, m.bundle.name(first + row));
        }
    }
    d.flush();
}

}  // namespace

void run_game_mode(Env &env) {
    GameModeMem *m = util::overlay_new<GameModeMem>(game::kRamSize);

    // 音: TAC5212 を起こして I2S (スレーブ) を流し始める。DAC は左のデータを左右に出す (モノラル)。失敗しても遊べる (無音)
    const bool sound_ok = m->snd.init(true) && m->i2s.init(io::I2sRole::kSlave);
    if (sound_ok) {
        m->synth.attach(m->i2s);
        m->i2s.start();
    } else {
        std::printf("game: sound init failed\r\n");
    }

    m->bundle.init();
    const game::HostContext ctx{&env.display, &env.buttons, &m->synth};

    unsigned selected = 0;
    while (true) {
        draw_list(env.display, *m, selected);

        // ゲーム選択: UP/DOWN で選び、メインのクリックで開始、長押しでモード選択へ
        bool start = false;
        while (!start) {
            env.buttons.update(board::millis());
            if (env.buttons.long_pressed()) reset_into(ModeId::kMenu);

            const unsigned n = m->bundle.count();
            const std::uint32_t p = env.buttons.pressed();
            if (n > 0 && (p & io::kBtnUp)) {
                selected = (selected + n - 1) % n;
                draw_list(env.display, *m, selected);
            } else if (n > 0 && (p & io::kBtnDown)) {
                selected = (selected + 1) % n;
                draw_list(env.display, *m, selected);
            }
            start = n > 0 && (env.buttons.clicked() & io::kBtnMain);
            board::delay_ms(5);
        }

        const int result = m->bundle.run(selected, game::bind_host(ctx));
        m->synth.stop_all();
        // run() は読み込みに失敗すると -1 を返す。その場合はエラーを出して選択画面へ戻る
        if (result < 0) {
            env.display.clear();
            env.display.draw_text(0, 0, "LOAD ERROR");
            env.display.flush();
            board::delay_ms(1500);
        }
    }
}

}  // namespace app

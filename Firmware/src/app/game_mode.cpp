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

// ゲーム選択画面の項目数 (ゲーム + 末尾の「Back」)。
// 引数: m = ゲームモードのメモリ (ゲーム数の取得に使う)
// 戻り値: 項目数 (1 以上)
unsigned item_count(const GameModeMem &m) { return m.bundle.count() + 1; }

// ゲーム選択画面を描いて表示装置へ反映する。項目は、ゲームの名前と、末尾の「Back」(モード選択へ戻る)。
// ゲームが 1 つもなければ見出しに「NO GAME」も出す。
// 選択中の行が見えるようにスクロールし、その行の左に「>」を付ける。
// 引数: d = 描画先の表示装置、m = ゲームモードのメモリ (一覧の取得に使う)、selected = 選択中の項目の番号 (0 始まり)
// 戻り値: なし
void draw_list(display::Display &d, const GameModeMem &m, unsigned selected) {
    d.clear();
    d.draw_text(0, 0, "GAME");
    if (m.bundle.count() == 0) d.draw_text(40, 0, "NO GAME");
    const unsigned n = item_count(m);
    const unsigned first = selected >= kVisibleRows ? selected - kVisibleRows + 1 : 0;
    for (unsigned row = 0; row < kVisibleRows && first + row < n; ++row) {
        const unsigned i = first + row;
        const int y = 14 + static_cast<int>(row) * kRowHeight;
        if (i == selected) d.draw_text(0, y, ">");
        d.draw_text(8, y, i < m.bundle.count() ? m.bundle.name(i) : "Back");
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

        // ゲーム選択: UP/DOWN で選び、メインのクリックで決定。末尾の「Back」を決定するとモード選択へ戻る
        bool start = false;
        while (!start) {
            env.buttons.update(board::millis());

            const unsigned n = item_count(*m);
            const std::uint32_t p = env.buttons.pressed();
            if (p & io::kBtnUp) {
                selected = (selected + n - 1) % n;
                draw_list(env.display, *m, selected);
            } else if (p & io::kBtnDown) {
                selected = (selected + 1) % n;
                draw_list(env.display, *m, selected);
            }
            start = env.buttons.clicked() & io::kBtnMain;
            board::delay_ms(5);
        }

        if (selected >= m->bundle.count()) reset_into(ModeId::kMenu);  // 「Back」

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

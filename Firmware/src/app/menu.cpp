#include "../board.hpp"
#include "../flash_store/flash_store.hpp"
#include "boot_request.hpp"
#include "modes.hpp"

namespace app {

namespace {

struct Item {
    const char *name;
    bool implemented;
    bool needs_game;  // Flash にゲームが無いときは選択肢に出さない
    ModeId mode;
};

// 未実装のモードは表示だけして、選んでも何も起きない
constexpr Item kItems[] = {
    {"BYPASS", false, false, ModeId::kMenu},
    {"DAC/ADC", false, false, ModeId::kMenu},
    {"SD PLAYER", true, false, ModeId::kSdPlayer},
    {"GAME", true, true, ModeId::kGame},
    {"LABO", false, false, ModeId::kMenu},
};
constexpr unsigned kMaxItems = sizeof(kItems) / sizeof(kItems[0]);
constexpr unsigned kVisibleRows = 4;
constexpr int kRowHeight = 12;

// 表示するモード (kItems の添字) の一覧
struct Visible {
    unsigned index[kMaxItems];
    unsigned count = 0;
};

Visible build_visible() {
    const bool has_game = flash_store::present(flash_store::kGame);
    Visible v;
    for (unsigned i = 0; i < kMaxItems; ++i) {
        if (kItems[i].needs_game && !has_game) continue;
        v.index[v.count++] = i;
    }
    return v;
}

void draw(display::Display &d, const Visible &v, unsigned selected) {
    d.clear();
    d.draw_text(0, 0, "MODE");
    const unsigned first = selected >= kVisibleRows ? selected - kVisibleRows + 1 : 0;
    for (unsigned row = 0; row < kVisibleRows && first + row < v.count; ++row) {
        const int y = 14 + static_cast<int>(row) * kRowHeight;
        const Item &it = kItems[v.index[first + row]];
        if (first + row == selected) d.draw_text(0, y, ">");
        d.draw_text(8, y, it.name);
        if (!it.implemented) d.draw_text(100, y, "-");
    }
    d.flush();
}

}  // namespace

void run_menu(Env &env) {
    const Visible v = build_visible();
    unsigned selected = 0;
    draw(env.display, v, selected);
    while (true) {
        env.buttons.update(board::millis());
        const std::uint32_t p = env.buttons.pressed();
        if (p & io::kBtnUp) {
            selected = (selected + v.count - 1) % v.count;
            draw(env.display, v, selected);
        } else if (p & io::kBtnDown) {
            selected = (selected + 1) % v.count;
            draw(env.display, v, selected);
        }
        const Item &it = kItems[v.index[selected]];
        if ((env.buttons.clicked() & io::kBtnMain) && it.implemented) reset_into(it.mode);
        board::delay_ms(5);
    }
}

}  // namespace app

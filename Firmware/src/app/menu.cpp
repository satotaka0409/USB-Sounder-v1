// モード選択 (run_menu) の実装。項目の表示と、USB / SD の状態に応じた選択可否の判定をする。
#include "../board.hpp"
#include "../flash_store/flash_store.hpp"
#include "../io/ch32v307.hpp"
#include "../io/sd_detect.hpp"
#include "boot_request.hpp"
#include "modes.hpp"

namespace app {

namespace {

// 選ぶのに必要な条件。満たしていない項目は表示するが、カーソルは止まらず、決定もできない
enum class Need { kNone, kUsb, kSd, kGame };

// モード選択の 1 項目。
struct Item {
    const char *name;  // 表示名
    bool implemented;  // 未実装の項目は選べない
    Need need;         // 選ぶのに必要な条件
    ModeId mode;       // 決定したときにリセットして入るモード
};

// 表示順の項目表
constexpr Item kItems[] = {
    {"BYPASS", true, Need::kNone, ModeId::kBypass},
    {"DAC/ADC", true, Need::kUsb, ModeId::kDacAdc},
    {"SD PLAYER", true, Need::kSd, ModeId::kSdPlayer},
    {"GAME", true, Need::kGame, ModeId::kGame},  // 外付け Flash にゲームデータ (GAME.BIN) が無いと選べない
    {"LABO", false, Need::kNone, ModeId::kMenu},
};
constexpr unsigned kItemCount = sizeof(kItems) / sizeof(kItems[0]);

// 128x64 の画面。1 行 12px。タイトル 1 行 + 区切り線 + 項目 4 行 (15〜63)
constexpr int kRowHeight = 12;        // 1 行の高さ (px)
constexpr unsigned kVisibleRows = 4;  // 同時に出す項目の行数
constexpr int kListTop = 15;  // 項目リストの上端の y
constexpr int kListRight = 124;  // これより右 2px はスクロールバー
constexpr std::uint8_t kDim = 70;  // 選べない項目・非接続表示の明るさ (0〜255)
constexpr std::uint32_t kUsbPollMs = 100;  // VBUS は読むのに数 ms かかるので間引く

// 今の USB / SD / ゲームデータの状態
struct Inputs {
    bool usb = false;
    bool sd = false;
    bool game = false;  // ゲームデータは Flash に書かれているかどうか。メニュー表示中は変わらない
};

// 項目が今選べるか。
// 引数: it = 調べる項目、in = 今の USB / SD / ゲームデータの状態
// 戻り値: true = 実装済みで、必要な条件を満たしている、false = 選べない
bool selectable(const Item &it, const Inputs &in) {
    if (!it.implemented) return false;
    switch (it.need) {
        case Need::kUsb:
            return in.usb;
        case Need::kSd:
            return in.sd;
        case Need::kGame:
            return in.game;
        case Need::kNone:
            break;
    }
    return true;
}

// from の次から dir (+1 / -1) 方向に、選べる項目を探す (端は回り込む)。from = -1 で先頭から。無ければ -1。
// 引数: in = 今の USB / SD / ゲームデータの状態、from = 起点の項目番号 (-1 可)、dir = 探す向き (+1 = 下、-1 = 上)
// 戻り値: 見つかった項目番号 (from 自身も最後に調べる)、選べる項目が 1 つもなければ -1
int next_selectable(const Inputs &in, int from, int dir) {
    constexpr int n = static_cast<int>(kItemCount);
    for (int step = 1; step <= n; ++step) {
        const int i = ((from + dir * step) % n + n) % n;
        if (selectable(kItems[i], in)) return i;
    }
    return -1;
}

// 選べない理由を右端に短く出すための文字列を返す。
// 引数: it = 項目
// 戻り値: 未実装なら "-"、必要な条件ごとに "USB" / "SD" / "DATA"、条件なしなら ""。静的な文字列で NULL にならない
const char *reason(const Item &it) {
    if (!it.implemented) return "-";
    switch (it.need) {
        case Need::kUsb:
            return "USB";
        case Need::kSd:
            return "SD";
        case Need::kGame:
            return "DATA";
        case Need::kNone:
            break;
    }
    return "";
}

// モード選択画面全体を描いて表示装置へ反映する。タイトル行、項目リスト、(項目が多いときだけ) スクロールバーを描く。
// 引数: d = 描画先の表示装置、in = 今の USB / SD / ゲームデータの状態、selected = 選択中の項目番号 (-1 = 選択なし)
// 戻り値: なし
void draw(display::Display &d, const Inputs &in, int selected) {
    d.clear();

    // タイトルと、USB / SD の状態 (あれば明るく、なければ暗く)
    d.draw_text(0, 0, "MODE");
    const unsigned w_sd = d.text_width("SD");
    const unsigned w_usb = d.text_width("USB");
    const int x_sd = display::kWidth - static_cast<int>(w_sd);
    const int x_usb = x_sd - 6 - static_cast<int>(w_usb);
    d.print_string(x_usb, 0, in.usb ? 255 : kDim, "USB");
    d.print_string(x_sd, 0, in.sd ? 255 : kDim, "SD");
    d.draw_hline(0, 13, display::kWidth);

    // 選択中の項目が見える範囲にスクロールする
    const unsigned sel = selected < 0 ? 0 : static_cast<unsigned>(selected);
    const unsigned first = sel >= kVisibleRows ? sel - kVisibleRows + 1 : 0;
    for (unsigned row = 0; row < kVisibleRows && first + row < kItemCount; ++row) {
        const unsigned i = first + row;
        const Item &it = kItems[i];
        const int y = kListTop + static_cast<int>(row) * kRowHeight;
        const bool ok = selectable(it, in);
        if (static_cast<int>(i) == selected) {
            d.fill_rect(0, y, kListRight, kRowHeight);
            d.print_string(3, y, 0, it.name);  // 反転表示
        } else {
            d.print_string(3, y, ok ? 255 : kDim, it.name);
            const char *why = ok ? "" : reason(it);
            if (*why) {
                d.print_string(kListRight - 2 - static_cast<int>(d.text_width(why)), y, kDim, why);
            }
        }
    }

    // 項目が表示行より多いときだけスクロールバー
    if (kItemCount > kVisibleRows) {
        constexpr int kBarH = static_cast<int>(kVisibleRows) * kRowHeight;
        constexpr int thumb = kBarH * static_cast<int>(kVisibleRows) / static_cast<int>(kItemCount);
        constexpr int travel = kBarH - thumb;
        const int top = kListTop + travel * static_cast<int>(first) / static_cast<int>(kItemCount - kVisibleRows);
        d.draw_vline(127, kListTop, kBarH);
        d.fill_rect(126, top, 2, thumb);
    }
    d.flush();
}

}  // namespace

// 入口の宣言は modes.hpp。UP/DOWN で選べる項目を巡り、メインのクリックで決定する。
void run_menu(Env &env) {
    Inputs in;
    in.usb = io::ch32v307::vbus_present();
    in.sd = io::sd_detect::present();
    in.game = flash_store::present(flash_store::kGame);
    int selected = next_selectable(in, -1, +1);
    std::uint32_t last_usb_poll = board::millis();
    draw(env.display, in, selected);

    while (true) {
        const std::uint32_t now = board::millis();
        env.buttons.update(now);

        // USB / SD の抜き差しを見て、選べる項目を更新する
        Inputs cur = in;
        cur.sd = io::sd_detect::present();
        if (now - last_usb_poll >= kUsbPollMs) {
            cur.usb = io::ch32v307::vbus_present();
            last_usb_poll = board::millis();
        }
        if (cur.usb != in.usb || cur.sd != in.sd) {
            in = cur;
            // カーソルが選べなくなった項目にいたら、次の選べる項目へ移す
            if (selected < 0 || !selectable(kItems[selected], in)) selected = next_selectable(in, selected, +1);
            draw(env.display, in, selected);
        }

        const std::uint32_t p = env.buttons.pressed();
        if (selected >= 0 && (p & (io::kBtnUp | io::kBtnDown))) {
            const int next = next_selectable(in, selected, (p & io::kBtnUp) ? -1 : +1);
            if (next >= 0 && next != selected) {
                selected = next;
                draw(env.display, in, selected);
            }
        }
        if (selected >= 0 && (env.buttons.clicked() & io::kBtnMain)) reset_into(kItems[selected].mode);
        board::delay_ms(5);
    }
}

}  // namespace app

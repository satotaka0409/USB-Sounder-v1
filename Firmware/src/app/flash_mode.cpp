// フラッシュ書き込みモード (run_flash_write_mode) と裏モード (run_backdoor_mode / backdoor_requested) の実装。
// SD カードの FONT.BIN / GAME.BIN / FIRM.BIN を外付け・内蔵 Flash へ書き込む。
#include <cstdio>

#include "../board.hpp"
#include "../chips/sd_card.hpp"
#include "../chips/w25q16.hpp"
#include "../chips/ws2812.hpp"
#include "../file_sys/fat32.hpp"
#include "../file_sys/sd_block_device.hpp"
#include "../flash_store/flash_store.hpp"
#include "../flash_store/self_update.hpp"
#include "../util/overlay.hpp"
#include "boot_request.hpp"
#include "modes.hpp"

namespace app {

namespace {

using flash_store::Result;

constexpr std::uint32_t kBackdoorHoldMs = 500;   // 起動時の UP+DOWN 同時押し継続時間
constexpr std::uint32_t kEraseConfirmMs = 2000;  // 全消去の確定に必要なメイン長押し
constexpr std::uint32_t kEraseTimeoutMs = 10000; // 確認画面の待ち時間

// 書き込みモードと裏モードの作業領域 (.arena の先頭に置く)。
struct FlashMem {
    std::uint8_t buf[flash_store::kChunkBytes];  // Flash 書き込み用の作業バッファ (4KB)
    file_sys::SdBlockDevice dev;
    file_sys::Fat32 fs;
};

// SD カードを初期化して FAT をマウントする。SD_DET で挿入を検出してから呼ぶ。
// 取り外しがあったら作業領域を初期化するだけで、カードは読まない (マウントし直すのはカードがあるときだけ)。
// 引数: m = 作業領域 (dev と fs を使う)
// 戻り値: true = マウントできた、false = カードなし、またはカード初期化 / マウントに失敗
bool mount(FlashMem &m) {
    if (chips::sd_card::take_removed() || !chips::sd_card::card_present()) {
        m.fs.abandon();
        if (!chips::sd_card::card_present()) return false;
    } else {
        m.fs.unmount();
    }
    return m.dev.init() && m.fs.mount(m.dev) == file_sys::Error::kOk;
}

// 状態表示用の LED (WS2812) を指定の色にする。
// 引数: r / g / b = 赤・緑・青の明るさ (0〜255)
// 戻り値: なし
void led(std::uint8_t r, std::uint8_t g, std::uint8_t b) { chips::ws2812::set_color(r, g, b); }

// LED を指定の色で点滅させる。点滅が終わると消灯している。ブロックする。
// 引数: r / g / b = 点滅の色 (0〜255)、times = 点滅回数、on_ms = 点灯時間 (ms)、off_ms = 消灯時間 (ms)
// 戻り値: なし
void blink(std::uint8_t r, std::uint8_t g, std::uint8_t b, unsigned times, std::uint32_t on_ms, std::uint32_t off_ms) {
    for (unsigned i = 0; i < times; ++i) {
        led(r, g, b);
        board::delay_ms(on_ms);
        led(0, 0, 0);
        board::delay_ms(off_ms);
    }
}

// 赤の点滅回数で種別を示し、そのあと 1 秒待つ。回数は kNoCard = 1、kBadFile = 2、それ以外 (kFlashFail / kNoFile) = 3。
// 引数: r = エラーの種別 (kOk 以外)
// 戻り値: なし
void blink_error(Result r) {
    const unsigned n = r == Result::kNoCard ? 1 : r == Result::kBadFile ? 2 : 3;
    blink(255, 0, 0, n, 300, 300);
    board::delay_ms(1000);
}

// ---- 書き込みモード (フォント未書き込み) ----

// FONT.BIN は必須。GAME.BIN は無ければゲームなしにして続行する。
// SD カードと FONT.BIN が揃うまで LED で待ち、書き込みが終わると 3 秒後にモード選択へリセットする。
// 引数: なし
// 戻り値: 戻らない
[[noreturn]] void write_mode_impl() {
    FlashMem *m = util::overlay_new<FlashMem>(0);
    while (true) {
        if (!mount(*m)) {
            blink(255, 160, 0, 1, 500, 500);  // 黄色: SD 待ち
            continue;
        }
        led(0, 0, 255);  // 青: 消去・書き込み・ベリファイ中
        const Result font = flash_store::write_from_sd(flash_store::kFont, m->fs, m->buf);
        if (font == Result::kNoFile) {
            blink(255, 160, 0, 1, 500, 500);  // 黄色: FONT.BIN 待ち
            continue;
        }
        if (font != Result::kOk) {
            blink_error(font);
            continue;
        }

        const Result game = flash_store::write_from_sd(flash_store::kGame, m->fs, m->buf);
        if (game != Result::kOk) {
            flash_store::erase_header(flash_store::kGame);  // 古いゲームを残さない (ゲームなし)
            if (game != Result::kNoFile) blink_error(game);
        }

        led(0, 255, 0);  // 緑: 完了
        board::delay_ms(3000);
        reset_into(ModeId::kMenu);
    }
}

// ---- 裏モード (UP+DOWN 起動) ----

// 裏モードのメニュー項目。
enum Item : unsigned { kEraseAll, kWriteGame, kUpdateSelf, kItemCount };
constexpr const char *kItemNames[kItemCount] = {"Erase all", "Write game only", "Update firmware"};

// 裏モードのメニュー画面を描いて表示装置へ反映する。選択中の項目の左に「>」を付ける。
// 引数: d = 描画先の表示装置、selected = 選択中の項目 (0 〜 kItemCount - 1)
// 戻り値: なし
void draw_list(display::Display &d, unsigned selected) {
    d.clear();
    d.draw_text(0, 0, "SERVICE MODE");
    for (unsigned i = 0; i < kItemCount; ++i) {
        const int y = 16 + static_cast<int>(i) * 14;
        if (i == selected) d.draw_text(0, y, ">");
        d.draw_text(8, y, kItemNames[i]);
    }
    d.draw_text(0, 52, "Hold MAIN: back");
    d.flush();
}

// 画面を消して、1 行目 (y=12) と 2 行目 (y=28) のメッセージを出す。
// 引数: d = 描画先の表示装置、line1 = 1 行目の文字列 (UTF-8、NULL 不可)、line2 = 2 行目の文字列 (NULL なら出さない)
// 戻り値: なし
void show(display::Display &d, const char *line1, const char *line2 = nullptr) {
    d.clear();
    d.draw_text(0, 12, line1);
    if (line2) d.draw_text(0, 28, line2);
    d.flush();
}

// メインを kEraseConfirmMs 押し続けたら true。UP/DOWN か時間切れ (kEraseTimeoutMs) で false。
// 確認画面を出して待つ。ブロックする。
// 引数: env = 共有ハードウェア (ボタンを更新する)、line1 = 確認画面の 1 行目の文字列 (UTF-8、NULL 不可)
// 戻り値: true = メインを 2 秒押し続けた (実行を確定)、false = UP/DOWN が押された、または 10 秒経った (取り消し)
bool confirm_hold(Env &env, const char *line1) {
    show(env.display, line1, "Hold MAIN 2s to run");
    const std::uint32_t start = board::millis();
    std::uint32_t held_since = 0;
    bool held = false;
    while (board::millis() - start < kEraseTimeoutMs) {
        const std::uint32_t now = board::millis();
        env.buttons.update(now);
        if (env.buttons.pressed() & (io::kBtnUp | io::kBtnDown)) return false;
        if (env.buttons.down() & io::kBtnMain) {
            if (!held) {
                held = true;
                held_since = now;
            } else if (now - held_since >= kEraseConfirmMs) {
                return true;
            }
        } else {
            held = false;
        }
        board::delay_ms(5);
    }
    return false;
}

// 外付け Flash の全消去。confirm_hold() で確定したときだけ実行する。
// 成功すると 1.5 秒後にリセットする (フォントが消えるので、次の起動は書き込みモードになる)。
// 引数: env = 共有ハードウェア (表示装置とボタン)
// 戻り値: なし (確定しなかったときは何もせず戻る。消去に失敗したときはエラーを表示して戻る。成功時は戻らない)
void erase_all(Env &env) {
    if (!confirm_hold(env, "Erase all data?")) return;
    led(0, 0, 255);
    show(env.display, "Erasing...");
    if (chips::w25q16::erase_chip()) {
        show(env.display, "Erased", "Restarting...");
        led(0, 255, 0);
        board::delay_ms(1500);
        reset_into(ModeId::kMenu);  // フォントが無いので、次の起動は書き込みモードになる
    }
    show(env.display, "Erase failed");
    blink_error(Result::kFlashFail);
}

// SD カードの GAME.BIN だけを Flash へ書き込み、結果を表示して LED を白に戻す。確認なしで実行する。
// 引数: env = 共有ハードウェア (表示装置とボタン)、m = 作業領域 (SD のマウントと書き込みバッファ)
// 戻り値: なし (結果は画面に 1.5 秒表示する。成功のときは LED が緑)
void write_game(Env &env, FlashMem &m) {
    led(0, 0, 255);
    show(env.display, "Writing...");
    Result r = Result::kNoCard;
    if (mount(m)) r = flash_store::write_from_sd(flash_store::kGame, m.fs, m.buf);

    const char *msg = "Done";
    switch (r) {
        case Result::kOk: led(0, 255, 0); break;
        case Result::kNoCard: msg = "No SD card"; break;
        case Result::kNoFile: msg = "GAME.BIN not found"; break;
        case Result::kBadFile: msg = "Invalid file"; break;
        case Result::kFlashFail: msg = "Write failed"; break;
    }
    show(env.display, msg);
    board::delay_ms(1500);
    led(32, 32, 32);
}

// FIRM.BIN を検証して退避したあと、内蔵 Flash を書き換えてリセットする (成功時は戻らない)。
// confirm_hold() で確定したときだけ実行する。失敗したときはエラーを表示して戻る。
// 引数: env = 共有ハードウェア (表示装置とボタン)、m = 作業領域 (SD のマウントと作業バッファ)
// 戻り値: なし (確定しなかったとき、または失敗したときだけ戻る)
void update_self(Env &env, FlashMem &m) {
    if (!confirm_hold(env, "Update firmware?")) return;
    led(0, 0, 255);
    show(env.display, "Verifying...");
    Result r = Result::kNoCard;
    std::uint32_t size = 0;
    if (mount(m)) r = self_update::stage_from_sd(m.fs, m.buf, size);
    if (r == Result::kOk) {
        show(env.display, "Updating firmware", "Do not power off");
        self_update::apply(size);
    }

    const char *msg = "No SD card";
    if (r == Result::kNoFile) msg = "FIRM.BIN not found";
    if (r == Result::kBadFile) msg = "Invalid file";
    if (r == Result::kFlashFail) msg = "Staging failed";
    show(env.display, msg);
    blink_error(r);
    led(32, 32, 32);
}

}  // namespace

// 宣言は modes.hpp。500ms の間、UP+DOWN の同時押しが続くかを見る。
bool backdoor_requested(Env &env) {
    const std::uint32_t start = board::millis();
    constexpr std::uint32_t kDebounceSettleMs = 40;  // ボタンの入力が確定する (Buttons::kDebounceMs = 20ms) まで判定を待つ時間
    constexpr std::uint32_t kBoth = io::kBtnUp | io::kBtnDown;
    while (board::millis() - start < kBackdoorHoldMs) {
        const std::uint32_t now = board::millis();
        env.buttons.update(now);
        if (now - start >= kDebounceSettleMs && (env.buttons.down() & kBoth) != kBoth) return false;
        board::delay_ms(5);
    }
    return true;
}

// 宣言は modes.hpp。書き込みの本体は write_mode_impl()。
void run_flash_write_mode() { write_mode_impl(); }

// 宣言は modes.hpp。UP/DOWN で項目を選び、メインのクリックで実行する。
[[noreturn]] void run_backdoor_mode(Env &env) {
    FlashMem *m = util::overlay_new<FlashMem>(0);
    led(32, 32, 32);  // 白: 裏モード
    unsigned selected = 0;
    draw_list(env.display, selected);
    while (true) {
        env.buttons.update(board::millis());
        if (env.buttons.long_pressed()) reset_into(ModeId::kMenu);

        const std::uint32_t p = env.buttons.pressed();
        if (p & (io::kBtnUp | io::kBtnDown)) {
            selected = (selected + (p & io::kBtnUp ? kItemCount - 1 : 1)) % kItemCount;
            draw_list(env.display, selected);
        }
        if (env.buttons.clicked() & io::kBtnMain) {
            if (selected == kEraseAll) {
                erase_all(env);
            } else if (selected == kWriteGame) {
                write_game(env, *m);
            } else {
                update_self(env, *m);
            }
            draw_list(env.display, selected);
        }
        board::delay_ms(5);
    }
}

}  // namespace app

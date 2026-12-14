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

struct FlashMem {
    std::uint8_t buf[flash_store::kChunkBytes];
    file_sys::SdBlockDevice dev;
    file_sys::Fat32 fs;
};

// SD_DET で挿入を検出してから呼ぶ。取り外しがあったら作業領域を初期化するだけで、カードは読まない
bool mount(FlashMem &m) {
    if (chips::sd_card::take_removed() || !chips::sd_card::card_present()) {
        m.fs.abandon();
        if (!chips::sd_card::card_present()) return false;
    } else {
        m.fs.unmount();
    }
    return m.dev.init() && m.fs.mount(m.dev) == file_sys::Error::kOk;
}

void led(std::uint8_t r, std::uint8_t g, std::uint8_t b) { chips::ws2812::set_color(r, g, b); }

void blink(std::uint8_t r, std::uint8_t g, std::uint8_t b, unsigned times, std::uint32_t on_ms, std::uint32_t off_ms) {
    for (unsigned i = 0; i < times; ++i) {
        led(r, g, b);
        board::delay_ms(on_ms);
        led(0, 0, 0);
        board::delay_ms(off_ms);
    }
}

// 赤の点滅回数で種別を示す (1=SD 異常、2=ファイル不正、3=書き込み / ベリファイ失敗)
void blink_error(Result r) {
    const unsigned n = r == Result::kNoCard ? 1 : r == Result::kBadFile ? 2 : 3;
    blink(255, 0, 0, n, 300, 300);
    board::delay_ms(1000);
}

// ---- 書き込みモード (フォント未書き込み) ----

// FONT.BIN は必須。GAME.BIN は無ければゲームなしにして続行する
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

enum Item : unsigned { kEraseAll, kWriteGame, kUpdateSelf, kItemCount };
constexpr const char *kItemNames[kItemCount] = {"全消去", "ゲームのみ書き込み", "本体FW更新"};

void draw_list(display::Display &d, unsigned selected) {
    d.clear();
    d.draw_text(0, 0, "裏モード");
    for (unsigned i = 0; i < kItemCount; ++i) {
        const int y = 16 + static_cast<int>(i) * 14;
        if (i == selected) d.draw_text(0, y, ">");
        d.draw_text(8, y, kItemNames[i]);
    }
    d.draw_text(0, 52, "長押し:戻る");
    d.flush();
}

void show(display::Display &d, const char *line1, const char *line2 = nullptr) {
    d.clear();
    d.draw_text(0, 12, line1);
    if (line2) d.draw_text(0, 28, line2);
    d.flush();
}

// メインを kEraseConfirmMs 押し続けたら true。UP/DOWN か時間切れで false
bool confirm_hold(Env &env, const char *line1) {
    show(env.display, line1, "メイン2秒で実行");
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

void erase_all(Env &env) {
    if (!confirm_hold(env, "全消去します")) return;
    led(0, 0, 255);
    show(env.display, "消去中...");
    if (chips::w25q16::erase_chip()) {
        show(env.display, "消去しました", "再起動します");
        led(0, 255, 0);
        board::delay_ms(1500);
        reset_into(ModeId::kMenu);  // フォントが無いので、次の起動は書き込みモードになる
    }
    show(env.display, "消去に失敗");
    blink_error(Result::kFlashFail);
}

void write_game(Env &env, FlashMem &m) {
    led(0, 0, 255);
    show(env.display, "書き込み中...");
    Result r = Result::kNoCard;
    if (mount(m)) r = flash_store::write_from_sd(flash_store::kGame, m.fs, m.buf);

    const char *msg = "完了";
    switch (r) {
        case Result::kOk: led(0, 255, 0); break;
        case Result::kNoCard: msg = "SDカードなし"; break;
        case Result::kNoFile: msg = "GAME.BINなし"; break;
        case Result::kBadFile: msg = "ファイル不正"; break;
        case Result::kFlashFail: msg = "書き込み失敗"; break;
    }
    show(env.display, msg);
    board::delay_ms(1500);
    led(32, 32, 32);
}

// FIRM.BIN を検証して退避したあと、内蔵 Flash を書き換えてリセットする (成功時は戻らない)
void update_self(Env &env, FlashMem &m) {
    if (!confirm_hold(env, "本体FW更新")) return;
    led(0, 0, 255);
    show(env.display, "検証・退避中...");
    Result r = Result::kNoCard;
    std::uint32_t size = 0;
    if (mount(m)) r = self_update::stage_from_sd(m.fs, m.buf, size);
    if (r == Result::kOk) {
        show(env.display, "書き換え中", "電源を切らない");
        self_update::apply(size);
    }

    const char *msg = "SDカードなし";
    if (r == Result::kNoFile) msg = "FIRM.BINなし";
    if (r == Result::kBadFile) msg = "ファイル不正";
    if (r == Result::kFlashFail) msg = "退避に失敗";
    show(env.display, msg);
    blink_error(r);
    led(32, 32, 32);
}

}  // namespace

bool backdoor_requested(Env &env) {
    const std::uint32_t start = board::millis();
    constexpr std::uint32_t kDebounceSettleMs = 40;
    constexpr std::uint32_t kBoth = io::kBtnUp | io::kBtnDown;
    while (board::millis() - start < kBackdoorHoldMs) {
        const std::uint32_t now = board::millis();
        env.buttons.update(now);
        if (now - start >= kDebounceSettleMs && (env.buttons.down() & kBoth) != kBoth) return false;
        board::delay_ms(5);
    }
    return true;
}

void run_flash_write_mode() { write_mode_impl(); }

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

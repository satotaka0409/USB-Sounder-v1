#include <cstdio>
#include <new>

#include "../board.hpp"
#include "../chips/sd_card.hpp"
#include "../file_sys/fat32.hpp"
#include "../file_sys/sd_block_device.hpp"
#include "../file_sys/track_list.hpp"
#include "../util/overlay.hpp"
#include "boot_request.hpp"
#include "modes.hpp"

namespace app {

namespace {

struct PlayerMem {
    std::uint8_t list_buf[file_sys::TrackList::kRecommendedBufferSize];
    file_sys::SdBlockDevice dev;
    file_sys::Fat32 fs;
    file_sys::TrackList list{list_buf, sizeof(list_buf)};
};
static_assert(sizeof(PlayerMem) <= util::kOverlayBytes, "PlayerMem が .arena に収まらない");

void show(display::Display &d, const char *line1, const char *line2 = nullptr) {
    d.clear();
    d.draw_text(0, 12, line1);
    if (line2) d.draw_text(0, 28, line2);
    d.flush();
}

void draw_track(display::Display &d, const file_sys::TrackList &list, std::size_t selected) {
    char head[24];
    std::snprintf(head, sizeof(head), "%u/%u%s", static_cast<unsigned>(selected + 1), static_cast<unsigned>(list.count()),
                  list.truncated() ? "+" : "");
    d.clear();
    d.draw_text(0, 0, head);
    d.draw_text(0, 16, list.path(selected));
    d.flush();
}

// 抜かれたら一覧と FAT の作業領域を捨てるだけで、カードには触らない
void on_removed(PlayerMem &m) {
    m.fs.abandon();
    m.list.clear();
}

// カードが入っていれば FAT 情報を読み、曲の一覧を作る。成功で true
bool load(PlayerMem &m) {
    if (!m.dev.init() || m.fs.mount(m.dev) != file_sys::Error::kOk) return false;
    if (m.list.scan(m.fs) != file_sys::Error::kOk) {
        m.fs.abandon();
        return false;
    }
    return true;
}

}  // namespace

[[noreturn]] void run_sd_player_mode(Env &env) {
    PlayerMem *m = new (util::overlay_base()) PlayerMem();
    bool loaded = false;
    std::size_t selected = 0;

    show(env.display, "SD PLAYER");
    while (true) {
        env.buttons.update(board::millis());
        if (env.buttons.long_pressed()) reset_into(ModeId::kMenu);

        // 抜かれたら (抜き差しの間に挿し直されても) 必ず捨てる
        if (chips::sd_card::take_removed() || !chips::sd_card::card_present()) {
            if (loaded || m->list.count() != 0) on_removed(*m);
            if (loaded) show(env.display, "SD PLAYER", "SDカードなし");
            loaded = false;
        }

        // プレイヤーモードに入った後で、カードが入っているのに未読込なら読み込む
        if (!loaded && chips::sd_card::card_present()) {
            show(env.display, "SD PLAYER", "読み込み中...");
            if (load(*m)) {
                loaded = true;
                selected = 0;
                if (m->list.count() == 0) {
                    show(env.display, "SD PLAYER", "曲がありません");
                } else {
                    draw_track(env.display, m->list, selected);
                }
            } else {
                show(env.display, "SD PLAYER", "読み込み失敗");
                board::delay_ms(1000);
            }
        } else if (!loaded && !chips::sd_card::card_present()) {
            static bool shown = false;
            if (!shown) {
                show(env.display, "SD PLAYER", "SDカードなし");
                shown = true;
            }
        }

        const std::size_t n = m->list.count();
        if (loaded && n != 0) {
            const std::uint32_t p = env.buttons.pressed();
            if (p & io::kBtnUp) {
                selected = (selected + n - 1) % n;
                draw_track(env.display, m->list, selected);
            } else if (p & io::kBtnDown) {
                selected = (selected + 1) % n;
                draw_track(env.display, m->list, selected);
            }
        }
        board::delay_ms(5);
    }
}

}  // namespace app

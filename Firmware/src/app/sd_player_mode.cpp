// SD プレイヤーモード (run_sd_player_mode) の実装。曲の一覧を作って選択画面を表示する (再生は未実装)。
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

// SD プレイヤーモードの作業領域。.arena の先頭に置く。
struct PlayerMem {
    std::uint8_t list_buf[file_sys::TrackList::kRecommendedBufferSize];  // 曲の一覧用のバッファ (8KB)
    file_sys::SdBlockDevice dev;
    file_sys::Fat32 fs;
    file_sys::TrackList list{list_buf, sizeof(list_buf)};
};
static_assert(sizeof(PlayerMem) <= util::kOverlayBytes, "PlayerMem が .arena に収まらない");

// 画面を消して、1 行目 (y=12) と 2 行目 (y=28) のメッセージを出す。
// 引数: d = 描画先の表示装置、line1 = 1 行目の文字列 (UTF-8、NULL 不可)、line2 = 2 行目の文字列 (NULL なら出さない)
// 戻り値: なし
void show(display::Display &d, const char *line1, const char *line2 = nullptr) {
    d.clear();
    d.draw_text(0, 12, line1);
    if (line2) d.draw_text(0, 28, line2);
    d.flush();
}

// 曲の選択画面を描く。1 行目に「番号/曲数」(バッファ不足で一部しか入っていないときは末尾に「+」)、
// 2 行目に選択中の曲のパスを出す。
// 引数: d = 描画先の表示装置、list = 曲の一覧 (空でないこと)、selected = 選択中の曲の番号 (0 始まり、count() 未満)
// 戻り値: なし
void draw_track(display::Display &d, const file_sys::TrackList &list, std::size_t selected) {
    char head[24];
    std::snprintf(head, sizeof(head), "%u/%u%s", static_cast<unsigned>(selected + 1), static_cast<unsigned>(list.count()),
                  list.truncated() ? "+" : "");
    d.clear();
    d.draw_text(0, 0, head);
    d.draw_text(0, 16, list.path(selected));
    d.flush();
}

// カードが入っていれば FAT 情報を読み、曲の一覧を作る。走査に失敗したときは FAT の作業領域を捨てる (abandon)。
// 引数: m = SD プレイヤーの作業領域 (一覧と FAT を作り直す)
// 戻り値: true = 一覧を作れた (曲が 0 件の場合も含む)、false = カード初期化・マウント・走査のいずれかに失敗
bool load(PlayerMem &m) {
    if (!m.dev.init() || m.fs.mount(m.dev) != file_sys::Error::kOk) return false;
    if (m.list.scan(m.fs) != file_sys::Error::kOk) {
        m.fs.abandon();
        return false;
    }
    return true;
}

}  // namespace

// 入口の宣言は modes.hpp。曲の一覧を作り、UP/DOWN で曲を選ぶ (再生は未実装)。
[[noreturn]] void run_sd_player_mode(Env &env) {
    // .arena の先頭に作業領域を置く (placement new)
    PlayerMem *m = new (util::overlay_base()) PlayerMem();
    bool loaded = false;
    std::size_t selected = 0;

    show(env.display, "SD PLAYER");
    while (true) {
        env.buttons.update(board::millis());
        if (env.buttons.long_pressed()) reset_into(ModeId::kMenu);

        // 実行中にカードを抜いたら (抜き差しの間に挿し直されても) モード選択へ戻る。
        // 一覧と FAT の作業領域はリセットで捨てるので、カードには触らない
        if (chips::sd_card::take_removed() || !chips::sd_card::card_present()) reset_into(ModeId::kMenu);

        // 入った直後で未読込なら読み込む
        if (!loaded) {
            show(env.display, "SD PLAYER", "Loading...");
            if (load(*m)) {
                loaded = true;
                selected = 0;
                if (m->list.count() == 0) {
                    show(env.display, "SD PLAYER", "No tracks");
                } else {
                    draw_track(env.display, m->list, selected);
                }
            } else {
                // 1 秒待ってから、次の周回で読み込みをやり直す
                show(env.display, "SD PLAYER", "Load failed");
                board::delay_ms(1000);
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

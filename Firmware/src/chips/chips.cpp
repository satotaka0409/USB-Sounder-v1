// 全チップ初期化 (chips::init_all) の実装。起動順序は ±9V アナログ電源の投入タイミングに依存する。
#include "chips.hpp"

#include "../board.hpp"
#include "../flash_store/settings_log.hpp"
#include "../io/ch32v307.hpp"
#include "../io/sd_detect.hpp"
#include "../sound/sound.hpp"
#include "ssd1306.hpp"

namespace chips {

// 全チップを初期化する (宣言は chips.hpp)。順序は、GPIO (±9V の EN は Low) → LED 消灯 →
// MCP4651 (音量 0) と TAC5212 → SPI Flash (設定ログ) → 100ms → ±9V EN →
// 100ms で前回音量 → 表示 → SD。
Result init_all() {
    Result r;
    io::ch32v307::init();
    r.mcu = true;
    ws2812::init();  // データ線のノイズで点灯しないよう早めに消灯を明示する
    r.led = true;
    r.mcp4651 = mcp4651::init();  // 音量 0 (ミュート) で起動する
    r.tac5212 = tac5212::init(&r.tac5212_status);
    r.w25q16 = w25q16::init(&r.flash_id);
    flash_store::attach_settings(r.w25q16);
    // 音量 0 にできたときだけ ±9V を上げる。失敗時は POR のミッドスケールのままなので起動しない
    if (r.mcp4651) {
        board::delay_ms(sound::kAnalogEnableDelayMs);
        io::ch32v307::set_pwr_en(true);
        r.mcp4651 = mcp4651::ramp_volume(sound::volume_step(sound::saved_volume()), sound::kVolumeRampMs);
    }
    r.ssd1306 = ssd1306::init();
    r.sd = sd_card::init();  // 初期化後に SPI を高速化するため Flash の後に行う
    io::sd_detect::init();   // 以後の抜き差しは割り込みで受ける
    return r;
}

}  // namespace chips

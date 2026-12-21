// 基板上の全チップ (MCP4651 / TAC5212 / SSD1306 / W25Q16 / WS2812 / SD カード) をまとめて初期化する。
#pragma once

#include "mcp4651.hpp"
#include "sd_card.hpp"
#include "tac5212.hpp"
#include "w25q16.hpp"
#include "ws2812.hpp"

namespace chips {

// 全チップの初期化結果。true = 初期化成功。
struct Result {
    bool mcu = false;      // MCU の周辺初期化 (init_all() 内で常に true になる)
    bool led = false;      // WS2812 の消灯送信 (init_all() 内で常に true になる)
    bool mcp4651 = false;  // 音量 0 の確認と、前回音量へのランプまで成功したか
    bool tac5212 = false;
    bool ssd1306 = false;
    bool w25q16 = false;
    tac5212::Status tac5212_status;  // TAC5212 のパワーアップ後ステータス
    w25q16::JedecId flash_id;        // Flash から読み出した JEDEC ID
    sd_card::Result sd;              // SD カードの初期化結果 (未挿入は type=kNone)

    // 必須チップがすべて初期化できたかを返す。
    // SD カードは未挿入でも正常なので、全体の判定には含めない。
    // 引数: なし
    // 戻り値: true = MCU・LED・MCP4651・TAC5212・SSD1306・W25Q16 がすべて成功、false = いずれかが失敗
    bool all_ok() const { return mcu && led && mcp4651 && tac5212 && ssd1306 && w25q16; }
};

// 全チップを初期化する。チップごとの失敗は Result に記録し、残りの初期化は続行する。
// 順序: MCU → LED (消灯) → MCP4651 (ミュート) → TAC5212 → SPI Flash →
// 100ms → ±9V EN → 100ms で前回音量 → OLED → SD カード
// 引数: なし
// 戻り値: チップごとの初期化結果 (Result)
Result init_all();

}  // namespace chips

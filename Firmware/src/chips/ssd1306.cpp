// SSD1306 / SSD1309 の I2C 制御の実装 (公開関数の説明は ssd1306.hpp)。
#include "ssd1306.hpp"

#include <cstddef>

namespace chips::ssd1306 {
namespace {

constexpr std::size_t kChunk = 16;  // 1 回の転送で送るデータ数

// コマンド列を 1 回の I2C 転送で送る (先頭にコマンド用コントロールバイトを付ける)
// 引数: cmds = コマンド列 (NULL 不可)、len = コマンド列のバイト数 (最大 31)
// 戻り値: true = 送信成功、false = len が大きすぎる、または I2C 転送に失敗
bool commands(const std::uint8_t *cmds, std::size_t len) {
    std::uint8_t buf[32];
    if (len + 1 > sizeof buf) return false;
    buf[0] = kCtrlCommand;
    for (std::size_t i = 0; i < len; ++i) buf[i + 1] = cmds[i];
    return io::i2c_write(kBus, kI2cAddr, buf, len + 1);
}

// ページアドレッシングで、書き込み先を指定ページの先頭列にする
// 引数: page = ページ番号 (0〜kPages-1。範囲チェックは呼び出し側で行う)
// 戻り値: true = 送信成功、false = I2C 転送に失敗
bool set_page_position(unsigned page) {
    const std::uint8_t cmds[] = {static_cast<std::uint8_t>(kSetPageStart + page), kSetColLow,
                                 kSetColHigh};
    return commands(cmds, sizeof cmds);
}

}  // namespace

// 範囲外のページは書かずに失敗を返す。1 ページ分 (128 バイト) を kChunk バイトずつに分けて転送する
bool write_page(unsigned page, const std::uint8_t *data) {
    if (page >= kPages || !set_page_position(page)) return false;
    std::uint8_t buf[kChunk + 1];
    buf[0] = kCtrlData;
    for (unsigned x = 0; x < kWidth; x += kChunk) {
        for (std::size_t i = 0; i < kChunk; ++i) buf[i + 1] = data[x + i];
        if (!io::i2c_write(kBus, kI2cAddr, buf, sizeof buf)) return false;
    }
    return true;
}

// 全ページに 0 を書く
bool clear() {
    static const std::uint8_t kBlank[kWidth] = {};
    for (unsigned page = 0; page < kPages; ++page) {
        if (!write_page(page, kBlank)) return false;
    }
    return true;
}

bool scroll(ScrollDirection dir, unsigned start_page, unsigned end_page, ScrollSpeed speed) {
    if (start_page > end_page || end_page >= kPages) return false;
    // 動作中は設定を変更できないため、一度スクロールを止める
    if (!stop_scroll()) return false;
    const std::uint8_t cmds[] = {
        static_cast<std::uint8_t>(dir), 0x00,
        static_cast<std::uint8_t>(start_page),
        static_cast<std::uint8_t>(speed),
        static_cast<std::uint8_t>(end_page),
        0x00, 0xFF,  // 水平スクロール用のダミーバイト (0x00 と 0xFF)
        kActivateScroll,
    };
    return commands(cmds, sizeof cmds);
}

bool scroll_left(unsigned start_page, unsigned end_page, ScrollSpeed speed) {
    return scroll(ScrollDirection::kLeft, start_page, end_page, speed);
}

bool scroll_right(unsigned start_page, unsigned end_page, ScrollSpeed speed) {
    return scroll(ScrollDirection::kRight, start_page, end_page, speed);
}

bool stop_scroll() {
    const std::uint8_t cmd[] = {kDeactivateScroll};
    return commands(cmd, sizeof cmd);
}

bool init(Driver driver) {
    io::i2c_init(kBus);

    const bool is1309 = driver == Driver::kSsd1309;
    std::uint8_t cmds[32];
    std::size_t n = 0;
    auto add = [&](std::uint8_t c) { cmds[n++] = c; };

    // SSD1309 はコマンドロックを解除してから設定する
    if (is1309) {
        add(kSetCommandLock);
        add(kUnlockCommands);
    }
    add(kDisplayOff);
    add(kSetClockDiv);
    add(kClockDivDefault);
    add(kSetMultiplex);
    add(kMultiplex64);
    add(kSetDisplayOffset);
    add(0x00);
    add(kSetStartLine);
    // 内蔵チャージポンプは SSD1306 のみ
    if (!is1309) {
        add(kChargePump);
        add(kChargePumpEnable);
    }
    add(kSetMemoryMode);
    add(kMemoryModePage);
    add(kSegRemapReverse);
    add(kComScanReverse);
    add(kSetComPins);
    add(kComPinsAltNoRemap);
    add(kSetContrast);
    add(kContrastDefault);
    add(kSetPrecharge);
    add(kPrechargeDefault);
    add(kSetVcomh);
    add(is1309 ? kVcomhSsd1309 : kVcomhDefault);
    add(kResumeFromRam);
    add(kNormalDisplay);
    if (!commands(cmds, n)) return false;

    if (!clear()) return false;
    const std::uint8_t on[] = {kDisplayOn};
    return commands(on, sizeof on);
}

}  // namespace chips::ssd1306

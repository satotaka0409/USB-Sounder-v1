// Display のフレームバッファ描画と画面転送 (宣言は display.hpp。文字・階調の描画は print_string.cpp)。
#include "display.hpp"

namespace display {

bool Display::init(chips::ssd1306::Driver driver) {
    clear();
    return chips::ssd1306::init(driver);
}

void Display::clear() {
    for (auto &page : buf_) {
        for (auto &col : page) col = 0;
    }
}

void Display::set_pixel(int x, int y, bool on) {
    if (x < 0 || y < 0 || x >= static_cast<int>(kWidth) || y >= static_cast<int>(kHeight)) return;
    const std::uint8_t mask = static_cast<std::uint8_t>(1u << (y % 8));
    std::uint8_t &cell = buf_[y / 8][x];
    if (on) {
        cell |= mask;
    } else {
        cell &= static_cast<std::uint8_t>(~mask);
    }
}

void Display::draw_hline(int x, int y, int width, bool on) {
    for (int i = 0; i < width; ++i) set_pixel(x + i, y, on);
}

void Display::draw_vline(int x, int y, int height, bool on) {
    for (int i = 0; i < height; ++i) set_pixel(x, y + i, on);
}

void Display::draw_rect(int x, int y, int width, int height, bool on) {
    if (width <= 0 || height <= 0) return;
    draw_hline(x, y, width, on);
    draw_hline(x, y + height - 1, width, on);
    draw_vline(x, y, height, on);
    draw_vline(x + width - 1, y, height, on);
}

void Display::fill_rect(int x, int y, int width, int height, bool on) {
    for (int i = 0; i < height; ++i) draw_hline(x, y + i, width, on);
}

void Display::draw_bar(int x, int y, int width, int height, unsigned value, unsigned max) {
    if (max == 0 || width <= 0 || height <= 0) return;
    if (value > max) value = max;
    const int filled = static_cast<int>(static_cast<std::uint32_t>(width) * value / max);
    // 枠を描いてから、内側を塗り直す (value が小さくなったときに前回の表示を消す)
    draw_rect(x, y, width, height);
    fill_rect(x, y, filled, height, true);
    fill_rect(x + filled, y + 1, width - filled - 1, height - 2, false);
}

bool Display::flush() {
    for (unsigned page = 0; page < chips::ssd1306::kPages; ++page) {
        if (!chips::ssd1306::write_page(page, buf_[page])) return false;
    }
    return true;
}

bool Display::clear_screen() {
    clear();
    return chips::ssd1306::stop_scroll() && flush();
}

bool Display::scroll_left(unsigned start_page, unsigned end_page) {
    return chips::ssd1306::scroll_left(start_page, end_page);
}

bool Display::scroll_right(unsigned start_page, unsigned end_page) {
    return chips::ssd1306::scroll_right(start_page, end_page);
}

bool Display::stop_scroll() {
    return chips::ssd1306::stop_scroll() && flush();
}

}  // namespace display

// 文字列 1 行ぶんのビットマップ (ScrollText)。宣言は scroll_text.hpp。
#include "scroll_text.hpp"

#include "font.hpp"

namespace display {

bool ScrollText::set(const char *utf8) {
    for (auto &c : cols_) c = 0;
    width_ = 0;
    if (utf8 == nullptr) return true;
    while (*utf8 != '\0') {
        std::uint32_t cp;
        const char *next = font::next_codepoint(utf8, &cp);
        font::Glyph g;
        if (!font::read_glyph(cp, &g)) {
            for (auto &c : cols_) c = 0;
            width_ = 0;
            return false;
        }
        if (width_ + g.width > kMaxWidth) break;
        for (unsigned col = 0; col < g.width; ++col) {
            std::uint16_t bits = 0;
            for (unsigned row = 0; row < font::kHeight; ++row) {
                if (g.rows[row] & (0x8000u >> col)) bits |= static_cast<std::uint16_t>(1u << row);
            }
            cols_[width_ + col] = bits;
        }
        width_ += g.width;
        utf8 = next;
    }
    return true;
}

void ScrollText::draw(Display &display, int x, int y, std::uint8_t brightness, unsigned offset,
                      unsigned view_width) const {
    if (width_ == 0) return;
    const bool scrolls = width_ > view_width;
    const unsigned span = scrolls ? cycle() : width_;
    const unsigned start = scrolls ? offset % span : 0;
    const unsigned cols = scrolls ? view_width : width_;
    for (unsigned c = 0; c < cols; ++c) {
        const unsigned src = (start + c) % span;
        if (src >= width_) continue;  // 巡回の空き
        const std::uint16_t bits = cols_[src];
        for (unsigned row = 0; row < font::kHeight; ++row) {
            if (bits & (1u << row)) {
                display.plot_gray(x + static_cast<int>(c), y + static_cast<int>(row), brightness);
            }
        }
    }
}

}  // namespace display

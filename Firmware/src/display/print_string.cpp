// Display の輝度つき描画 (plot_gray) と文字列描画 (print_string / draw_text / text_width)。宣言は display.hpp。
#include "display.hpp"
#include "font.hpp"

namespace display {
namespace {

// 4x4 ordered dither (Bayer)。輝度を面積階調にするための閾値
constexpr std::uint8_t kBayer4[4][4] = {
    {0, 8, 2, 10},
    {12, 4, 14, 6},
    {3, 11, 1, 9},
    {15, 7, 13, 5},
};

}  // namespace

void Display::plot_gray(int x, int y, std::uint8_t brightness) {
    if (brightness == 0) {
        set_pixel(x, y, false);
        return;
    }
    // 1〜255 を 16 段階にする (255 で全点灯、1 でごくまばら)
    const unsigned level = (static_cast<unsigned>(brightness) * 16 + 255) / 256;
    if (level > kBayer4[y & 3][x & 3]) set_pixel(x, y, true);
}

void Display::print_string(int x, int y, std::uint8_t brightness, const char *utf8) {
    if (utf8 == nullptr) return;
    while (*utf8 != '\0') {
        std::uint32_t cp;
        utf8 = font::next_codepoint(utf8, &cp);
        font::Glyph g;
        if (!font::read_glyph(cp, &g)) return;
        for (unsigned row = 0; row < font::kHeight; ++row) {
            for (unsigned col = 0; col < g.width; ++col) {
                if (g.rows[row] & (0x8000u >> col)) {
                    plot_gray(x + static_cast<int>(col), y + static_cast<int>(row), brightness);
                }
            }
        }
        x += g.width;
    }
}

void Display::draw_text(int x, int y, const char *utf8) { print_string(x, y, 255, utf8); }

unsigned Display::text_width(const char *utf8) const {
    unsigned width = 0;
    while (utf8 != nullptr && *utf8 != '\0') {
        std::uint32_t cp;
        utf8 = font::next_codepoint(utf8, &cp);
        font::Glyph g;
        if (!font::read_glyph(cp, &g)) return 0;
        width += g.width;
    }
    return width;
}

}  // namespace display

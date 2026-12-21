#pragma once

#include <cstdint>

#include "display.hpp"

// スクロール表示用の 1 行ぶんのビットマップ (RAM)。文字列を先に描いておき、
// 以降は Flash を読まずに、画面幅の窓だけを任意の位置から表示できる。
// 最大で全角 30 文字 (360 ピクセル幅)。
namespace display {

// 1 行ぶんの文字列のビットマップを持ち、画面幅の窓を切り出して Display に描くクラス。
class ScrollText {
public:
    static constexpr unsigned kMaxWidth = 30 * 12;  // 全角 30 文字
    static constexpr unsigned kGap = 24;            // 巡回表示で、末尾と先頭の間に空ける幅

    // 文字列 (UTF-8) を RAM に描く。kMaxWidth を超える分は切り捨てる。
    // フォントが読めないときは false (幅 0)。空文字列は true。
    // 引数: utf8 = 文字列 (NUL 終端。NULL は空文字列として扱う)
    // 戻り値: true = 成功、false = フォントが読めない
    bool set(const char *utf8);

    // 描いた文字列の幅 (ピクセル)
    // 引数: なし
    // 戻り値: 幅 (ピクセル。set() 前や失敗後は 0)
    unsigned width() const { return width_; }

    // 窓 (view_width 列) を (x, y) に描く。brightness は Display::print_string() と同じ。
    // 文字列が窓に収まらないときは offset (ピクセル) から表示し、末尾の後に kGap の空きを
    // 置いて先頭へ巡回する。offset を 1 ずつ増やせばスクロールになる。収まるときは offset を無視する。
    // 引数: display = 描画先、x, y = 窓の左上の座標 (ピクセル)、brightness = 輝度 (0〜255)、
    //       offset = 表示を始める列 (ピクセル。cycle() で一周)、view_width = 窓の幅 (ピクセル、既定は画面幅)
    // 戻り値: なし
    void draw(Display &display, int x, int y, std::uint8_t brightness, unsigned offset,
              unsigned view_width = kWidth) const;

    // 巡回 1 周ぶんの長さ (offset をこの値で割った余りで同じ表示になる)
    // 引数: なし
    // 戻り値: 長さ (ピクセル。width() + kGap)
    unsigned cycle() const { return width_ + kGap; }

private:
    // 1 列 12 ビット (bit0 が最上行)
    std::uint16_t cols_[kMaxWidth] = {};
    unsigned width_ = 0;  // 描いた文字列の幅 (ピクセル)
};

}  // namespace display

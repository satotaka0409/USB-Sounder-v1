#pragma once

#include <cstdint>

#include "../chips/ssd1306.hpp"

// 表示装置の抽象化。OLED ドライバ (chips::ssd1306) の上位層で、
// フレームバッファに描画してから flush() で画面へ転送する。
namespace display {

constexpr unsigned kWidth = chips::ssd1306::kWidth;    // 画面の幅 (ピクセル)
constexpr unsigned kHeight = chips::ssd1306::kHeight;  // 画面の高さ (ピクセル)

// フレームバッファを持つ表示装置。描画関数はすべてフレームバッファだけを書き換え、flush() で画面へ転送する。
// 座標は左上が (0, 0)、x は右向き、y は下向き (ピクセル単位)。
class Display {
public:
    // OLED を初期化する。搭載品 (SSD1306 / SSD1309) を指定する。フレームバッファも消去する。
    // 引数: driver = 搭載している表示 IC (既定は SSD1306)
    // 戻り値: true = 成功、false = 失敗
    bool init(chips::ssd1306::Driver driver = chips::ssd1306::Driver::kSsd1306);

    // --- フレームバッファの描画 (flush() するまで画面には反映されない) ---

    // フレームバッファを消去する (画面は flush() で消える)
    // 引数: なし
    // 戻り値: なし
    void clear();

    // 点を描く。on=false で消す。範囲外は無視する
    // 引数: x, y = 座標 (ピクセル)、on = true で点灯、false で消灯
    // 戻り値: なし
    void set_pixel(int x, int y, bool on = true);

    // 水平線を描く。範囲外の点は無視する。
    // 引数: x, y = 左端の座標 (ピクセル)、width = 長さ (ピクセル。0 以下なら何も描かない)、on = 点灯 / 消灯
    // 戻り値: なし
    void draw_hline(int x, int y, int width, bool on = true);

    // 垂直線を描く。範囲外の点は無視する。
    // 引数: x, y = 上端の座標 (ピクセル)、height = 長さ (ピクセル。0 以下なら何も描かない)、on = 点灯 / 消灯
    // 戻り値: なし
    void draw_vline(int x, int y, int height, bool on = true);

    // 矩形の枠を描く。
    // 引数: x, y = 左上の座標 (ピクセル)、width, height = 大きさ (ピクセル。0 以下なら何も描かない)、on = 点灯 / 消灯
    // 戻り値: なし
    void draw_rect(int x, int y, int width, int height, bool on = true);

    // 矩形を塗りつぶす。範囲外の点は無視する。
    // 引数: x, y = 左上の座標 (ピクセル)、width, height = 大きさ (ピクセル。0 以下なら何も描かない)、on = 点灯 / 消灯
    // 戻り値: なし
    void fill_rect(int x, int y, int width, int height, bool on = true);

    // レベルメーター用の横棒。value は 0〜max で、左から value/max の長さを塗る。
    // 外枠を描き、内側は塗った部分を点灯、残りを消灯にする (前回の表示を上書きできる)。
    // 引数: x, y = 左上の座標 (ピクセル)、width, height = 枠を含む大きさ (ピクセル)、
    //       value = 現在値 (max を超える分は max にする)、max = 最大値 (0 のときは何も描かない)
    // 戻り値: なし
    void draw_bar(int x, int y, int width, int height, unsigned value, unsigned max);

    // 点を輝度つきで描く。0 は消す、255 は点灯、間は面積階調 (座標で決まる固定パターン)。
    // 階調で点灯にならない点は変更しない (消さない)。
    // 引数: x, y = 座標 (ピクセル)、brightness = 輝度 (0〜255)
    // 戻り値: なし
    void plot_gray(int x, int y, std::uint8_t brightness);

    // 文字列 (UTF-8) を描く。x, y は左上で、1 文字は高さ 12 (半角 6 幅、全角 12 幅)。
    // brightness: 0 = 文字の部分を消す、255 = 全点灯、1〜254 = 面積階調 (SSD1306 は単色のため、
    // ドットの間引きで明るさを表す)。フォントは外付け Flash から読む。フォントが無ければ何も描かない
    // 引数: x, y = 左上の座標 (ピクセル)、brightness = 輝度 (0〜255)、
    //       utf8 = 文字列 (NUL 終端。NULL なら何も描かない)
    // 戻り値: なし
    void print_string(int x, int y, std::uint8_t brightness, const char *utf8);

    // 全点灯の print_string()
    // 引数: x, y = 左上の座標 (ピクセル)、utf8 = 文字列 (NUL 終端。NULL なら何も描かない)
    // 戻り値: なし
    void draw_text(int x, int y, const char *utf8);

    // 文字列の表示幅 (ピクセル)。フォントが無ければ 0
    // 引数: utf8 = 文字列 (NUL 終端。NULL なら 0)
    // 戻り値: 表示幅 (ピクセル)
    unsigned text_width(const char *utf8) const;

    // フレームバッファを画面へ転送する。失敗時は false
    // 引数: なし
    // 戻り値: true = 成功、false = 転送に失敗
    bool flush();

    // --- 画面全体の操作 ---

    // フレームバッファと画面の両方を消す。スクロールも停止する
    // 引数: なし
    // 戻り値: true = 成功、false = 失敗
    bool clear_screen();

    // ハードウェアスクロール (MCU の負荷なし)。指定ページ範囲 (8 行単位) を左へ流す
    // 引数: start_page, end_page = スクロールするページの範囲 (0〜chips::ssd1306::kPages - 1)
    // 戻り値: true = 成功、false = 失敗
    bool scroll_left(unsigned start_page = 0, unsigned end_page = chips::ssd1306::kPages - 1);

    // ハードウェアスクロール (MCU の負荷なし)。指定ページ範囲 (8 行単位) を右へ流す
    // 引数: start_page, end_page = スクロールするページの範囲 (0〜chips::ssd1306::kPages - 1)
    // 戻り値: true = 成功、false = 失敗
    bool scroll_right(unsigned start_page = 0, unsigned end_page = chips::ssd1306::kPages - 1);

    // スクロールを停止して、フレームバッファの内容を再描画する
    // 引数: なし
    // 戻り値: true = 成功、false = 失敗
    bool stop_scroll();

private:
    // 1 ページ (8 行) ごとに 128 列。bit0 が上、bit7 が下
    std::uint8_t buf_[chips::ssd1306::kPages][kWidth] = {};
};

}  // namespace display

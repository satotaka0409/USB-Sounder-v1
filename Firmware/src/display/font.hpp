#pragma once

#include <cstdint>

// 外付け SPI Flash のフォント領域 (JFドット東雲ゴシック12、構造は .cursor/rules/外付けFlash.mdc) から
// グリフを読む。フォント領域のヘッダが無い (未書き込み) ときはすべて失敗する。
namespace display::font {

constexpr unsigned kHeight = 12;      // グリフの高さ (ピクセル)
constexpr unsigned kHalfWidth = 6;    // 半角の幅 (ピクセル)
constexpr unsigned kFullWidth = 12;   // 全角の幅 (ピクセル)

// 1 文字ぶんのビットマップ。
struct Glyph {
    std::uint8_t width = 0;                // 6 (半角) または 12 (全角)
    std::uint16_t rows[kHeight] = {};      // 上の行から。bit15 が左端
};

// UTF-8 の先頭から 1 文字を取り出し、*cp に Unicode を入れて進めた位置を返す。
// 不正なバイト列と BMP 外の文字は '?' (U+003F) にする。先頭バイトが不正・4 バイト文字のときは 1 バイト進める。
// 2〜3 バイト文字が途中で終わっているときは、読めた分だけ進める (終端の NUL は消費しない)。
// 引数: utf8 = 文字列の読み取り位置 (NUL 終端の文字列の途中、NULL 不可)、cp = 出力 (Unicode のコードポイント)
// 戻り値: 次の文字の位置 (utf8 より 1 バイト以上進む。NUL を指しているときは 1 バイト進むので呼び出さないこと)
const char *next_codepoint(const char *utf8, std::uint32_t *cp);

// cp のグリフを読む。収録外の文字は半角の '?' にする。フォントが読めなければ false。
// 引数: cp = Unicode のコードポイント、glyph = 出力 (成功したときだけ書く)
// 戻り値: true = 成功、false = フォント領域が未書き込み (ヘッダ不正)
bool read_glyph(std::uint32_t cp, Glyph *glyph);

}  // namespace display::font

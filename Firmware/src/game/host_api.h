#ifndef GAME_HOST_API_H
#define GAME_HOST_API_H

/* ゲーム (RAM に読み込んで実行するプログラム) と本体の間の ABI。
   ゲーム側のビルドからも include できるよう C で書く (-ffreestanding、libc なし)。
   ゲームのエントリは game_main(const GameHostApi *) で、ゲームが終わると戻る (ゲーム選択へ)。
   ゲーム中の 3 ボタン 4 秒押し続けは、本体が割り込みで処理してリセットする (game_main には戻らない)。 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GAME_HOST_API_VERSION 2 /* 2: tone_ex() を追加 (末尾。version 1 のゲームはそのまま動く) */

#define GAME_SCREEN_WIDTH 128
#define GAME_SCREEN_HEIGHT 64

/* tone_ex() の波形 */
#define GAME_WAVE_SINE 0     /* 正弦波 */
#define GAME_WAVE_SQUARE 1   /* 矩形波 (デューティー 50%) */
#define GAME_WAVE_SAWTOOTH 2 /* のこぎり波 */

/* tone_ex() の音量の最大 (0〜100) */
#define GAME_TONE_MAX_VOLUME 100

/* buttons() の戻り値のビット (押している間 1) */
#define GAME_BTN_UP 0x01
#define GAME_BTN_DOWN 0x02
#define GAME_BTN_MAIN 0x04

typedef struct GameHostApi {
    uint32_t version; /* GAME_HOST_API_VERSION */
    uint32_t size;    /* この構造体のサイズ (将来の拡張で増える) */

    /* 描画: フレームバッファへ描き、present() で画面へ転送する。座標は左上が (0, 0) のピクセル
       (GAME_SCREEN_WIDTH x GAME_SCREEN_HEIGHT)。範囲外は無視される。on は 0 で消灯、0 以外で点灯 */

    /* フレームバッファを消す。引数: なし、戻り値: なし */
    void (*clear)(void);
    /* 点を描く。引数: x, y = 座標、on = 点灯 / 消灯、戻り値: なし */
    void (*set_pixel)(int x, int y, int on);
    /* 矩形を塗りつぶす。引数: x, y = 左上の座標、w, h = 大きさ (ピクセル)、on = 点灯 / 消灯、戻り値: なし */
    void (*fill_rect)(int x, int y, int w, int h, int on);
    /* 文字列を描く。1 文字は高さ 12 (半角 6 幅、全角 12 幅)。
       引数: x, y = 左上の座標、utf8 = NUL 終端の UTF-8、戻り値: なし */
    void (*draw_text)(int x, int y, const char *utf8);
    /* フレームバッファを画面へ転送する。引数: なし、戻り値: なし */
    void (*present)(void);

    /* 入力・時間 */

    /* ボタンの状態。引数: なし、戻り値: GAME_BTN_* のビット和 */
    uint32_t (*buttons)(void);
    /* 経過時間。引数: なし、戻り値: ミリ秒 (32 ビット。約 49.7 日で 0 に戻る) */
    uint32_t (*millis)(void);
    /* 待つ (待つ間もボタンを読む)。引数: ms = 待つ時間 (ミリ秒)、戻り値: なし */
    void (*delay_ms)(uint32_t ms);
    /* 疑似乱数。引数: なし、戻り値: 32 ビットの乱数 */
    uint32_t (*random)(void);

    /* 効果音: ch (0〜2) の矩形波を既定の音量で freq_hz、ms ミリ秒鳴らす。freq_hz = 0 でその声を止める。
       引数: ch = 声の番号、freq_hz = 周波数 (Hz)、ms = 鳴らす時間 (ミリ秒)、戻り値: なし */
    void (*tone)(int ch, uint32_t freq_hz, uint32_t ms);

    /* 常に 0 を返す (ボタンを読むだけ)。本体からゲームへの終了要求は無い。API 表の並びを変えないために残してある。
       引数: なし、戻り値: 0 */
    int (*should_exit)(void);

    /* ここから version 2。size が offsetof(GameHostApi, tone_ex) + sizeof(void *) 以上のときだけ使える */

    /* 効果音 (波形・音量つき): ch (0〜2) を wave (GAME_WAVE_*) の波形、freq_hz、volume (0〜100、声ごとの相対音量)
       で ms ミリ秒鳴らす。3 声は同時に鳴り、モノラルで出る。鳴っている声に呼ぶと置き換わる。
       freq_hz / volume / ms のどれかが 0 ならその声を止める。
       引数: ch = 声の番号、wave = GAME_WAVE_*、freq_hz = 周波数 (Hz)、volume = 0〜GAME_TONE_MAX_VOLUME、
       ms = 鳴らす時間 (ミリ秒)、戻り値: なし */
    void (*tone_ex)(int ch, int wave, uint32_t freq_hz, int volume, uint32_t ms);
} GameHostApi;

typedef int (*GameEntryFn)(const GameHostApi *api);

#ifdef __cplusplus
}
#endif

#endif /* GAME_HOST_API_H */

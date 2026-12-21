// ゲームへ渡す API (GameHostApi) の実装と、本体の資源との結線。宣言は game_host.hpp、ABI は host_api.h。
#include "game_host.hpp"

#include "../board.hpp"

namespace game {

namespace {

HostContext g_ctx{};                // bind_host() で結線した本体の資源
bool g_exit = false;                // メインボタンの長押しによる終了要求 (poll() が立てる)
std::uint32_t g_rand = 2463534242u;  // xorshift32 の状態 (bind_host() で時刻を混ぜる)

// ボタンを更新し、メインの長押しを終了要求として覚える。
// 引数: なし
// 戻り値: なし
void poll() {
    g_ctx.buttons->update(board::millis());
    if (g_ctx.buttons->long_pressed()) g_exit = true;
}

// API clear: フレームバッファを消す。
// 引数: なし
// 戻り値: なし
void api_clear() { g_ctx.display->clear(); }

// API set_pixel: 点を描く。範囲外は無視される。
// 引数: x, y = 座標 (ピクセル)、on = 0 以外で点灯、0 で消灯
// 戻り値: なし
void api_set_pixel(int x, int y, int on) { g_ctx.display->set_pixel(x, y, on != 0); }

// API fill_rect: 矩形を塗りつぶす。
// 引数: x, y = 左上の座標 (ピクセル)、w, h = 大きさ (ピクセル)、on = 0 以外で点灯、0 で消灯
// 戻り値: なし
void api_fill_rect(int x, int y, int w, int h, int on) { g_ctx.display->fill_rect(x, y, w, h, on != 0); }

// API draw_text: 文字列 (UTF-8) を全点灯で描く。フォントが無ければ何も描かない。
// 引数: x, y = 左上の座標 (ピクセル)、s = NUL 終端の UTF-8 文字列
// 戻り値: なし
void api_draw_text(int x, int y, const char *s) { g_ctx.display->draw_text(x, y, s); }

// API present: フレームバッファを画面へ転送し、ボタンを更新する。転送の成否は見ない。
// 引数: なし
// 戻り値: なし
void api_present() {
    g_ctx.display->flush();
    poll();
}

// API buttons: ボタンを更新して、押されているボタンを返す。
// 引数: なし
// 戻り値: GAME_BTN_* のビット和 (押している間 1)
std::uint32_t api_buttons() {
    poll();
    return g_ctx.buttons->down();
}

// API millis: Board::init() からの経過時間を返す。
// 引数: なし
// 戻り値: 経過時間 (ミリ秒、board::millis() の値。約 49.7 日で 0 に戻る)
std::uint32_t api_millis() { return board::millis(); }

// API delay_ms: ms ミリ秒待つ。待つ間もボタンを更新し、終了要求が立ったら途中で戻る。
// 引数: ms = 待つ時間 (ミリ秒。0 でもボタンは 1 回更新する)
// 戻り値: なし
void api_delay_ms(std::uint32_t ms) {
    const std::uint32_t start = board::millis();
    do {
        poll();
    } while (!g_exit && board::millis() - start < ms);
}

// API random: 疑似乱数 (xorshift32) を返す。
// 引数: なし
// 戻り値: 32 ビットの乱数
std::uint32_t api_random() {
    g_rand ^= g_rand << 13;  // xorshift32
    g_rand ^= g_rand >> 17;
    g_rand ^= g_rand << 5;
    return g_rand;
}

// API tone: 矩形波・既定の音量で効果音を鳴らす。ch が負のときは何もしない (上限の確認は ToneSynth 側)。
// 引数: ch = 声の番号 (0〜2)、freq_hz = 周波数 (Hz。0 でその声を止める)、ms = 鳴らす時間 (ミリ秒)
// 戻り値: なし
void api_tone(int ch, std::uint32_t freq_hz, std::uint32_t ms) {
    if (ch >= 0) g_ctx.synth->tone(static_cast<unsigned>(ch), freq_hz, ms);
}

// API tone_ex: 波形と音量を指定して効果音を鳴らす。ch か volume が負のときは何もしない。
// wave が GAME_WAVE_SINE / GAME_WAVE_SAWTOOTH 以外のときは矩形波にし、volume は GAME_TONE_MAX_VOLUME に丸める。
// 引数: ch = 声の番号 (0〜2)、wave = GAME_WAVE_*、freq_hz = 周波数 (Hz)、
//       volume = 声ごとの相対音量 (0〜GAME_TONE_MAX_VOLUME)、ms = 鳴らす時間 (ミリ秒)
// 戻り値: なし
void api_tone_ex(int ch, int wave, std::uint32_t freq_hz, int volume, std::uint32_t ms) {
    if (ch < 0 || volume < 0) return;
    sound::Wave w = sound::Wave::kSquare;
    if (wave == GAME_WAVE_SINE) w = sound::Wave::kSine;
    else if (wave == GAME_WAVE_SAWTOOTH) w = sound::Wave::kSawtooth;
    if (volume > GAME_TONE_MAX_VOLUME) volume = GAME_TONE_MAX_VOLUME;
    g_ctx.synth->tone(static_cast<unsigned>(ch), w, freq_hz, static_cast<std::uint8_t>(volume), ms);
}

// API should_exit: ボタンを更新して、終了要求 (メインボタンの長押し) があるかを返す。
// 引数: なし
// 戻り値: 1 = 終了要求がある (game_main から戻ること)、0 = 無い
int api_should_exit() {
    poll();
    return g_exit ? 1 : 0;
}

// API 表。初期化子の並びは GameHostApi (host_api.h) のメンバ順と一致させること。
const GameHostApi kApi = {
    GAME_HOST_API_VERSION,
    sizeof(GameHostApi),
    api_clear,
    api_set_pixel,
    api_fill_rect,
    api_draw_text,
    api_present,
    api_buttons,
    api_millis,
    api_delay_ms,
    api_random,
    api_tone,
    api_should_exit,
    api_tone_ex,
};

}  // namespace

const GameHostApi &bind_host(const HostContext &ctx) {
    g_ctx = ctx;
    g_exit = false;
    g_rand ^= board::millis() | 1u;
    return kApi;
}

bool exit_requested() { return g_exit; }

}  // namespace game

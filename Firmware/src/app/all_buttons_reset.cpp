// 3 ボタン 4 秒押し続けによる緊急停止とリセット (all_buttons_reset_init) の実装。
#include "all_buttons_reset.hpp"

#include "../board.hpp"
#include "../chips/mcp4651.hpp"
#include "../io/ch32v307.hpp"
#include "../io/i2c_master.hpp"
#include "../io/mmio.hpp"
#include "boot_request.hpp"

namespace app {
namespace {

using namespace io::hw;

// TIM4 (APB1)。タイマーのクロックは 72MHz (board::kTim2ClockHz と同じ APB1 の 2 倍)。PSC で 10kHz にして 5ms ごとに更新割り込みを出す
constexpr std::uint32_t kTimTickHz = 10000;
constexpr std::uint32_t kTickMs = 5;
constexpr std::uintptr_t kTim4 = 0x40000800;
constexpr std::uintptr_t kTimCtlr1 = kTim4 + 0x00;
constexpr std::uintptr_t kTimDmaIntenr = kTim4 + 0x0C;  // DMA / 割り込み許可 (bit0 = 更新割り込み)
constexpr std::uintptr_t kTimIntfr = kTim4 + 0x10;      // 割り込みフラグ
constexpr std::uintptr_t kTimSwevgr = kTim4 + 0x14;     // ソフトウェアイベント生成
constexpr std::uintptr_t kTimPsc = kTim4 + 0x28;        // プリスケーラ
constexpr std::uintptr_t kTimAtrlr = kTim4 + 0x2C;      // 自動リロード値 (カウント上限)
constexpr std::uint32_t kApb1Tim4 = 1u << 2;            // kRccApb1Enr の TIM4 クロック許可
constexpr std::uint32_t kCtlrCen = 1u << 0;             // TIM4_CTLR1: カウンタ有効
constexpr std::uint32_t kCtlrUrs = 1u << 2;             // 更新イベントはオーバーフローだけを割り込みにする

// PFIC: IENR2 は IRQ 32〜63。TIM4 = 46
constexpr std::uintptr_t kPficIenr2 = 0xE000E104;
constexpr unsigned kIrqTim4 = 46;

constexpr std::uint32_t kAllButtons = io::kBtnUp | io::kBtnDown | io::kBtnMain;
constexpr std::uint32_t kHoldTicks = kAllButtonsHoldMs / kTickMs;  // 押し続ける回数 (800 回)
constexpr std::uint32_t kReleaseSettleMs = 50;                      // 全ボタンが離れた状態がこの時間続いたら離されたとみなす

Env *g_env = nullptr;           // 割り込みの中で使う表示装置とボタン (all_buttons_reset_init() で設定)
std::uint32_t g_hold_ticks = 0;  // 3 ボタンが続けて押されている回数

// 画面を消し、音量を MUTE にし、アナログ電源 (±9V) を OFF にして、全ボタンが離されたらリセットする。割り込みの中で呼ばれ、戻らない。
// 割り込まれたメインの処理は二度と再開しないので、I2C は中断された転送を捨てて初期化し直してから使う。
// それぞれの失敗 (I2C の応答なし) は無視して次へ進む (電源 OFF とリセットまでは必ず行う)。
// 割り込み (HPE) は FPU レジスタを退避しないので、ここでは float / double を使わない。
// 引数: env = 表示装置とボタン
// 戻り値: 戻らない
[[noreturn]] void shutdown_and_reset(Env &env) {
    io::i2c_init(io::I2cBus::kI2c2);  // OLED
    env.display.clear();
    env.display.flush();

    io::i2c_init(chips::mcp4651::kBus);
    chips::mcp4651::set_volume(chips::mcp4651::kMuteStep);

    io::ch32v307::set_pwr_en(false);

    // チャタリングで離れた瞬間を拾わないよう、離れた状態が続くまで待つ (GPIO を直接読む)
    std::uint32_t released_ms = 0;
    while (released_ms < kReleaseSettleMs) {
        released_ms = env.buttons.read_raw() == 0 ? released_ms + 1 : 0;
        board::delay_ms(1);
    }
    reset_power_on();
}

// TIM4 の更新割り込み (5ms ごと) の処理。割り込みコンテキストで呼ばれる。
// 3 ボタンが続けて押されている回数を数え、kHoldTicks に達したら shutdown_and_reset() を呼ぶ。1 回でも途切れたら数え直す。
// 引数: なし
// 戻り値: なし (shutdown_and_reset() に入ったら戻らない)
void on_tick() {
    reg(kTimIntfr) = 0;
    if (!g_env) return;
    if (g_env->buttons.read_raw() != kAllButtons) {
        g_hold_ticks = 0;
        return;
    }
    if (++g_hold_ticks >= kHoldTicks) shutdown_and_reset(*g_env);
}

}  // namespace

void all_buttons_reset_init(Env &env) {
    g_env = &env;
    g_hold_ticks = 0;

    reg(kRccApb1Enr) |= kApb1Tim4;
    reg(kTimCtlr1) = kCtlrUrs;
    reg(kTimPsc) = board::kTim2ClockHz / kTimTickHz - 1;  // 10kHz
    reg(kTimAtrlr) = kTickMs * kTimTickHz / 1000 - 1;
    reg(kTimSwevgr) = 1;  // PSC を反映する (URS により割り込みフラグは立たない)
    reg(kTimIntfr) = 0;
    reg(kTimDmaIntenr) = 1;
    reg(kTimCtlr1) |= kCtlrCen;

    reg(kPficIenr2) = 1u << (kIrqTim4 - 32);
}

}  // namespace app

// startup.S の入口 (HPE + mret) から呼ばれる割り込みハンドラ (割り込みコンテキスト)。interrupt 属性は付けない。
// 引数: なし
// 戻り値: なし
extern "C" void TIM4_IRQHandler() { app::on_tick(); }

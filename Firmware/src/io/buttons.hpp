#pragma once

#include <cstdint>

// タクトスイッチ 3 個 (PA0=MAIN / PA1=UP / PA2=DOWN。GND 接地 + 内蔵プルアップ) をポーリングで読む。
// update() を 5ms 程度の間隔で呼び続けること。戻り値のビットは game/host_api.h の GAME_BTN_* と同じ。
namespace io {

// ボタンのビット (down() / pressed() / clicked() の戻り値で使う)
constexpr std::uint32_t kBtnUp = 0x01;
constexpr std::uint32_t kBtnDown = 0x02;
constexpr std::uint32_t kBtnMain = 0x04;

// タクトスイッチ 3 個のチャタリング除去と、押下・クリック・MAIN 長押しの検出を行うクラス。
// 3 ボタン同時長押しは、この update() ではなく、タイマー割り込み (app/all_buttons_reset.hpp) が read_raw() で検出する。
class Buttons {
public:
    static constexpr std::uint32_t kDebounceMs = 20;     // 同じ入力がこの時間 (ms) 続いたら確定する
    static constexpr std::uint32_t kLongPressMs = 1000;  // MAIN の長押し判定

    // スイッチの GPIO を内蔵プルアップ入力にする。GPIOA のクロックも有効にする。
    // 引数: なし
    // 戻り値: なし
    void init();

    // 状態を更新する (now_ms は board::millis())。以下のイベントは次の update() までの間だけ有効。
    // 引数: now_ms = 現在時刻 (ms、board::millis() の値)
    // 戻り値: なし
    void update(std::uint32_t now_ms);

    // チャタリング除去後に押されているボタンを返す。
    // 引数: なし
    // 戻り値: kBtnUp / kBtnDown / kBtnMain のビット和 (押している間 1)
    std::uint32_t down() const { return stable_; }

    // 直前の update() で押された (離→押に確定した) ボタンを返す。
    // 引数: なし
    // 戻り値: kBtn* のビット和 (押された瞬間だけ 1)
    std::uint32_t pressed() const { return pressed_; }

    // 直前の update() で MAIN がクリックされたかを返す。
    // 引数: なし
    // 戻り値: kBtnMain (MAIN が長押しにならずに離された瞬間)、それ以外は 0
    std::uint32_t clicked() const { return clicked_; }

    // 直前の update() で MAIN の長押しが成立したかを返す。UP / DOWN が押されている間は成立しない (3 ボタン操作と区別する)。
    // 引数: なし
    // 戻り値: true = MAIN だけが kLongPressMs 押され続けた瞬間 (押下 1 回につき 1 回だけ)
    bool long_pressed() const { return long_; }

    // チャタリング除去をせずに、今のスイッチ状態を GPIO から直接読む。update() を呼ばなくても使え、割り込みの中からも呼べる。
    // 引数: なし
    // 戻り値: 押されているボタンの kBtnUp / kBtnDown / kBtnMain のビット和 (下位 3 ビット。押している間 1)
    std::uint32_t read_raw() const;

private:
    std::uint32_t stable_ = 0;            // 確定済みの押下状態
    std::uint32_t candidate_ = 0;         // 確定待ちの直近の入力
    std::uint32_t candidate_since_ = 0;   // candidate_ になった時刻 (ms)
    std::uint32_t main_down_at_ = 0;      // MAIN の押下が確定した時刻 (ms)
    std::uint32_t pressed_ = 0;
    std::uint32_t clicked_ = 0;
    bool long_ = false;
    bool long_fired_ = false;             // 今回の MAIN 押下で長押しを通知済みか
};

}  // namespace io

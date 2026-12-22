// UART に "HELLO WORLD" を出力しつつ LED を点滅させる動作確認用サンプル
#include <cstdio>

#include "board.hpp"

// startup.S から呼ばれる。1 秒周期 (500ms ごとに反転) で LED を点滅させ、UART へカウンタ付きで出力し続ける。
// 引数: なし
// 戻り値: 戻らない (int だが、return に到達しない)
int main() {
    board::Board brd;
    brd.init();

    for (unsigned count = 0;; ++count) {
        std::printf("HELLO WORLD %u\r\n", count);
        brd.led_toggle();
        board::delay_ms(500);
    }
}

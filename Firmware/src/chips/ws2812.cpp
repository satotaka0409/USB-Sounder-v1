// WS2812B の駆動の実装 (公開関数の説明は ws2812.hpp)。TIM1 CH1 の PWM デューティを DMA で 1 ビットずつ更新して送信する。
#include "ws2812.hpp"

#include "../board.hpp"
#include "../io/pins.hpp"

namespace chips::ws2812 {
namespace {

using namespace io::hw;

// TIM1 (APB2) のレジスタ (ベース + オフセット)
constexpr std::uintptr_t kTim1 = 0x40012C00;
constexpr std::uintptr_t kTimCtlr1 = kTim1 + 0x00;
constexpr std::uintptr_t kTimDmaIntEnr = kTim1 + 0x0C;
constexpr std::uintptr_t kTimSwevgr = kTim1 + 0x14;
constexpr std::uintptr_t kTimChctlr1 = kTim1 + 0x18;
constexpr std::uintptr_t kTimCcer = kTim1 + 0x20;
constexpr std::uintptr_t kTimPsc = kTim1 + 0x28;
constexpr std::uintptr_t kTimAtrlr = kTim1 + 0x2C;
constexpr std::uintptr_t kTimCh1cvr = kTim1 + 0x34;
constexpr std::uintptr_t kTimBdtr = kTim1 + 0x44;

// TIM1 レジスタのビット
constexpr std::uint32_t kCtlr1Cen = 1u << 0;         // CTLR1 bit0: カウンタ有効
constexpr std::uint32_t kCtlr1Arpe = 1u << 7;        // CTLR1 bit7: ATRLR のプリロード
constexpr std::uint32_t kDmaIntCc1de = 1u << 9;      // DMAINTENR bit9: CH1 のコンペア一致で DMA 要求
constexpr std::uint32_t kSwevgrUg = 1u << 0;         // SWEVGR bit0: 更新イベント発生
constexpr std::uint32_t kChctlr1Oc1Pe = 1u << 3;     // CHCTLR1 bit3: CCR のプリロード
constexpr std::uint32_t kChctlr1Oc1mPwm1 = 6u << 4;  // CHCTLR1 bit6:4: PWM モード 1
constexpr std::uint32_t kCcerCc1e = 1u << 0;         // CCER bit0: CH1 出力有効
constexpr std::uint32_t kBdtrMoe = 1u << 15;         // BDTR bit15: 主出力有効

// DMA1 チャンネル 2 (TIM1_CH1)。チャンネル 5 は I2S2 TX が使うため避ける
constexpr std::uintptr_t kDma1 = 0x40020000;
constexpr std::uintptr_t kDmaIntfr = kDma1 + 0x00;   // 割り込みフラグ
constexpr std::uintptr_t kDmaIntfcr = kDma1 + 0x04;  // 割り込みフラグクリア
constexpr unsigned kDmaCh = 2;
constexpr std::uintptr_t kDmaChBase = kDma1 + 0x08 + 0x14 * (kDmaCh - 1);
constexpr std::uintptr_t kDmaCfgr = kDmaChBase + 0x00;   // 設定
constexpr std::uintptr_t kDmaCntr = kDmaChBase + 0x04;   // 転送回数
constexpr std::uintptr_t kDmaPaddr = kDmaChBase + 0x08;  // ペリフェラル側アドレス
constexpr std::uintptr_t kDmaMaddr = kDmaChBase + 0x0C;  // メモリ側アドレス

// DMA CFGR のビット
constexpr std::uint32_t kDmaCfgrEn = 1u << 0;               // bit0: チャンネル有効
constexpr std::uint32_t kDmaCfgrDirMemToPeriph = 1u << 4;   // bit4: メモリ → ペリフェラル
constexpr std::uint32_t kDmaCfgrMinc = 1u << 7;             // bit7: メモリアドレスをインクリメント
constexpr std::uint32_t kDmaCfgrPsize16 = 1u << 8;          // bit9:8 = 01: ペリフェラル側 16bit
constexpr std::uint32_t kDmaCfgrMsize16 = 1u << 10;         // bit11:10 = 01: メモリ側 16bit
constexpr std::uint32_t kDmaFlagsCh = 0xFu << (4 * (kDmaCh - 1));  // GIF/TCIF/HTIF/TEIF
constexpr std::uint32_t kDmaTcifCh = 1u << (4 * (kDmaCh - 1) + 1);  // 転送完了フラグ

constexpr std::uint32_t kPeriodTicks = board::kTim1ClockHz / kBitRateHz;  // 1 ビット周期のタイマカウント数
constexpr std::uint16_t kCcr0 = (kPeriodTicks * kDuty0Percent + 50) / 100;  // "0" ビットの CCR 値
constexpr std::uint16_t kCcr1 = (kPeriodTicks * kDuty1Percent + 50) / 100;  // "1" ビットの CCR 値

constexpr unsigned kFrameSlots = kLedCount * kBitsPerLed + kResetSlots;  // 1 フレームの CCR 値の個数
std::uint16_t g_frame[kFrameSlots];  // DMA が TIM1 CH1 の CCR へ流す値 (set_color() で更新)

// g_frame の CCR 値を DMA で TIM1 に流し込み、PWM で 1 ビットずつ出力する。転送完了を待ってから停止する。
// CCR はプリロードなので、書いた値は次の周期から出力される (先頭に Low の 1 周期が入る)
// 引数: なし
// 戻り値: なし
void send_frame() {
    reg(kDmaCfgr) = 0;
    reg(kDmaIntfcr) = kDmaFlagsCh;
    reg(kDmaMaddr) = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(g_frame));
    reg(kDmaPaddr) = kTimCh1cvr;
    reg(kDmaCntr) = kFrameSlots;
    reg(kDmaCfgr) = kDmaCfgrEn | kDmaCfgrDirMemToPeriph | kDmaCfgrMinc | kDmaCfgrPsize16 |
                    kDmaCfgrMsize16;

    reg(kTimCh1cvr) = 0;
    reg(kTimSwevgr) = kSwevgrUg;
    reg(kTimDmaIntEnr) = kDmaIntCc1de;
    reg(kTimCtlr1) |= kCtlr1Cen;

    // DMA 転送完了 (TCIF) を待つ。上限 (kSpinLimit * 4 回) を超えたら待たずに進む
    for (std::uint32_t i = 0; i < kSpinLimit * 4 && !(reg(kDmaIntfr) & kDmaTcifCh); ++i) {
    }
    // 最後の周期 (CCR=0 の Low) を出し切ってから停止
    board::delay_ms(1);
    reg(kTimCtlr1) &= ~kCtlr1Cen;
    reg(kTimDmaIntEnr) = 0;
    reg(kDmaCfgr) = 0;
}

// 電源 (ツェナー) の電流余裕を超えないよう、輝度を上限で抑える
// 引数: v = 色成分 (0〜255)
// 戻り値: v を kMaxBrightness 以下に制限した値
std::uint8_t limit(std::uint8_t v) { return v > kMaxBrightness ? kMaxBrightness : v; }

}  // namespace

// TIM1 CH1 (PWM) と DMA を設定し、データ線を Low にしてから消灯を送る (宣言は ws2812.hpp)
void init() {
    reg(kRccApb2Enr) |= kApb2Afio | kApb2IopA | kApb2Tim1;
    reg(kRccAhbEnr) |= kAhbDma1;

    gpio_write(io::pins::kLedDataPort, io::pins::kLedDataPin, false);
    gpio_config(io::pins::kLedDataPort, io::pins::kLedDataPin, kGpioAfPp);

    reg(kTimPsc) = 0;
    reg(kTimAtrlr) = kPeriodTicks - 1;
    reg(kTimChctlr1) = kChctlr1Oc1mPwm1 | kChctlr1Oc1Pe;
    reg(kTimCcer) = kCcerCc1e;
    reg(kTimBdtr) = kBdtrMoe;  // TIM1 は主出力有効が必要
    reg(kTimCtlr1) = kCtlr1Arpe;

    set_color(0, 0, 0);
}

// 全 LED を同じ色にする。WS2812B は GRB の順、各バイトは MSB から送る。g_frame に CCR 値を詰めて送信する
void set_color(std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    const std::uint8_t grb[3] = {limit(g), limit(r), limit(b)};
    unsigned slot = 0;
    for (unsigned led = 0; led < kLedCount; ++led) {
        for (const std::uint8_t byte : grb) {
            for (int bit = 7; bit >= 0; --bit) {
                g_frame[slot++] = (byte >> bit) & 1 ? kCcr1 : kCcr0;
            }
        }
    }
    while (slot < kFrameSlots) g_frame[slot++] = 0;  // 末尾はリセット期間 (Low)
    send_frame();
}

}  // namespace chips::ws2812

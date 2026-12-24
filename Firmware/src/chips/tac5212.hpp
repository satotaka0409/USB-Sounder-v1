#pragma once

#include <cstdint>

#include "../io/i2c_master.hpp"

// TI TAC5212 (オーディオ CODEC)。I2C1 (PB8/PB9)、制御は Book0 Page0 のみ使用。
namespace chips::tac5212 {

constexpr io::I2cBus kBus = io::I2cBus::kI2c1;
constexpr std::uint8_t kI2cAddr = 0x50;  // ADDR ピン GND 直結

// ASI をコントローラにして 24.576MHz CCLK (GPI1 入力) から LRCK/BCLK を生成する。
// false にすると MCU (I2S マスタ) の BCLK から PLL で自動クロック生成するターゲット構成。
constexpr bool kControllerMode = true;

// Book0 Page0 レジスタアドレス
enum Reg : std::uint8_t {
    kSwReset = 0x01,
    kDevMiscCfg = 0x02,
    kMiscCfg1 = 0x05,
    kGpio1Cfg0 = 0x0A,
    kGpiCfg = 0x0D,
    kIntfCfg0 = 0x0F,
    kPasiCfg0 = 0x1A,
    kPasiRxCh2Cfg = 0x29,
    kClkCfg0 = 0x32,
    kClkCfg2 = 0x34,
    kCntClkCfg2 = 0x37,
    kCntClkCfg3 = 0x38,
    kCntClkCfg4 = 0x39,
    kVrefMicbiasCfg = 0x4D,
    kAdcCh1Cfg0 = 0x50,
    kAdcCh2Cfg0 = 0x55,
    kOut1xCfg0 = 0x64,
    kOut2xCfg0 = 0x6B,
    kChEn = 0x76,
    kPwrCfg = 0x78,
    kDevSts0 = 0x79,
    kDevSts1 = 0x7A,
};

// SW_RESET (0x01)
constexpr std::uint8_t kSwResetBit = 1u << 0;

// DEV_MISC_CFG (0x02)。AVDD_MODE (bit2) / IOVDD_IO_MODE (bit1) は 0 のまま = AVDD・IOVDD とも 3.3V 動作
constexpr std::uint8_t kSleepEnz = 1u << 0;           // 1=スリープ解除
constexpr std::uint8_t kSleepExitVrefEn = 1u << 3;    // 復帰時に VREF も有効化

// MISC_CFG1 (0x05): bit7:6 = INCAP_QCHG (入力結合コンデンサの急速充電時間、内部 800Ω)。
// 結合コンデンサ C39/C40 は 4.7µF (τ ≈ 3.8ms) なので 50ms にする。bit5:2 は初期値 (0x15 の SHDN_CFG / DREG_KA_TIME) のまま
constexpr std::uint8_t kMiscCfg1Default = 0x15;
constexpr std::uint8_t kIncapQchg50ms = 3u << 6;

// VREF_MICBIAS_CFG (0x4D): bit1:0 = VREF_FSCALE (0 = 2.75V 既定, 1 = 2.5V, 2 = 1.375V)。
// VREF は U7D でバッファして MCP4651 (VDD 3.3V、端子電圧 0〜3.3V) のバイアスにしているため、
// 上下の余裕がとれる 1.375V にする。DAC フルスケールは約 1Vrms 差動 (出力コモンモード 0.654 x VREF ≒ 0.9V)、
// ADC シングルエンド入力のフルスケールは 0.5Vrms になる。
constexpr std::uint8_t kVrefFscale1p375V = 2u << 0;

// GPIO1_CFG0 (0x0A): bit7:4 = GPIO1_CFG。0 = 無効 (Hi-Z)。回路は 10kΩ プルアップのみ。
constexpr std::uint8_t kGpio1CfgDisabled = 0;

// GPI_CFG (0x0D): bit1 = GPI1_CFG。1 で入力機能 (CCLK を含む) を有効にする。
constexpr std::uint8_t kGpi1CfgEn = 1u << 1;

// INTF_CFG0 (0x0F): bit6:5 = CCLK_SEL。3 = GPI1。
constexpr std::uint8_t kCclkSelGpi1 = 3u << 5;

// PASI_CFG0 (0x1A): bit7:6 = PASI_FORMAT, bit5:4 = PASI_WLEN
constexpr std::uint8_t kPasiFormatI2s = 1u << 6;
constexpr std::uint8_t kPasiWlen32 = 3u << 4;

// PASI_RX_CH2_CFG (0x29): bit5 = 有効 (DAC チャンネル 2 の入力)、bit4:0 = スロット (I2S は 0 = 左、1 = 右の既定)。
// スロットを 0 にすると、DAC チャンネル 2 も左のデータを使う (モノラルを左右同じに出す)
constexpr std::uint8_t kPasiRxChEn = 1u << 5;
constexpr std::uint8_t kPasiRxCh2SlotStereo = 1;
constexpr std::uint8_t kPasiRxCh2SlotMono = 0;

// CLK_CFG0 (0x32): bit7:2 = PASI_SAMP_RATE (0 = 自動検出、10 = 192kHz、15 = 96kHz、20 = 48kHz)
constexpr std::uint8_t kSampRateAuto = 0u << 2;
constexpr std::uint8_t kSampRate192k = 10u << 2;
constexpr std::uint8_t kSampRate96k = 15u << 2;
constexpr std::uint8_t kSampRate48k = 20u << 2;

// CLK_CFG2 (0x34): bit6 = AUTO_PLL_FR_ALLOW (既定 1), bit3:1 = CLK_SRC_SEL
constexpr std::uint8_t kAutoPllFrAllow = 1u << 6;
constexpr std::uint8_t kClkSrcPasiBclk = 0u << 1;   // ターゲット構成
constexpr std::uint8_t kClkSrcFixedCclk = 4u << 1;  // コントローラ構成

// CNT_CLK_CFG2 (0x37): bit7:5 = CCLK_FREQ_SEL, bit4 = PASI_CNT_CFG, bit0 = FS_MODE
constexpr std::uint8_t kCclk24p576Mhz = 7u << 5;
constexpr std::uint8_t kPasiController = 1u << 4;
constexpr std::uint8_t kFsMode48kFamily = 0u << 0;

// BCLK/FSYNC 比 (64 = 2ch x 32bit)
constexpr std::uint16_t kBclkFsRatio = 64;

// ADC_CHx_CFG0 (0x50/0x55): bit7:6 = INSRC, bit5:4 = IMP (0 = 5kΩ 既定, 1 = 10kΩ, 2 = 40kΩ)
// 結合コンデンサ C39/C40 は MLCC (X7R) なので、入力インピーダンスを 40kΩ にしてコンデンサにかかる信号電圧を減らし、歪みを抑える
constexpr std::uint8_t kAdcInSingleEnded = 1u << 6;
constexpr std::uint8_t kAdcImp40k = 2u << 4;

// OUT1x/OUT2x_CFG0 (0x64/0x6B): bit7:5 = SRC, bit4:2 = CFG
constexpr std::uint8_t kOutSrcDac = 1u << 5;
constexpr std::uint8_t kOutCfgDifferential = 0u << 2;

// CH_EN (0x76)
constexpr std::uint8_t kInCh1En = 1u << 7;
constexpr std::uint8_t kInCh2En = 1u << 6;
constexpr std::uint8_t kOutCh1En = 1u << 3;
constexpr std::uint8_t kOutCh2En = 1u << 2;

// PWR_CFG (0x78)
constexpr std::uint8_t kAdcPdz = 1u << 7;
constexpr std::uint8_t kDacPdz = 1u << 6;

// 待ち時間 (データシート 7.4)
constexpr std::uint32_t kWakeWaitMs = 2;      // ソフトウェアリセット後、スリープ解除を書くまでの待ち (ミリ秒)
constexpr std::uint32_t kConfigWaitMs = 10;   // スリープ解除後・パワーアップ後・スリープ移行後の待ち (ミリ秒)

// パワーアップ後に読み出すステータスレジスタ。
struct Status {
    std::uint8_t dev_sts0 = 0;  // DEV_STS0 (0x79) の値
    std::uint8_t dev_sts1 = 0;  // DEV_STS1 (0x7A) の値
};

// 初期化して Power up まで行う。I2C バスの初期化も行い、約 12ms (status 指定時はさらに 10ms) ブロックする。
// mono = true のときは、DAC の右 (チャンネル 2) にも左のデータを出す (I2S の右スロットは無視される)
// 引数: status = パワーアップ後の DEV_STS0 / DEV_STS1 の格納先 (出力。NULL 可。読み出しの失敗は戻り値に反映されない)、
//       mono = true でモノラル出力 (既定 false = ステレオ)
// 戻り値: true = 設定の書き込みがすべて成功、false = I2C への書き込みに失敗
bool init(Status *status = nullptr, bool mono = false);

// スリープに入れる (DEV_MISC_CFG に 0 を書いてスリープ解除ビットを落とし、kConfigWaitMs 待つ)。
// 引数: なし
// 戻り値: true = I2C 書き込み成功、false = 失敗
bool sleep();

// サンプルレートを切り替えるために ADC / DAC をパワーダウンし、クロックを設定する (パワーアップは power_up() で行う)。
//   48000 / 96000 / 192000: コントローラ構成。24.576MHz の CCLK から BCLK / FSYNC を出す
//   44100: ターゲット構成。BCLK / FSYNC は入力になり、MCU (I2S2 マスタ) の BCLK から PLL でクロックを作る
// 44.1kHz へ切り替えるときは、この関数で BCLK / FSYNC を入力にしてから MCU 側を出力にすること (出力どうしの衝突を避ける)。
// init() の後で呼ぶ。約 kConfigWaitMs ブロックする。
// 引数: hz = サンプルレート (Hz。44100 / 48000 / 96000 / 192000)
// 戻り値: true = 設定した、false = 非対応のレート (何もしない) または I2C 書き込みに失敗
bool configure_clock(std::uint32_t hz);

// configure_clock() の後で ADC / DAC をパワーアップする。44.1kHz では MCU の BCLK を出してから呼ぶ。
// 引数: なし
// 戻り値: true = I2C 書き込み成功、false = 失敗
bool power_up();

// サンプルレートが TAC5212 のコントローラ構成 (24.576MHz CCLK) で作るものか。
// 引数: hz = サンプルレート (Hz)
// 戻り値: true = 48000 / 96000 / 192000 (TAC5212 が BCLK / FSYNC を出す)、false = それ以外 (44100 は MCU が出す)
constexpr bool is_controller_rate(std::uint32_t hz) { return hz == 48000 || hz == 96000 || hz == 192000; }

}  // namespace chips::tac5212

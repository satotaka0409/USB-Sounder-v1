// TAC5212 (オーディオ CODEC) の I2C 初期化・スリープの実装 (公開関数の説明は tac5212.hpp)。
#include "tac5212.hpp"

#include "../board.hpp"

namespace chips::tac5212 {
namespace {

// レジスタ 1 バイト書き込み (Book0 Page0)
// 引数: reg = レジスタアドレス、value = 書き込む値
// 戻り値: true = I2C 書き込み成功、false = 失敗
bool wr(std::uint8_t reg, std::uint8_t value) {
    return io::i2c_write_reg(kBus, kI2cAddr, reg, value);
}

}  // namespace

// CODEC を 192kHz / I2S 32bit で動作させる。status を渡すとパワーアップ後のステータスを読み出す
bool init(Status *status, bool mono) {
    io::i2c_init(kBus);

    // 1. ソフトウェアリセット → スリープ解除
    if (!wr(kSwReset, kSwResetBit)) return false;
    board::delay_ms(kWakeWaitMs);
    if (!wr(kDevMiscCfg, kSleepEnz | kSleepExitVrefEn)) return false;
    board::delay_ms(kConfigWaitMs);

    // 2. 基準電圧 (VREF = 1.375V)、入力結合コンデンサの急速充電時間
    bool ok = wr(kVrefMicbiasCfg, kVrefFscale1p375V);
    ok &= wr(kMiscCfg1, kMiscCfg1Default | kIncapQchg50ms);

    // 3. クロック / ASI 設定
    if (kControllerMode) {
        ok &= wr(kGpio1Cfg0, kGpio1CfgDisabled);
        ok &= wr(kGpiCfg, kGpi1CfgEn);
        ok &= wr(kIntfCfg0, kCclkSelGpi1);
        ok &= wr(kCntClkCfg2, kCclk24p576Mhz | kPasiController | kFsMode48kFamily);
        ok &= wr(kCntClkCfg3, static_cast<std::uint8_t>(kBclkFsRatio >> 8));
        ok &= wr(kCntClkCfg4, static_cast<std::uint8_t>(kBclkFsRatio & 0xFF));
        ok &= wr(kClkCfg2, kAutoPllFrAllow | kClkSrcFixedCclk);
    } else {
        ok &= wr(kClkCfg2, kAutoPllFrAllow | kClkSrcPasiBclk);
    }
    ok &= wr(kClkCfg0, kSampRate192k);
    ok &= wr(kPasiCfg0, kPasiFormatI2s | kPasiWlen32);
    ok &= wr(kPasiRxCh2Cfg, kPasiRxChEn | (mono ? kPasiRxCh2SlotMono : kPasiRxCh2SlotStereo));

    // 4. 入出力設定: 入力はシングルエンド (40kΩ)、出力 OUT1/OUT2 は DAC の差動出力
    ok &= wr(kAdcCh1Cfg0, kAdcInSingleEnded | kAdcImp40k);
    ok &= wr(kAdcCh2Cfg0, kAdcInSingleEnded | kAdcImp40k);
    ok &= wr(kOut1xCfg0, kOutSrcDac | kOutCfgDifferential);
    ok &= wr(kOut2xCfg0, kOutSrcDac | kOutCfgDifferential);
    if (!ok) return false;

    // 5. チャンネル有効化 → 最後にパワーアップ
    if (!wr(kChEn, kInCh1En | kInCh2En | kOutCh1En | kOutCh2En)) return false;
    if (!wr(kPwrCfg, kAdcPdz | kDacPdz)) return false;

    if (status) {
        board::delay_ms(kConfigWaitMs);
        io::i2c_read_reg(kBus, kI2cAddr, kDevSts0, status->dev_sts0);
        io::i2c_read_reg(kBus, kI2cAddr, kDevSts1, status->dev_sts1);
    }
    return true;
}

// スリープに入れる (低消費電力)。音量のランプダウンは行わない
bool sleep() {
    const bool ok = wr(kDevMiscCfg, 0);
    board::delay_ms(kConfigWaitMs);
    return ok;
}

// パワーダウン → クロック構成 (コントローラ / ターゲット) とサンプルレートを書く
bool configure_clock(std::uint32_t hz) {
    std::uint8_t rate;
    switch (hz) {
        case 44100: rate = kSampRateAuto; break;  // ターゲット構成は FSYNC から検出させる
        case 48000: rate = kSampRate48k; break;
        case 96000: rate = kSampRate96k; break;
        case 192000: rate = kSampRate192k; break;
        default: return false;
    }
    bool ok = wr(kPwrCfg, 0);
    board::delay_ms(kConfigWaitMs);
    if (is_controller_rate(hz)) {
        ok &= wr(kCntClkCfg2, kCclk24p576Mhz | kPasiController | kFsMode48kFamily);
        ok &= wr(kClkCfg2, kAutoPllFrAllow | kClkSrcFixedCclk);
    } else {
        ok &= wr(kCntClkCfg2, kCclk24p576Mhz);  // PASI_CNT_CFG = 0: BCLK / FSYNC は入力
        ok &= wr(kClkCfg2, kAutoPllFrAllow | kClkSrcPasiBclk);
    }
    ok &= wr(kClkCfg0, rate);
    return ok;
}

bool power_up() {
    return wr(kPwrCfg, kAdcPdz | kDacPdz);
}

}  // namespace chips::tac5212

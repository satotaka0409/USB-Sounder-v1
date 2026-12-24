#pragma once

#include <cstddef>
#include <cstdint>

// SPI3 の I2S 機能による受信 (TAC5212 DOUT → MCU)。PA15=WS(FSYNC) / PB3=CK(BCLK) / PB5=SD(DOUT)。常にスレーブ。
// WS / CK は I2S2 (io::I2sOut) と同じネットで、TAC5212 (48kHz 系) または I2S2 のマスタ (44.1kHz) が出す。
// 形式は Philips I2S、32bit データ x 2ch。
//
// DMA2 ch1 が呼び出し側のリングへサーキュラで書き続ける (割り込みは使わない)。読み出し側は write_frame() で
// DMA の書き込み位置を見て、その手前までを読む。I2S のデータレジスタは 16bit 幅で上位 → 下位の順に読まれるので、
// リングの各 32bit は上下 16bit が入れ替わっている (sample() で戻す)。
//   使い方: init(ring, frames) → start() → (読み出し側が write_frame() / sample()) → stop()
namespace io {

// I2S3 受信と DMA2 ch1 のリングを管理するクラス。インスタンスは 1 つだけ作ること。
class I2sIn {
public:
    // ピン・I2S3 (スレーブ受信)・DMA を設定する (まだ受信しない)。リングは 0 で埋める。
    // 引数: ring = 受信先 (frames x 2 個の int32。呼び出し側が寿命を保証する)、frames = リングのフレーム数 (1〜16383)
    // 戻り値: true = 成功、false = ring が NULL か frames が範囲外
    bool init(std::int32_t *ring, std::uint32_t frames);

    // 受信を開始する。WS (PA15) の立ち上がりを待ってから有効にし、リングの先頭を左チャンネルに合わせる。
    // 引数: なし
    // 戻り値: true = 開始した、false = init() 前・すでに受信中・WS が来ない (i2s_sync::kClockWaitMs)
    bool start();

    // 受信を止める (I2S と DMA を無効にする)。
    // 引数: なし
    // 戻り値: なし
    void stop();

    // 受信中か。
    // 引数: なし
    // 戻り値: true = start() 後で stop() 前
    bool running() const { return running_; }

    // DMA が次に書くフレームの位置 (この手前までが受信済み)。割り込みコンテキストからも呼べる。
    // 引数: なし
    // 戻り値: リング上のフレーム番号 (0〜frames-1)。受信中でなければ 0
    std::uint32_t write_frame() const;

    // リングの 1 サンプルを、24bit を上位に左詰めした 32bit で返す (上下 16bit の入れ替えを戻す)。
    // 引数: frame = フレーム番号 (0〜frames-1)、ch = 0 (左) / 1 (右)
    // 戻り値: サンプル値
    std::int32_t sample(std::uint32_t frame, unsigned ch) const {
        const std::uint32_t u = static_cast<std::uint32_t>(ring_[frame * 2 + ch]);
        return static_cast<std::int32_t>((u << 16) | (u >> 16));
    }

    // リングのフレーム数。
    // 引数: なし
    // 戻り値: init() で指定したフレーム数
    std::uint32_t frames() const { return frames_; }

private:
    std::int32_t *ring_ = nullptr;
    std::uint32_t frames_ = 0;
    bool running_ = false;
};

}  // namespace io

#pragma once

#include <cstdint>

#include "../io/i2c_master.hpp"

// Microchip MCP4651 (2ch デジタルポテンショメータ 10kΩ、ヘッドホン音量用)。I2C1。
namespace chips::mcp4651 {

constexpr io::I2cBus kBus = io::I2cBus::kI2c1;
constexpr std::uint8_t kI2cAddr = 0x28;  // 0101 A2 A1 A0 (TSSOP-14、A2/A1/A0=GND)

// 内部メモリアドレス (コマンドバイトの bit7:4)。ワイパ 0 / 1 が左右チャンネルに対応する。
enum MemAddr : std::uint8_t {
    kWiper0 = 0x0,
    kWiper1 = 0x1,
};

// コマンド (コマンドバイトの bit3:2)
enum Command : std::uint8_t {
    kCmdWrite = 0x0 << 2,
    kCmdRead = 0x3 << 2,
};

constexpr unsigned kMemAddrShift = 4;      // コマンドバイト内のメモリアドレスのビット位置
constexpr std::uint16_t kMaxStep = 0x100;  // 257 ステップ (0x000〜0x100)
constexpr std::uint16_t kMuteStep = 0x000;  // 最小音量 (ミュート)

// ワイパ値を書き込む。範囲外の step は kMaxStep に丸める。
// 引数: wiper = 書き込むワイパ (kWiper0 / kWiper1)、step = ワイパ位置 (0〜0x100)
// 戻り値: true = I2C 書き込み成功、false = 失敗
bool set_wiper(MemAddr wiper, std::uint16_t step);

// ワイパ値を読み出す。
// 引数: wiper = 読み出すワイパ (kWiper0 / kWiper1)、step = 読み出したワイパ位置 (0〜0x100) の格納先 (出力。
//       失敗時は変更しない)
// 戻り値: true = 読み出し成功、false = I2C 失敗
bool get_wiper(MemAddr wiper, std::uint16_t &step);

// 両チャンネル (Wiper0 / Wiper1) を同じ値にする。
// 引数: step = ワイパ位置 (0〜0x100。範囲外は 0x100 に丸める)
// 戻り値: true = 両方の書き込みに成功、false = いずれかが失敗
bool set_volume(std::uint16_t step);

// 0 から step まで ms ミリ秒かけて上げる。変化した段だけ書く。呼び出し中は ms ミリ秒ブロックする。
// 引数: step = 目標のワイパ位置 (0〜0x100。範囲外は 0x100 に丸める)、ms = ランプ時間 (ミリ秒。0 なら即時設定)
// 戻り値: true = 最後まで書き込めた、false = 途中の I2C 書き込みが失敗
bool ramp_volume(std::uint16_t step, std::uint32_t ms);

// 電源投入直後はミッドスケール (0x80) で起動するため、最小音量 (ミュート) を書き込み、
// 読み戻して確認する。I2C バスの初期化も行う。
// 引数: なし
// 戻り値: true = 両チャンネルがミュートに設定され読み戻しも一致した、false = 通信失敗または不一致
bool init();

}  // namespace chips::mcp4651

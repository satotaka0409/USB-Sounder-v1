// MCP4651 の I2C 制御の実装 (関数の説明は mcp4651.hpp)。コマンドバイトの組み立ては無名名前空間にある。
#include "mcp4651.hpp"

#include "../board.hpp"

namespace chips::mcp4651 {
namespace {

constexpr std::uint8_t kDataMsbMask = 0x03;  // データ bit9:8 (コマンドバイト bit1:0)

// コマンドバイト = メモリアドレス | コマンド | データ上位 2 ビット
// 引数: addr = メモリアドレス (ワイパ)、cmd = コマンド (書き込み/読み出し)、data = データ値 (上位 2 ビットのみ使う)
// 戻り値: 組み立てたコマンドバイト
std::uint8_t command_byte(MemAddr addr, Command cmd, std::uint16_t data) {
    return static_cast<std::uint8_t>((addr << kMemAddrShift) | cmd | ((data >> 8) & kDataMsbMask));
}

}  // namespace

// 範囲外のステップは最大値に丸める
bool set_wiper(MemAddr wiper, std::uint16_t step) {
    if (step > kMaxStep) step = kMaxStep;
    const std::uint8_t buf[2] = {command_byte(wiper, kCmdWrite, step),
                                 static_cast<std::uint8_t>(step & 0xFF)};
    return io::i2c_write(kBus, kI2cAddr, buf, sizeof buf);
}

// コマンドバイトだけ送り、2 バイト (データ bit9:8 と bit7:0) を読み戻す
bool get_wiper(MemAddr wiper, std::uint16_t &step) {
    const std::uint8_t cmd = command_byte(wiper, kCmdRead, 0);
    std::uint8_t rx[2] = {};
    if (!io::i2c_write_read(kBus, kI2cAddr, &cmd, 1, rx, sizeof rx)) return false;
    step = static_cast<std::uint16_t>(((rx[0] & kDataMsbMask) << 8) | rx[1]);
    return true;
}

// Wiper0 → Wiper1 の順に書く
bool set_volume(std::uint16_t step) {
    return set_wiper(kWiper0, step) && set_wiper(kWiper1, step);
}

// 1ms ごとに step * i / ms へ近づける。同じ段は書き直さない
bool ramp_volume(std::uint16_t step, std::uint32_t ms) {
    if (step > kMaxStep) step = kMaxStep;
    if (ms == 0 || step == 0) return set_volume(step);
    std::uint16_t prev = 0;
    for (std::uint32_t i = 1; i <= ms; ++i) {
        const std::uint16_t now = static_cast<std::uint16_t>(static_cast<std::uint32_t>(step) * i / ms);
        if (now != prev) {
            if (!set_volume(now)) return false;
            prev = now;
        }
        board::delay_ms(1);
    }
    return true;
}

// 読み戻した値が設定値と一致すれば成功とする (通信確認を兼ねる)
bool init() {
    io::i2c_init(kBus);
    if (!set_volume(kMuteStep)) return false;

    std::uint16_t w0 = 0xFFFF;
    std::uint16_t w1 = 0xFFFF;
    return get_wiper(kWiper0, w0) && get_wiper(kWiper1, w1) && w0 == kMuteStep && w1 == kMuteStep;
}

}  // namespace chips::mcp4651

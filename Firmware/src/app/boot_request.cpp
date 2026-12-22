// 起動要求 (次に入るモード) をソフトウェアリセットをまたいで RAM の .noinit に残す。
#include "boot_request.hpp"

#include "../io/mmio.hpp"

namespace app {

namespace {

// リセットをまたいで残す起動要求。
struct Request {
    std::uint32_t magic;  // 要求ありの印 (kMagic)。読み出したら 0 に戻す
    std::uint32_t mode;   // ModeId の値
    std::uint32_t check;  // ~mode。電源投入直後の不定値を弾くための二重チェック
};

constexpr std::uint32_t kMagic = 0x42524551;  // "BREQ"

// .noinit なので、リセットでは初期化されず、電源投入直後は不定値になる
__attribute__((section(".noinit"))) volatile Request g_request;

// PFIC: CFGR = KEY3 (0xBEEF) | SYSRESET (bit7) でシステムリセット
constexpr std::uintptr_t kPficCfgr = 0xE000E048;
constexpr std::uint32_t kPficResetSys = 0xBEEF0080;

}  // namespace

bool take_boot_request(ModeId &mode) {
    const bool valid = g_request.magic == kMagic && g_request.check == ~g_request.mode;
    if (valid) mode = static_cast<ModeId>(g_request.mode);
    g_request.magic = 0;
    return valid;
}

ModeId select_power_on_mode(bool usb_connected, bool sd_inserted) {
    if (usb_connected) return ModeId::kDacAdc;
    if (sd_inserted) return ModeId::kSdPlayer;
    return ModeId::kBypass;
}

void reset_into(ModeId mode) {
    g_request.mode = static_cast<std::uint32_t>(mode);
    g_request.check = ~g_request.mode;
    g_request.magic = kMagic;
    io::hw::reg(kPficCfgr) = kPficResetSys;
    while (true) {
    }
}

void reset_power_on() {
    g_request.magic = 0;  // 要求なし。main() は電源投入直後と同じ手順でモードを決める
    io::hw::reg(kPficCfgr) = kPficResetSys;
    while (true) {
    }
}

}  // namespace app

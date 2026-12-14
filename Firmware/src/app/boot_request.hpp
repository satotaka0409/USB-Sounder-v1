#pragma once

#include <cstdint>

// 動作モードの切り替え。モードを抜けるときはソフトウェアリセットし、次のモードを「起動要求」として
// リセットをまたいで残す (RAM の .noinit)。これで .arena 領域を共用するモード同士が干渉しない。
namespace app {

enum class ModeId : std::uint32_t {
    kMenu = 0,  // モード選択
    kGame = 1,
    kSdPlayer = 2,
};

// 直前に reset_into() された要求を返し、消す。要求がない (電源投入直後など) 場合は kMenu
ModeId take_boot_request();

// mode を起動要求として残してソフトウェアリセットする (戻らない)
[[noreturn]] void reset_into(ModeId mode);

}  // namespace app

#pragma once

#include <cstdint>

// 動作モードの切り替え。モードを抜けるときはソフトウェアリセットし、次のモードを「起動要求」として
// リセットをまたいで残す (RAM の .noinit)。これで .arena 領域を共用するモード同士が干渉しない。
namespace app {

// 動作モードの種類。値は起動要求として RAM に保存される。
enum class ModeId : std::uint32_t {
    kMenu = 0,  // モード選択
    kGame = 1,
    kSdPlayer = 2,
    kDacAdc = 3,  // PC 接続の DAC/ADC モード
    kBypass = 4,  // LINE-IN → ADC → SoC → DAC → LINE-OUT / ヘッドフォン
};

// 直前に reset_into() された要求があれば mode に入れて true を返し、要求を消す。
// 要求がない (電源投入直後など) ときは false で、mode は変えない。
// 引数: mode = 出力。要求があったときだけ、その ModeId を書き込む
// 戻り値: true = 有効な起動要求があった、false = 要求なし (電源投入直後の不定値も含む)
bool take_boot_request(ModeId &mode);

// 電源投入直後 (起動要求がないとき) の起動モード。USB (PC 接続) と SD カードの両方があれば USB を優先する。
// USB が接続されていれば DAC/ADC、なくて SD カードがあれば SD プレイヤー、どちらもなければバイパス。
// 判定は電源投入時の 1 回だけで、起動後に USB や SD カードを抜き差ししてもモードは自動では変わらない。
// 引数: usb_connected = USB (VBUS) が接続されているか、sd_inserted = SD カードが挿入されているか
// 戻り値: 起動するモード (kDacAdc / kSdPlayer / kBypass のいずれか)
ModeId select_power_on_mode(bool usb_connected, bool sd_inserted);

// mode を起動要求として残してソフトウェアリセットする。
// 引数: mode = リセット後に入るモード
// 戻り値: 戻らない
[[noreturn]] void reset_into(ModeId mode);

// 起動要求を残さずにソフトウェアリセットする。リセット後は電源投入時と同じく、USB (PC 接続) と SD カードの有無で
// 起動モードが決まる (select_power_on_mode())。
// 引数: なし
// 戻り値: 戻らない
[[noreturn]] void reset_power_on();

}  // namespace app

#pragma once

#include <cstdint>

#include "../file_sys/fat32.hpp"
#include "flash_store.hpp"

// 自分自身 (内蔵 Flash) のファームウェア更新。SD カードの FIRM.BIN (素のバイナリ、先頭 = 0x00000000) を使う。
// 実行中の内蔵 Flash を書き換えるため、次の 2 段階にする。
//   1. stage_from_sd: FIRM.BIN を検証し、外付け Flash の退避領域へ写す (この間に電源が切れても無害)
//   2. apply: RAM 上の関数が退避領域から内蔵 Flash へ書き込み、終わったらリセットする (戻らない)
namespace self_update {

constexpr const char *kFile = "FIRM.BIN";            // SD カードのルートの固定ファイル名
constexpr std::uint32_t kStageBase = 0x0C0000;       // 外付け Flash の退避領域 (ゲーム領域の次)
constexpr std::uint32_t kMaxBytes = 256u * 1024u;    // 内蔵 Flash の容量 (FIRM.BIN の上限、バイト)
constexpr std::uint32_t kMinBytes = 256;             // FIRM.BIN の下限 (バイト)

// FIRM.BIN を検証し (大きさ・先頭ワードが 0xFFFFFFFF でないこと・全体の CRC32)、
// 外付け Flash の退避領域へ写して読み戻し照合する。内蔵 Flash には触らない。
// SD と外付け Flash の読み書きで時間がかかる。
// 引数: fs = マウント済みの FAT32 / exFAT (SD カード)、buf = 作業バッファ (flash_store::kChunkBytes 以上、NULL 不可)、
//       size = 出力。成功時だけ FIRM.BIN の大きさ (バイト) を書く
// 戻り値: flash_store::Result (kOk = 成功、kNoCard / kNoFile / kBadFile / kFlashFail = 失敗の種類)
flash_store::Result stage_from_sd(file_sys::Fat32 &fs, std::uint8_t *buf, std::uint32_t &size);

// 退避領域の size バイトを内蔵 Flash へ書いてリセットする。割り込みを禁止し、途中の電源断で起動不能になる。
// stage_from_sd が kOk を返したあとにだけ呼ぶこと。
// 引数: size = stage_from_sd が返した FIRM.BIN の大きさ (バイト)
// 戻り値: なし (戻らない)
[[noreturn]] void apply(std::uint32_t size);

}  // namespace self_update

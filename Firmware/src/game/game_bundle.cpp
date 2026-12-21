// ゲームバンドルの検査・RAM への読み込み・実行。宣言は game_bundle.hpp。
#include "game_bundle.hpp"

#include <cstring>

#include "../chips/w25q16.hpp"
#include "../util/crc32.hpp"

namespace game {

namespace {

// -march に zifencei が無いので fence.i を命令語で直接発行する。ゲームのイメージを RAM へ書いたあと、
// 命令フェッチに反映させるために呼ぶ。
// 引数: なし
// 戻り値: なし
inline void sync_instruction_stream() { asm volatile(".word 0x0000100f" ::: "memory"); }

}  // namespace

bool GameBundle::init() {
    count_ = 0;
    BundleHeader h;
    chips::w25q16::read(kFlashBase, reinterpret_cast<std::uint8_t *>(&h), sizeof h);

    if (std::memcmp(h.magic, kMagic, sizeof kMagic) != 0) return false;
    if (util::crc32_update(0, &h, sizeof h - sizeof h.header_crc32) != h.header_crc32) return false;
    if (h.version != kFormatVersion || h.count == 0 || h.count > kMaxGames) return false;
    const std::uint32_t table_end = sizeof h + h.count * static_cast<std::uint32_t>(sizeof(GameEntry));
    if (h.total_size < table_end || h.total_size > kFlashSize) return false;

    chips::w25q16::read(kFlashBase + sizeof h, reinterpret_cast<std::uint8_t *>(entries_),
                        h.count * sizeof(GameEntry));

    // 各件がロード番地・RAM の大きさ・バンドルの範囲に収まり、エントリがイメージ内の偶数オフセットかを確認する
    for (unsigned i = 0; i < h.count; ++i) {
        GameEntry &e = entries_[i];
        e.name[kNameBytes - 1] = '\0';
        if (e.load_addr != kRamBase) return false;
        if (e.size == 0 || e.size > kRamSize || e.bss_size > kRamSize - e.size) return false;
        if (e.offset < table_end || e.offset > h.total_size || e.size > h.total_size - e.offset) return false;
        if (e.entry_offset >= e.size || (e.entry_offset & 1u)) return false;
    }
    count_ = h.count;
    return true;
}

bool GameBundle::load(unsigned index, GameEntryFn &entry) {
    if (index >= count_) return false;
    const GameEntry &e = entries_[index];

    std::uint8_t *dst = reinterpret_cast<std::uint8_t *>(static_cast<std::uintptr_t>(e.load_addr));
    chips::w25q16::read(kFlashBase + e.offset, dst, e.size);
    if (util::crc32_update(0, dst, e.size) != e.image_crc32) return false;

    std::memset(dst + e.size, 0, e.bss_size);
    sync_instruction_stream();
    entry = reinterpret_cast<GameEntryFn>(static_cast<std::uintptr_t>(e.load_addr + e.entry_offset));
    return true;
}

int GameBundle::run(unsigned index, const GameHostApi &api) {
    GameEntryFn entry = nullptr;
    if (!load(index, entry)) return -1;
    return entry(&api);
}

}  // namespace game

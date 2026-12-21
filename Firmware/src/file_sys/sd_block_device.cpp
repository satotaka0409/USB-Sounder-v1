// SdBlockDevice の実装。chips::sd_card の呼び出しに範囲チェックを足す。

#include "sd_block_device.hpp"

#include "../chips/sd_card.hpp"

namespace file_sys {

bool SdBlockDevice::init() {
    sectors_ = 0;
    if (!chips::sd_card::init().ok()) return false;
    sectors_ = chips::sd_card::sector_count();
    return sectors_ != 0;
}

bool SdBlockDevice::read_sector(std::uint32_t lba, std::uint8_t *buf) {
    return lba < sectors_ && chips::sd_card::read_block(lba, buf);
}

bool SdBlockDevice::write_sector(std::uint32_t lba, const std::uint8_t *buf) {
    return lba < sectors_ && chips::sd_card::write_block(lba, buf);
}

}  // namespace file_sys

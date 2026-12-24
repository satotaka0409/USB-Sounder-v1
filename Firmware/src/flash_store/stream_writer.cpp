// StreamWriter の実装 (PC から順に届く塊を外付け Flash へ書き、最後に検証する)。宣言は stream_writer.hpp。
#include "stream_writer.hpp"

#include <cstring>

#include "../chips/w25q16.hpp"
#include "../util/crc32.hpp"
#include "self_update.hpp"

namespace flash_store {

namespace {

// リトルエンディアンの 4 バイトを u32 に読む。
// 引数: p = 先頭 (4 バイト以上、NULL 不可)
// 戻り値: 読んだ値
std::uint32_t le32(const std::uint8_t *p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

// FONT / GAME の領域定義を返す。
// 引数: t = 書き込み先 (kFont / kGame)
// 戻り値: 領域 (kFont 以外はすべて kGame)
const Region &region_of(Target t) { return t == Target::kFont ? kFont : kGame; }

// 外付け Flash の [addr, addr + len) を読んで CRC32 を求める。
// 引数: addr = 先頭アドレス、len = バイト数、buf = 作業バッファ (kChunkBytes 以上)
// 戻り値: CRC32
std::uint32_t flash_crc(std::uint32_t addr, std::uint32_t len, std::uint8_t *buf) {
    std::uint32_t crc = 0;
    while (len > 0) {
        const std::uint32_t n = len < kChunkBytes ? len : kChunkBytes;
        chips::w25q16::read(addr, buf, n);
        crc = util::crc32_update(crc, buf, n);
        addr += n;
        len -= n;
    }
    return crc;
}

}  // namespace

std::uint32_t StreamWriter::max_bytes(Target target) {
    switch (target) {
    case Target::kFont: return kFont.size;
    case Target::kGame: return kGame.size;
    case Target::kFirm: return self_update::kMaxBytes;
    default: return 0;
    }
}

std::uint32_t StreamWriter::base() const {
    return target_ == Target::kFirm ? self_update::kStageBase : region_of(target_).base;
}

Result StreamWriter::begin(Target target, std::uint32_t total, std::uint32_t crc) {
    target_ = Target::kNone;
    const std::uint32_t min = target == Target::kFirm ? self_update::kMinBytes : kHeaderBytes + 1;
    if (target == Target::kNone || total < min || total > max_bytes(target)) return Result::kBadFile;
    target_ = target;
    total_ = total;
    crc_ = crc;
    rx_crc_ = 0;
    data_crc_ = 0;
    written_ = 0;
    return Result::kOk;
}

Result StreamWriter::write(std::uint32_t offset, const std::uint8_t *data, std::uint32_t len) {
    if (!active()) return Result::kBadFile;
    const std::uint32_t remaining = total_ - written_;
    if (offset != written_ || len != (remaining < kChunkBytes ? remaining : kChunkBytes)) {
        abort();
        return Result::kBadFile;
    }

    std::uint32_t skip = 0;  // 先頭の塊で後回しにするヘッダのバイト数
    if (offset == 0) {
        if (target_ == Target::kFirm) {
            if (le32(data) == 0xFFFFFFFFu) {  // リセットベクタが空 = 消去済みのイメージ
                abort();
                return Result::kBadFile;
            }
        } else {
            const Region &r = region_of(target_);
            if (!header_valid(r, data) || le32(data + r.total_off) != total_) {
                abort();
                return Result::kBadFile;
            }
            std::memcpy(header_, data, kHeaderBytes);
            skip = kHeaderBytes;
        }
    }

    const std::uint32_t addr = base() + offset;
    if (!chips::w25q16::erase_sector(addr) || !chips::w25q16::write(addr + skip, data + skip, len - skip)) {
        abort();
        return Result::kFlashFail;
    }
    rx_crc_ = util::crc32_update(rx_crc_, data, len);
    data_crc_ = util::crc32_update(data_crc_, data + skip, len - skip);
    written_ += len;
    return Result::kOk;
}

Result StreamWriter::finish(std::uint8_t *buf) {
    const Target t = target_;
    target_ = Target::kNone;
    if (t == Target::kNone || written_ != total_ || rx_crc_ != crc_) return Result::kBadFile;

    if (t == Target::kFirm) {
        return flash_crc(self_update::kStageBase, total_, buf) == crc_ ? Result::kOk : Result::kFlashFail;
    }
    const Region &r = region_of(t);
    const std::uint32_t data_crc = le32(header_ + r.crc_off);
    if (data_crc_ != data_crc) return Result::kBadFile;  // ヘッダとデータが食い違うファイル
    if (flash_crc(r.base + kHeaderBytes, total_ - kHeaderBytes, buf) != data_crc) return Result::kFlashFail;
    if (!chips::w25q16::write(r.base, header_, kHeaderBytes)) return Result::kFlashFail;
    return present(r) ? Result::kOk : Result::kFlashFail;
}

}  // namespace flash_store

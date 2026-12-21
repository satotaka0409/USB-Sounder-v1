#include "w25q16.hpp"

#include <cstddef>

#include "../board.hpp"
#include "../io/pins.hpp"
#include "../io/spi1.hpp"

namespace chips::w25q16 {
namespace {

// SD の CS が High であることを保証してから Flash を選択する (同時 Low 禁止)
void select() {
    io::hw::gpio_write(io::pins::kSdCsPort, io::pins::kSdCsPin, true);
    io::hw::gpio_write(io::pins::kFlashCsPort, io::pins::kFlashCsPin, false);
}

void deselect() {
    io::hw::gpio_write(io::pins::kFlashCsPort, io::pins::kFlashCsPin, true);
}

// 24bit アドレスを上位から送る
void send_addr(std::uint32_t addr) {
    io::spi1_transfer(static_cast<std::uint8_t>(addr >> 16));
    io::spi1_transfer(static_cast<std::uint8_t>(addr >> 8));
    io::spi1_transfer(static_cast<std::uint8_t>(addr));
}

// 書き込み・消去の前に必要。各命令の完了後に自動でクリアされる
void write_enable() {
    select();
    io::spi1_transfer(kCmdWriteEnable);
    deselect();
}

// ステータスレジスタのビジーが解除されるまで 1ms ごとに確認する
bool wait_ready(std::uint32_t timeout_ms) {
    for (std::uint32_t t = 0; t <= timeout_ms; ++t) {
        select();
        io::spi1_transfer(kCmdReadStatus1);
        const std::uint8_t sts = io::spi1_transfer(0xFF);
        deselect();
        if (!(sts & kStatusBusy)) return true;
        board::delay_ms(1);
    }
    return false;
}

// 1 ページ (最大 256 バイト) を書き込む。ページ境界をまたがないこと
bool page_program(std::uint32_t addr, const std::uint8_t *data, std::size_t len) {
    write_enable();
    select();
    io::spi1_transfer(kCmdPageProgram);
    send_addr(addr);
    io::spi1_write(data, len);
    deselect();
    return wait_ready(kPageProgramTimeoutMs);
}

}  // namespace

// 互換品を含め、対応メーカの 16Mbit 以上なら true
bool is_supported(const JedecId &id) {
    switch (id.manufacturer) {
        case kManufacturerWinbond:
        case kManufacturerGigaDevice:
        case kManufacturerMacronix:
        case kManufacturerXtx:
        case kManufacturerPuya:
        case kManufacturerBoya:
        case kManufacturerZbit:
            return id.capacity >= kCapacity16Mbit;
        default:
            return false;
    }
}

bool init(JedecId *id) {
    io::spi1_init(io::Spi1Clock::kPclkDiv8);  // 72MHz / 8 = 9MHz

    // パワーダウン状態から復帰させる
    select();
    io::spi1_transfer(kCmdReleasePowerDown);
    deselect();
    board::delay_ms(kPowerUpWaitMs);

    // JEDEC ID でチップを識別する
    JedecId got;
    select();
    io::spi1_transfer(kCmdJedecId);
    got.manufacturer = io::spi1_transfer(0xFF);
    got.memory_type = io::spi1_transfer(0xFF);
    got.capacity = io::spi1_transfer(0xFF);
    deselect();

    if (id) *id = got;
    return is_supported(got);
}

void read(std::uint32_t addr, std::uint8_t *data, std::size_t len) {
    select();
    io::spi1_transfer(kCmdRead);
    send_addr(addr);
    io::spi1_read(data, len);
    deselect();
}

// 4KB セクタ消去 (消去後は全ビットが 1)
bool erase_sector(std::uint32_t addr) {
    if (addr >= kCapacityBytes) return false;
    write_enable();
    select();
    io::spi1_transfer(kCmdSectorErase4k);
    send_addr(addr);
    deselect();
    return wait_ready(kSectorEraseTimeoutMs);
}

// 全消去。完了まで数秒〜数十秒かかる
bool erase_chip() {
    write_enable();
    select();
    io::spi1_transfer(kCmdChipErase);
    deselect();
    return wait_ready(kChipEraseTimeoutMs);
}

bool write(std::uint32_t addr, const std::uint8_t *data, std::size_t len) {
    if (addr > kCapacityBytes || len > kCapacityBytes - addr) return false;
    // ページ境界までの残りバイト数ごとに分割して書き込む
    while (len > 0) {
        const std::size_t room = kPageSize - (addr % kPageSize);
        const std::size_t n = len < room ? len : room;
        if (!page_program(addr, data, n)) return false;
        addr += static_cast<std::uint32_t>(n);
        data += n;
        len -= n;
    }
    return true;
}

}  // namespace chips::w25q16

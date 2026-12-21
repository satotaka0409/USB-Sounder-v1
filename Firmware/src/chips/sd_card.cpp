#include "sd_card.hpp"

#include "../board.hpp"
#include "../io/pins.hpp"
#include "../io/sd_detect.hpp"
#include "../io/spi1.hpp"

namespace chips::sd_card {
namespace {

// SPI1 は Flash と共有のため、Flash の CS を High にしてから SD を選択する
void select() {
    io::hw::gpio_write(io::pins::kFlashCsPort, io::pins::kFlashCsPin, true);  // Flash は必ず非選択
    io::hw::gpio_write(io::pins::kSdCsPort, io::pins::kSdCsPin, false);
    io::sd_detect::pulse_led(io::sd_detect::kAccessLedMs);  // 消灯は TIM2 が行う
}

void deselect() {
    io::hw::gpio_write(io::pins::kSdCsPort, io::pins::kSdCsPin, true);
    io::spi1_transfer(0xFF);  // カードの出力を解放するための追加クロック
}

// コマンド送信。R1 を返す (応答なしは 0xFF)。CS は呼び出し側で制御する。
std::uint8_t send_cmd(std::uint8_t cmd, std::uint32_t arg, std::uint8_t crc) {
    io::spi1_transfer(0xFF);
    const std::uint8_t frame[6] = {
        static_cast<std::uint8_t>(kCmdStartBits | cmd), static_cast<std::uint8_t>(arg >> 24),
        static_cast<std::uint8_t>(arg >> 16),           static_cast<std::uint8_t>(arg >> 8),
        static_cast<std::uint8_t>(arg),                 crc};
    io::spi1_write(frame, sizeof frame);

    std::uint8_t r1 = kR1NoResponse;
    for (unsigned i = 0; i < kResponseRetry && r1 == kR1NoResponse; ++i) r1 = io::spi1_transfer(0xFF);
    return r1;
}

// アプリケーションコマンド (ACMD)。CMD55 を前置して送る
std::uint8_t send_acmd(std::uint8_t cmd, std::uint32_t arg) {
    const std::uint8_t r1 = send_cmd(kCmd55AppCmd, 0, kCrcDummy);
    if (r1 > kR1Idle) return r1;
    return send_cmd(cmd, arg, kCrcDummy);
}

// 4 バイトをビッグエンディアンで読む (R7 / OCR 用)
std::uint32_t read_u32_be() {
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v = (v << 8) | io::spi1_transfer(0xFF);
    return v;
}

CardType g_type = CardType::kNone;  // init() で判定した種別

// SDHC/SDXC はブロック番号、それ以外はバイトアドレスで指定する
std::uint32_t block_arg(std::uint32_t lba) {
    return g_type == CardType::kSdhc ? lba : lba * kBlockSize;
}

// データ開始トークン (0xFE) を待つ
bool wait_token() {
    for (std::uint32_t i = 0; i < kBlockTimeoutPolls; ++i) {
        const std::uint8_t t = io::spi1_transfer(0xFF);
        if (t == kTokenReadStart) return true;
        if (t != 0xFF) return false;
    }
    return false;
}

// カードのビジー (DO=Low) が解除されるまで待つ
bool wait_not_busy() {
    for (std::uint32_t i = 0; i < kBlockTimeoutPolls; ++i) {
        if (io::spi1_transfer(0xFF) == 0xFF) return true;
    }
    return false;
}

}  // namespace

bool card_present() { return io::sd_detect::present(); }

bool take_removed() { return io::sd_detect::take_removed(); }

// SD_DET で未挿入なら SPI に触れず kNone。挿入なら SPI モードでカードを初期化し、種別 (SDv1 / SDv2 / SDHC) を判定する。失敗時は type が未検出のまま
Result init() {
    Result res;
    g_type = CardType::kNone;
    if (!card_present()) return res;

    io::spi1_init(io::Spi1Clock::kPclkDiv256);  // 初期化中は 400kHz 以下 (PCLK2 72MHz / 256 = 281kHz)

    // CS=High で 74 クロック以上送ってカードを SPI モードへ
    io::hw::gpio_write(io::pins::kSdCsPort, io::pins::kSdCsPin, true);
    io::hw::gpio_write(io::pins::kFlashCsPort, io::pins::kFlashCsPin, true);
    for (unsigned i = 0; i < kDummyClockBytes; ++i) io::spi1_transfer(0xFF);

    // CMD0 でアイドル状態にする
    select();
    if (send_cmd(kCmd0GoIdle, 0, kCrcCmd0) != kR1Idle) {
        deselect();
        return res;
    }

    // CMD8 の応答で SDv2 かどうかを判定する (v1 カードは不正コマンドとして応答)
    bool v2 = false;
    const std::uint8_t r8 = send_cmd(kCmd8SendIfCond, kCmd8Arg, kCrcCmd8);
    if (r8 == kR1Idle) {
        const std::uint32_t r7 = read_u32_be();
        if ((r7 & 0xFF) != kCmd8CheckPattern) {
            deselect();
            return res;
        }
        v2 = true;
    } else if (!(r8 & kR1IllegalCmd)) {
        deselect();
        return res;
    }

    // ACMD41 で初期化完了 (R1=0) を待つ
    bool ready = false;
    for (std::uint32_t ms = 0; ms < kInitTimeoutMs; ++ms) {
        if (send_acmd(kAcmd41SendOpCond, v2 ? kAcmd41HcsArg : 0) == kR1Ready) {
            ready = true;
            break;
        }
        board::delay_ms(1);
    }
    if (!ready) {
        deselect();
        return res;
    }

    // v2 の場合は OCR の CCS ビットで SDHC / SDXC を判別する
    res.type = v2 ? CardType::kSdV2 : CardType::kSdV1;
    if (v2 && send_cmd(kCmd58ReadOcr, 0, kCrcDummy) == kR1Ready) {
        if (read_u32_be() & kOcrCcs) res.type = CardType::kSdhc;
    }
    deselect();

    g_type = res.type;
    io::spi1_init(io::Spi1Clock::kPclkDiv4);  // 初期化後は高速化 (72MHz / 4 = 18MHz。SPI モードの上限 25MHz 以下)
    return res;
}

// 1 セクタ読み出し (CMD17)
bool read_block(std::uint32_t lba, std::uint8_t *buf) {
    if (g_type == CardType::kNone || !card_present()) return false;
    select();
    bool ok = false;
    if (send_cmd(kCmd17ReadSingle, block_arg(lba), kCrcDummy) == kR1Ready && wait_token()) {
        io::spi1_read(buf, kBlockSize);
        io::spi1_transfer(0xFF);  // CRC (読み捨て)
        io::spi1_transfer(0xFF);
        ok = true;
    }
    deselect();
    return ok;
}

// 1 セクタ書き込み (CMD24)
bool write_block(std::uint32_t lba, const std::uint8_t *buf) {
    if (g_type == CardType::kNone || !card_present()) return false;
    select();
    bool ok = false;
    if (send_cmd(kCmd24WriteSingle, block_arg(lba), kCrcDummy) == kR1Ready) {
        io::spi1_transfer(0xFF);
        io::spi1_transfer(kTokenReadStart);
        io::spi1_write(buf, kBlockSize);
        io::spi1_transfer(0xFF);  // CRC (SPI モードでは無視される)
        io::spi1_transfer(0xFF);
        ok = (io::spi1_transfer(0xFF) & kDataRespMask) == kDataRespAccepted && wait_not_busy();
    }
    deselect();
    return ok;
}

// CMD9 で CSD (16 バイト) を読み、容量をセクタ数に換算する
std::uint32_t sector_count() {
    if (g_type == CardType::kNone) return 0;
    std::uint8_t csd[16] = {};
    select();
    bool ok = false;
    if (send_cmd(kCmd9SendCsd, 0, kCrcDummy) == kR1Ready && wait_token()) {
        io::spi1_read(csd, sizeof csd);
        io::spi1_transfer(0xFF);
        io::spi1_transfer(0xFF);
        ok = true;
    }
    deselect();
    if (!ok) return 0;

    if ((csd[0] >> 6) == 1) {
        // CSD v2: 容量 = (C_SIZE + 1) * 512KB
        const std::uint32_t c_size = (static_cast<std::uint32_t>(csd[7] & 0x3F) << 16) |
                                     (static_cast<std::uint32_t>(csd[8]) << 8) | csd[9];
        return (c_size + 1) * 1024;
    }
    // CSD v1: 容量 = (C_SIZE + 1) * 2^(C_SIZE_MULT + 2) * 2^READ_BL_LEN バイト
    const unsigned read_bl_len = csd[5] & 0x0F;
    const std::uint32_t c_size = (static_cast<std::uint32_t>(csd[6] & 0x03) << 10) |
                                 (static_cast<std::uint32_t>(csd[7]) << 2) | (csd[8] >> 6);
    const unsigned mult = ((csd[9] & 0x03) << 1) | (csd[10] >> 7);
    const std::uint32_t blocks = (c_size + 1) << (mult + 2);
    return read_bl_len >= 9 ? blocks << (read_bl_len - 9) : blocks >> (9 - read_bl_len);
}

}  // namespace chips::sd_card

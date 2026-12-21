// 内蔵 Flash のファームウェア更新 (SD の FIRM.BIN → 外付け Flash の退避領域 → 内蔵 Flash)。宣言は self_update.hpp。
#include "self_update.hpp"

#include "../chips/w25q16.hpp"
#include "../io/mmio.hpp"
#include "../io/pins.hpp"
#include "../util/crc32.hpp"

namespace self_update {
namespace {

using flash_store::Result;

// ---- 内蔵 Flash (WCH FPEC) / SPI1 / GPIO のレジスタ。RAM 関数からは定数だけを使う ----
constexpr std::uintptr_t kFlashBase = 0x40022000;                // FPEC のレジスタ先頭
constexpr std::uintptr_t kFlKeyr = kFlashBase + 0x04;            // KEYR (ロック解除キーを書く)
constexpr std::uintptr_t kFlStatr = kFlashBase + 0x0C;           // STATR (ビジー等の状態)
constexpr std::uintptr_t kFlCtlr = kFlashBase + 0x10;            // CTLR (制御)
constexpr std::uintptr_t kFlAddr = kFlashBase + 0x14;            // ADDR (消去するページのアドレス)
constexpr std::uintptr_t kFlModeKeyr = kFlashBase + 0x24;        // MODEKEYR (高速書き込みモードのロック解除キー)
constexpr std::uint32_t kKey1 = 0x45670123;                      // KEYR / MODEKEYR に続けて書く 2 つのキー
constexpr std::uint32_t kKey2 = 0xCDEF89AB;
constexpr std::uint32_t kCtlrLock = 1u << 7;                     // CTLR.LOCK (通常のロック)
constexpr std::uint32_t kCtlrFlock = 1u << 15;                   // CTLR.FLOCK (高速書き込みモードのロック)
constexpr std::uint32_t kCtlrStrt = 1u << 6;                     // CTLR.STRT (ページ消去の開始)
constexpr std::uint32_t kCtlrPageEr = 1u << 17;                  // CTLR.PAGE_ER (256B ページ消去)
constexpr std::uint32_t kCtlrPagePg = 1u << 16;                  // CTLR.PAGE_PG (256B ページ書き込み)
constexpr std::uint32_t kCtlrPgStrt = 1u << 21;                  // CTLR.PGSTART (ページ書き込みの開始)
constexpr std::uint32_t kStatrBsy = 1u << 0;                     // STATR.BSY
constexpr std::uint32_t kStatrWrBsy = 1u << 1;                   // STATR.WR_BSY (バッファへの書き込み待ち)
constexpr std::uint32_t kInternalBase = 0x08000000;  // 0x00000000 のエイリアス
constexpr std::uint32_t kPageBytes = 256;                        // 内蔵 Flash の消去・書き込み単位 (バイト)

constexpr std::uintptr_t kSpi1Statr = 0x40013000 + 0x08;         // SPI1 STATR
constexpr std::uintptr_t kSpi1Datar = 0x40013000 + 0x0C;         // SPI1 DATAR
constexpr std::uint32_t kSpiRxne = 1u << 0;                      // 受信バッファ非空
constexpr std::uint32_t kSpiTxe = 1u << 1;                       // 送信バッファ空
// 外付け Flash の CS を操作するポートの BSHR (上位 16 ビットで Low、下位 16 ビットで High)
constexpr std::uintptr_t kFlashCsBshr = io::hw::gpio_base(io::pins::kFlashCsPort) + 0x10;
constexpr std::uint32_t kFlashCsHigh = 1u << io::pins::kFlashCsPin;         // BSHR に書くと CS が High
constexpr std::uint32_t kFlashCsLow = 1u << (io::pins::kFlashCsPin + 16);   // BSHR に書くと CS が Low

constexpr std::uintptr_t kPficCfgr = 0xE000E048;  // PFIC の CFGR
constexpr std::uint32_t kPficReset = 0xBEEF0080;  // boot_request.cpp と同じソフトウェアリセット

constexpr unsigned kRetry = 3;  // 内蔵 Flash の 1 ページの書き込みを試す最大回数

// 内蔵 Flash の書き換え中も動かすため .ramfunc セクション (RAM) に置く関数の属性。
// ループが memset / memcpy 等の呼び出しに置き換わらないよう no-tree-loop-distribute-patterns を付ける。
#define RAMFUNC __attribute__((section(".ramfunc"), noinline, used, \
                               optimize("O2", "no-tree-loop-distribute-patterns")))
// RAMFUNC から呼ぶ小関数用。呼び出し元に展開して Flash 上の関数を呼ばないようにする。
#define RAMINLINE __attribute__((always_inline)) inline

// 指定アドレスの 32 ビットレジスタ (メモリ) を volatile 参照として返す。
// 引数: a = アドレス
// 戻り値: そのアドレスの volatile な 32 ビット参照
RAMINLINE volatile std::uint32_t &r32(std::uintptr_t a) { return *reinterpret_cast<volatile std::uint32_t *>(a); }

// SPI1 で 1 バイト送信し、同時に受信した 1 バイトを返す (完了までビジー待ち)。
// 引数: tx = 送信するバイト
// 戻り値: 受信したバイト
RAMINLINE std::uint8_t spi_xfer(std::uint8_t tx) {
    while (!(r32(kSpi1Statr) & kSpiTxe)) {
    }
    r32(kSpi1Datar) = tx;
    while (!(r32(kSpi1Statr) & kSpiRxne)) {
    }
    return static_cast<std::uint8_t>(r32(kSpi1Datar));
}

// 外付け Flash から 256 バイト読む (SD の CS は呼び出し側で High 済み)。CS の Low/High も操作する。
// 引数: addr = 外付け Flash 上の読み出し開始アドレス、dst = 出力 (kPageBytes / 4 ワード、NULL 不可)
// 戻り値: なし
RAMINLINE void ext_read_page(std::uint32_t addr, std::uint32_t *dst) {
    r32(kFlashCsBshr) = kFlashCsLow;
    spi_xfer(chips::w25q16::kCmdRead);
    spi_xfer(static_cast<std::uint8_t>(addr >> 16));
    spi_xfer(static_cast<std::uint8_t>(addr >> 8));
    spi_xfer(static_cast<std::uint8_t>(addr));
    for (unsigned i = 0; i < kPageBytes / 4; ++i) {
        std::uint32_t w = spi_xfer(0xFF);
        w |= static_cast<std::uint32_t>(spi_xfer(0xFF)) << 8;
        w |= static_cast<std::uint32_t>(spi_xfer(0xFF)) << 16;
        w |= static_cast<std::uint32_t>(spi_xfer(0xFF)) << 24;
        dst[i] = w;
    }
    r32(kFlashCsBshr) = kFlashCsHigh;
}

// 内蔵 Flash の 1 ページ (256B) を 消去 → 書き込み → 読み戻し。
// 引数: addr = 内蔵 Flash のページ先頭アドレス (kInternalBase 側のエイリアス、256 バイト境界)、
//       src = 書き込むデータ (kPageBytes / 4 ワード、NULL 不可)
// 戻り値: true = 読み戻しが一致した、false = 不一致
RAMINLINE bool int_write_page(std::uint32_t addr, const std::uint32_t *src) {
    r32(kFlCtlr) |= kCtlrPageEr;
    r32(kFlAddr) = addr;
    r32(kFlCtlr) |= kCtlrStrt;
    while (r32(kFlStatr) & kStatrBsy) {
    }
    r32(kFlCtlr) &= ~kCtlrPageEr;

    r32(kFlCtlr) |= kCtlrPagePg;
    while (r32(kFlStatr) & (kStatrBsy | kStatrWrBsy)) {
    }
    for (unsigned i = 0; i < kPageBytes / 4; ++i) {
        r32(addr + i * 4) = src[i];
        while (r32(kFlStatr) & kStatrWrBsy) {
        }
    }
    r32(kFlCtlr) |= kCtlrPgStrt;
    while (r32(kFlStatr) & kStatrBsy) {
    }
    r32(kFlCtlr) &= ~kCtlrPagePg;

    for (unsigned i = 0; i < kPageBytes / 4; ++i) {
        if (r32(addr + i * 4) != src[i]) return false;
    }
    return true;
}

// 内蔵 Flash を書き換えるので、この関数と呼び先はすべて RAM 上に置く。失敗してもリセットするしかない。
// 割り込みを禁止し、退避領域の先頭から pages ページを内蔵 Flash の先頭へ順に書く (1 ページあたり最大 kRetry 回)。
// 最後にロックしてソフトウェアリセットする。
// 引数: pages = 書き込むページ数 (kPageBytes 単位)
// 戻り値: なし (戻らない)
RAMFUNC [[noreturn]] void ram_apply(std::uint32_t pages) {
    asm volatile("csrci mstatus, 8");  // MIE=0
    r32(kFlKeyr) = kKey1;
    r32(kFlKeyr) = kKey2;
    r32(kFlModeKeyr) = kKey1;
    r32(kFlModeKeyr) = kKey2;

    std::uint32_t page[kPageBytes / 4];
    for (std::uint32_t p = 0; p < pages; ++p) {
        ext_read_page(kStageBase + p * kPageBytes, page);
        for (unsigned t = 0; t < kRetry; ++t) {
            if (int_write_page(kInternalBase + p * kPageBytes, page)) break;
        }
    }

    r32(kFlCtlr) |= kCtlrFlock;
    r32(kFlCtlr) |= kCtlrLock;
    r32(kPficCfgr) = kPficReset;
    while (true) {
    }
}

// リトルエンディアンの 4 バイトを u32 に読む。
// 引数: p = 先頭 (4 バイト以上、NULL 不可)
// 戻り値: 読んだ値
std::uint32_t le32(const std::uint8_t *p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

}  // namespace

Result stage_from_sd(file_sys::Fat32 &fs, std::uint8_t *buf, std::uint32_t &size) {
    using flash_store::kChunkBytes;
    file_sys::File f;
    const file_sys::Error e = fs.open(kFile, file_sys::kOpenRead, f);
    if (e == file_sys::Error::kNotFound) return Result::kNoFile;
    if (e != file_sys::Error::kOk) return Result::kNoCard;

    const std::uint32_t total = f.size();
    if (total < kMinBytes || total > kMaxBytes) {
        f.close();
        return Result::kBadFile;
    }

    // 1. 先頭 (リセットベクタ) が空でないことと、全体の CRC32 を求める。書き込み用にもう一度読むので、あとで seek(0) する
    std::uint32_t n = 0;
    std::uint32_t crc = 0;
    for (std::uint32_t remaining = total, first = 1; remaining > 0; first = 0) {
        const std::uint32_t want = remaining < kChunkBytes ? remaining : kChunkBytes;
        if (f.read(buf, want, n) != file_sys::Error::kOk || n != want) {
            f.close();
            return Result::kNoCard;
        }
        if (first && le32(buf) == 0xFFFFFFFFu) {
            f.close();
            return Result::kBadFile;
        }
        crc = util::crc32_update(crc, buf, want);
        remaining -= want;
    }

    // 2. 外付け Flash の退避領域へ書く
    for (std::uint32_t off = 0; off < total; off += chips::w25q16::kSectorSize) {
        if (!chips::w25q16::erase_sector(kStageBase + off)) {
            f.close();
            return Result::kFlashFail;
        }
    }
    if (f.seek(0) != file_sys::Error::kOk) {
        f.close();
        return Result::kNoCard;
    }
    std::uint32_t addr = kStageBase;
    for (std::uint32_t remaining = total; remaining > 0;) {
        const std::uint32_t want = remaining < kChunkBytes ? remaining : kChunkBytes;
        if (f.read(buf, want, n) != file_sys::Error::kOk || n != want) {
            f.close();
            return Result::kNoCard;
        }
        if (!chips::w25q16::write(addr, buf, want)) {
            f.close();
            return Result::kFlashFail;
        }
        addr += want;
        remaining -= want;
    }
    f.close();

    // 3. 読み戻して照合する
    std::uint32_t back = 0;
    addr = kStageBase;
    for (std::uint32_t remaining = total; remaining > 0;) {
        const std::uint32_t want = remaining < kChunkBytes ? remaining : kChunkBytes;
        chips::w25q16::read(addr, buf, want);
        back = util::crc32_update(back, buf, want);
        addr += want;
        remaining -= want;
    }
    if (back != crc) return Result::kFlashFail;
    size = total;
    return Result::kOk;
}

void apply(std::uint32_t size) {
    ram_apply((size + kPageBytes - 1) / kPageBytes);
}

}  // namespace self_update

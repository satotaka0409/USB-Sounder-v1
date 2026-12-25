// io::UsbHs の実装 (CH32V307 内蔵 USBHS デバイスコントローラのレジスタ操作と割り込み処理)。
#include "usb_hs.hpp"

#include <cstddef>
#include <cstring>
#include <new>

#include "../board.hpp"
#include "mmio.hpp"

// レジスタ配置・ビット定義・クロック設定は WCH 公式サンプル
// (openwch/ch32v307 EVT/EXAM/USB/USBHS/DEVICE/CH372Device, ch32v30x.h / ch32v30x_usb.h / ch32v30x_rcc.c) に基づく
namespace io {

namespace {

using hw::reg;

constexpr std::uintptr_t kUsbHsBase = 0x40023400;

// USBHS (内蔵 USB 480Mbps デバイスコントローラ) のレジスタ構造体 (kUsbHsBase に重ねて使う)。
// 各メンバの先頭アドレスは static_assert で確認している。
struct Regs {
    volatile std::uint8_t control;       // 0x00: CONTROL (動作モード・D+ プルアップ・DMA 許可など)
    volatile std::uint8_t host_ctrl;     // 0x01: HOST_CTRL (PHY サスペンド制御)
    volatile std::uint8_t int_en;        // 0x02: INT_EN (割り込み許可)
    volatile std::uint8_t dev_ad;        // 0x03: デバイスアドレス
    volatile std::uint16_t frame_no;     // 0x04: フレーム番号
    volatile std::uint8_t suspend;
    volatile std::uint8_t reserved0;
    volatile std::uint8_t speed_type;
    volatile std::uint8_t mis_st;
    volatile std::uint8_t int_fg;        // 0x0A: INT_FG (割り込みフラグ。1 を書いてクリア)
    volatile std::uint8_t int_st;        // 0x0B: INT_ST (直近のトランザクションのトークン・EP 番号・トグル状態)
    volatile std::uint16_t rx_len;       // 0x0C: 直近に受信した OUT のバイト数
    volatile std::uint16_t reserved1;
    volatile std::uint32_t endp_config;  // 0x10: エンドポイントの有効ビット (bit n = EPn TX、bit n+16 = EPn RX)
    volatile std::uint32_t endp_type;    // 0x14: エンドポイントの等時指定ビット (配置は endp_config と同じ。1 = 等時)
    volatile std::uint32_t buf_mode;     // 0x18: バッファモード (reset_endpoints() で 0 にする)
    volatile std::uint32_t uep0_dma;     // 0x1C: EP0 の DMA バッファアドレス
    volatile std::uint32_t rx_dma[15];  // EP1〜15
    volatile std::uint32_t tx_dma[15];  // EP1〜15
    // 0x98: エンドポイントごとの最大パケットサイズ (EP0〜15、4 バイト間隔)
    struct {
        volatile std::uint16_t max_len;  // 最大パケットサイズ (OUT の受信上限)
        std::uint16_t reserved;
    } max_len[16];
    // 0xD8: エンドポイントごとの送信長と応答制御 (EP0〜15、4 バイト間隔)
    struct {
        volatile std::uint16_t tx_len;   // 送信バイト数
        volatile std::uint8_t tx_ctrl;   // IN の応答 (ACK / NAK / STALL) とデータトグル
        volatile std::uint8_t rx_ctrl;   // OUT の応答 (ACK / NAK / STALL) とデータトグル
    } ep[16];
};

static_assert(offsetof(Regs, endp_config) == 0x10);
static_assert(offsetof(Regs, uep0_dma) == 0x1C);
static_assert(offsetof(Regs, rx_dma) == 0x20);
static_assert(offsetof(Regs, tx_dma) == 0x5C);
static_assert(offsetof(Regs, max_len) == 0x98);
static_assert(offsetof(Regs, ep) == 0xD8);

// USBHS のレジスタ構造体への参照を返す。
// 引数: なし
// 戻り値: kUsbHsBase 上の Regs への参照
inline Regs &regs() { return *reinterpret_cast<Regs *>(kUsbHsBase); }

// mstatus.MIE を落として元の値を返す / 戻す (write() と ISR の排他用)
// 引数: なし
// 戻り値: 割り込みを止める前の mstatus の値 (bit3 = MIE)。irq_restore() へ渡す
inline std::uint32_t irq_disable() {
    std::uint32_t prev;
    asm volatile("csrrci %0, mstatus, 8" : "=r"(prev)::"memory");
    return prev;
}

// irq_disable() で止めた割り込みを、止める前に許可されていた場合だけ許可に戻す。
// 引数: prev = irq_disable() の戻り値
// 戻り値: なし
inline void irq_restore(std::uint32_t prev) {
    if (prev & 8) asm volatile("csrsi mstatus, 8" ::: "memory");
}

// CONTROL
constexpr std::uint8_t kUcSpeedHigh = 0x20;  // ハイスピードで動作
constexpr std::uint8_t kUcDevPuEn = 0x10;    // D+ プルアップ有効 (接続)
constexpr std::uint8_t kUcIntBusy = 0x08;    // 割り込みフラグが残っている間は自動で NAK
constexpr std::uint8_t kUcResetSie = 0x04;   // SIE をリセット
constexpr std::uint8_t kUcClrAll = 0x02;     // FIFO・割り込みフラグをクリア
constexpr std::uint8_t kUcDmaEn = 0x01;      // DMA と USB 割り込みを許可
// HOST_CTRL
constexpr std::uint8_t kUhPhySuspendM = 0x10;  // PHY のサスペンド制御ビット (init() で 1 にする)
// INT_EN
constexpr std::uint8_t kUieSetupAct = 0x20;  // SETUP 受信
constexpr std::uint8_t kUieSuspend = 0x04;   // サスペンド
constexpr std::uint8_t kUieTransfer = 0x02;  // 転送完了
constexpr std::uint8_t kUieBusRst = 0x01;    // バスリセット
// INT_FG
constexpr std::uint8_t kUifSetupAct = 0x20;
constexpr std::uint8_t kUifSuspend = 0x04;
constexpr std::uint8_t kUifTransfer = 0x02;
constexpr std::uint8_t kUifBusRst = 0x01;
// INT_ST
constexpr std::uint8_t kUisTogOk = 0x40;     // 受信したデータトグルが期待どおり
constexpr std::uint8_t kUisTokenMask = 0x30; // トークン種別のマスク
constexpr std::uint8_t kUisTokenOut = 0x00;
constexpr std::uint8_t kUisTokenIn = 0x20;
constexpr std::uint8_t kUisEndpMask = 0x0F;  // エンドポイント番号のマスク
// UEPn_TX_CTRL / RX_CTRL (ビット配置は TX / RX で共通)
constexpr std::uint8_t kTogData1 = 0x08;     // データトグル (1 = DATA1)
constexpr std::uint8_t kResMask = 0x03;      // 応答種別のマスク
constexpr std::uint8_t kResAck = 0x00;
constexpr std::uint8_t kResNak = 0x02;
constexpr std::uint8_t kResStall = 0x03;

// ENDP_CONFIG / ENDP_TYPE のビット位置 (TX は bit n、RX は bit n + 16)。
// 引数: n = エンドポイント番号 (1〜kMaxEndpoint)
// 戻り値: そのエンドポイントの TX / RX 側のビットマスク (kTxType / kRxType は等時指定ビット)
constexpr std::uint32_t kTxEn(unsigned n) { return 1u << n; }
constexpr std::uint32_t kRxEn(unsigned n) { return 1u << (n + 16); }
constexpr std::uint32_t kTxType(unsigned n) { return 1u << n; }  // 1 = 等時
constexpr std::uint32_t kRxType(unsigned n) { return 1u << (n + 16); }

// RCC
constexpr std::uintptr_t kRccCtlr = hw::kRcc + 0x00;   // RCC_CTLR (HSE の起動・安定フラグ)
constexpr std::uintptr_t kRccCfgr2 = hw::kRcc + 0x2C;  // RCC_CFGR2 (USBHS PLL・PHY クロックの設定)
constexpr std::uint32_t kCtlrHseOn = 1u << 16;   // RCC_CTLR: HSE 起動
constexpr std::uint32_t kCtlrHseRdy = 1u << 17;  // RCC_CTLR: HSE 安定
constexpr std::uint32_t kAhbUsbHs = 1u << 11;    // kRccAhbEnr の USBHS クロック許可

// 基準クロック (HSE) と USB PHY PLL の設定。USBHS 用 PLL の入力は 4 / 8MHz などが必要
constexpr unsigned kHseMhz = 8;
static_assert(kHseMhz == 8 || kHseMhz == 16, "HSE は 8MHz か 16MHz");
constexpr std::uint32_t kUsbHsDivCode = 1;                       // 1/2 分周 (RCC_USBPLL_Div2)
constexpr std::uint32_t kUsbHsRefCode = kHseMhz == 8 ? 1 : 2;    // 4MHz (8MHz/2) か 8MHz (16MHz/2)
constexpr std::uint32_t kCfgr2UsbMask = 0xFFu << 24;  // RCC_CFGR2 の USBHS 関連ビット (bit31:24)
constexpr std::uint32_t kCfgr2UsbHs = (kUsbHsDivCode << 24)      // USBHS PLL 入力分周 (HSE 選択は bit27 = 0)
                                      | (kUsbHsRefCode << 28)    // PLL 基準クロック
                                      | (1u << 30)               // PHY の PLL を有効化
                                      | (1u << 31);              // 48MHz クロックは PHY から

// PFIC
constexpr std::uintptr_t kPficIenr3 = 0xE000E108;  // IRQ 64〜95 の許可
constexpr unsigned kIrqUsbHs = 85;  // USBHS の割り込み番号 (IENR3 の bit21)

}  // namespace

UsbHs &UsbHs::instance() {
    // 破棄しない静的領域に作る (関数内 static のオブジェクトだと、デストラクタの atexit 登録で __dso_handle が要る)
    alignas(UsbHs) static std::uint8_t storage[sizeof(UsbHs)];
    static UsbHs *inst = new (storage) UsbHs();
    return *inst;
}

void UsbHs::reset_endpoints() {
    Regs &r = regs();
    r.endp_config = 0;
    r.endp_type = 0;
    r.buf_mode = 0;
    for (unsigned i = 0; i <= kMaxEndpoint; ++i) {
        tx_busy_[i] = false;
        tx_iso_[i] = false;
        rx_iso_[i] = false;
        tx_cur_[i] = 0;
        rx_cur_[i] = 0;
        tx_pending_[i] = false;
    }
    // EP0 は常に有効。DMA バッファは SETUP / データ / ステータスで共用する
    r.max_len[0].max_len = usb::kEp0Size;
    r.uep0_dma = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(ep0_buf_));
    r.ep[0].tx_len = 0;
    r.ep[0].tx_ctrl = kResNak;
    r.ep[0].rx_ctrl = kResAck;
}

bool UsbHs::init(usb::UsbPortListener *listener) {
    listener_ = listener;

    // HSE を起動する (システムクロックは変えない。PHY の PLL 基準にだけ使う)
    reg(kRccCtlr) |= kCtlrHseOn;
    std::uint32_t spin = hw::kSpinLimit;
    while (!(reg(kRccCtlr) & kCtlrHseRdy)) {
        if (--spin == 0) return false;
    }

    // USBHS 用 PLL (HSE 基準) と PHY の 48MHz クロックを設定し、USBHS のクロックを許可する
    reg(kRccCfgr2) = (reg(kRccCfgr2) & ~kCfgr2UsbMask) | kCfgr2UsbHs;
    reg(hw::kRccAhbEnr) |= kAhbUsbHs;
    board::delay_ms(1);  // PHY の PLL 安定待ち

    // SIE をリセットしてから、ハイスピード・DMA・割り込みを設定する
    Regs &r = regs();
    r.control = kUcClrAll | kUcResetSie;
    board::delay_ms(1);
    r.control = 0;
    r.host_ctrl = kUhPhySuspendM;
    r.control = kUcDmaEn | kUcIntBusy | kUcSpeedHigh;  // まだ D+ プルアップはしない (connect() で行う)
    r.int_en = kUieSetupAct | kUieTransfer | kUieBusRst | kUieSuspend;
    reset_endpoints();

    reg(kPficIenr3) = 1u << (kIrqUsbHs - 64);
    return true;
}

void UsbHs::connect() { regs().control |= kUcDevPuEn; }

void UsbHs::disconnect() { regs().control &= static_cast<std::uint8_t>(~kUcDevPuEn); }

void UsbHs::set_address(std::uint8_t address) { regs().dev_ad = address; }

bool UsbHs::open_endpoint(std::uint8_t ep, usb::EpType type, std::uint16_t mps) {
    const unsigned n = ep & 0x0F;
    if (n < 1 || n > kMaxEndpoint || mps > kEpBufSize) return false;
    const bool iso = type == usb::EpType::kIsochronous;
    Regs &r = regs();

    if (usb::ep_is_in(ep)) {
        r.endp_config |= kTxEn(n);
        r.endp_type = iso ? (r.endp_type | kTxType(n)) : (r.endp_type & ~kTxType(n));
        tx_cur_[n] = 0;
        tx_pending_[n] = false;
        r.tx_dma[n - 1] = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(tx_buf_[n][0]));
        r.ep[n].tx_len = 0;
        r.ep[n].tx_ctrl = kResNak;
        tx_iso_[n] = iso;
        tx_busy_[n] = false;
    } else {
        r.endp_config |= kRxEn(n);
        r.endp_type = iso ? (r.endp_type | kRxType(n)) : (r.endp_type & ~kRxType(n));
        rx_cur_[n] = 0;
        r.rx_dma[n - 1] = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(rx_buf_[n][0]));
        r.max_len[n].max_len = mps;
        r.ep[n].rx_ctrl = kResAck;
        rx_iso_[n] = iso;
    }
    return true;
}

void UsbHs::close_endpoint(std::uint8_t ep) {
    const unsigned n = ep & 0x0F;
    if (n < 1 || n > kMaxEndpoint) return;
    Regs &r = regs();
    if (usb::ep_is_in(ep)) {
        r.endp_config &= ~kTxEn(n);
        r.ep[n].tx_ctrl = kResNak;
        tx_busy_[n] = false;
        tx_pending_[n] = false;
    } else {
        r.endp_config &= ~kRxEn(n);
        r.ep[n].rx_ctrl = kResNak;
    }
}

bool UsbHs::write(std::uint8_t ep, const std::uint8_t *data, std::uint16_t len) {
    const unsigned n = ep & 0x0F;
    if (!usb::ep_is_in(ep) || n > kMaxEndpoint) return false;
    Regs &r = regs();

    if (n == 0) {
        if (len > usb::kEp0Size || tx_busy_[0]) return false;
        if (len) std::memcpy(ep0_buf_, data, len);
        start_tx(0, len);
        return true;
    }
    if (len > kEpBufSize || !(r.endp_config & kTxEn(n))) return false;

    // ISR とのレースを避けるため、フラグ判定から面の確定までを割り込み禁止で行う
    const std::uint32_t saved = irq_disable();
    bool ok = true;
    if (!tx_busy_[n]) {
        if (len) std::memcpy(tx_buf_[n][tx_cur_[n]], data, len);
        start_tx(n, len);
    } else if (!tx_pending_[n]) {
        if (len) std::memcpy(tx_buf_[n][tx_cur_[n] ^ 1], data, len);
        tx_pending_len_[n] = len;
        tx_pending_[n] = true;
    } else {
        ok = false;
    }
    irq_restore(saved);
    return ok;
}

void UsbHs::start_tx(unsigned ep, std::uint16_t len) {
    Regs &r = regs();
    if (ep != 0) {
        r.tx_dma[ep - 1] = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(tx_buf_[ep][tx_cur_[ep]]));
    }
    tx_busy_[ep] = true;
    r.ep[ep].tx_len = len;
    r.ep[ep].tx_ctrl = static_cast<std::uint8_t>((r.ep[ep].tx_ctrl & ~kResMask) | kResAck);
}

void UsbHs::stall(std::uint8_t ep) {
    const unsigned n = ep & 0x0F;
    if (n > kMaxEndpoint) return;
    Regs &r = regs();
    if (usb::ep_is_in(ep)) {
        r.ep[n].tx_ctrl = static_cast<std::uint8_t>((r.ep[n].tx_ctrl & ~kResMask) | kResStall);
    } else {
        r.ep[n].rx_ctrl = static_cast<std::uint8_t>((r.ep[n].rx_ctrl & ~kResMask) | kResStall);
    }
}

// SETUP を受信した。EP0 の送受信を DATA1 から始め直し、リスナーへ渡す
void UsbHs::on_setup() {
    Regs &r = regs();
    r.ep[0].tx_ctrl = kTogData1 | kResNak;
    r.ep[0].rx_ctrl = kTogData1 | kResAck;  // IN データステージ後のステータス (ゼロ長 OUT) も受けられるようにする
    tx_busy_[0] = false;

    usb::SetupPacket s;
    std::memcpy(&s, ep0_buf_, sizeof s);
    if (listener_) listener_->on_setup(s);
}

void UsbHs::on_token_in(unsigned ep) {
    if (ep > kMaxEndpoint) return;
    Regs &r = regs();
    // 次の write() まで NAK に戻す。等時以外はデータトグルを反転する
    std::uint8_t ctrl = static_cast<std::uint8_t>((r.ep[ep].tx_ctrl & ~kResMask) | kResNak);
    if (ep == 0 || !tx_iso_[ep]) ctrl ^= kTogData1;
    r.ep[ep].tx_ctrl = ctrl;
    tx_busy_[ep] = false;
    if (ep != 0 && tx_pending_[ep]) {
        // 待機していた反対面をすぐ送信する (コールバック内の write() は次の予約になる)
        tx_cur_[ep] ^= 1;
        tx_pending_[ep] = false;
        start_tx(ep, tx_pending_len_[ep]);
    }
    if (listener_) listener_->on_in_complete(static_cast<std::uint8_t>(usb::kEpDirIn | ep));
}

void UsbHs::on_token_out(unsigned ep, std::uint8_t status) {
    if (ep > kMaxEndpoint) return;
    Regs &r = regs();
    const std::uint16_t len = r.rx_len;
    if (ep == 0) {
        r.ep[0].rx_ctrl ^= kTogData1;
        if (listener_) listener_->on_out_complete(0, ep0_buf_, len);
        return;
    }
    if (!rx_iso_[ep]) {
        if (!(status & kUisTogOk)) return;  // 再送などでトグルが合わないパケットは捨てる
        r.ep[ep].rx_ctrl ^= kTogData1;
    }
    // 受信済みの面を渡し、次のパケットは反対面へ受ける
    const std::uint8_t *done = rx_buf_[ep][rx_cur_[ep]];
    rx_cur_[ep] ^= 1;
    r.rx_dma[ep - 1] = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(rx_buf_[ep][rx_cur_[ep]]));
    if (listener_) listener_->on_out_complete(static_cast<std::uint8_t>(ep), done, len);
}

void UsbHs::handle_irq() {
    // 1 回の呼び出しで処理するのは 1 種類だけ (転送完了 > SETUP > バスリセット > サスペンドの優先順)。
    // どれにも当たらないフラグはまとめて消す
    Regs &r = regs();
    const std::uint8_t flag = r.int_fg;
    const std::uint8_t status = r.int_st;

    if (flag & kUifTransfer) {
        const unsigned ep = status & kUisEndpMask;
        switch (status & kUisTokenMask) {
        case kUisTokenIn:
            on_token_in(ep);
            break;
        case kUisTokenOut:
            on_token_out(ep, status);
            break;
        default:
            break;
        }
        r.int_fg = kUifTransfer;
    } else if (flag & kUifSetupAct) {
        on_setup();
        r.int_fg = kUifSetupAct;
    } else if (flag & kUifBusRst) {
        r.dev_ad = 0;
        reset_endpoints();
        r.int_fg = kUifBusRst;
        if (listener_) listener_->on_bus_reset();
    } else if (flag & kUifSuspend) {
        r.int_fg = kUifSuspend;
    } else {
        r.int_fg = flag;
    }
}

}  // namespace io

// startup.S の入口 (HPE + mret) から呼ばれる割り込みハンドラ (割り込みコンテキスト)。interrupt 属性は付けない。
// FPU は退避されないので float を使わない。UsbHs::handle_irq() を呼ぶだけ。
// 引数: なし
// 戻り値: なし
extern "C" void USBHS_IRQHandler() { io::UsbHs::instance().handle_irq(); }

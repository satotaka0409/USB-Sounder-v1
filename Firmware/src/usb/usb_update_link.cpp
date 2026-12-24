// UsbUpdateLink の実装 (BOS / MS OS 2.0 ディスクリプタ、バルクの要求の組み立てと応答)。
// 仕様: Microsoft OS 2.0 Descriptors Specification、.cursor/rules/USBConnect.mdc の「更新インターフェース」。

#include "usb_update_link.hpp"

#include <cstring>

namespace usb {

namespace {

constexpr std::uint16_t kMsOsDescriptorIndex = 7;  // MS OS 2.0 ディスクリプタセットを要求する wIndex
constexpr std::uint32_t kWindows81 = 0x06030000;   // dwWindowsVersion (Windows 8.1 以降)

// MS OS 2.0 ディスクリプタセットの各部の長さ (バイト)
constexpr std::uint16_t kSetHeader = 10;
constexpr std::uint16_t kConfigSubset = 8;
constexpr std::uint16_t kFunctionSubset = 8;
constexpr std::uint16_t kCompatibleId = 20;
constexpr char kPropName[] = "DeviceInterfaceGUIDs";                     // REG_MULTI_SZ のプロパティ名
constexpr char kGuid[] = "{90070DC4-4D8F-45FA-B075-49C4C301B515}";      // PC アプリが開くインターフェース GUID
constexpr std::uint16_t kPropNameBytes = sizeof(kPropName) * 2;         // UTF-16、終端 NUL 込み
constexpr std::uint16_t kPropDataBytes = (sizeof(kGuid) + 1) * 2;       // UTF-16、終端 NUL x 2 (MULTI_SZ)
constexpr std::uint16_t kRegProperty = 10 + kPropNameBytes + kPropDataBytes;

static_assert(kSetHeader + kConfigSubset + kFunctionSubset + kCompatibleId + kRegProperty ==
                  UsbUpdateLink::kMsOsBytes,
              "MS OS 2.0 descriptor set size");

// BOS: ヘッダ + USB 2.0 拡張 (LPM なし) + MS OS 2.0 プラットフォーム能力
constexpr std::uint8_t kBos[] = {
    5, kDescBos, USB_LE16(UsbUpdateLink::kBosBytes), 2,
    7, kDescDeviceCapability, 0x02, USB_LE32(0x00000000),
    28, kDescDeviceCapability, 0x05, 0x00,
    // MS OS 2.0 のプラットフォーム UUID {D8DD60DF-4589-4CC7-9CD2-659D9E648A9F}
    0xDF, 0x60, 0xDD, 0xD8, 0x89, 0x45, 0xC7, 0x4C, 0x9C, 0xD2, 0x65, 0x9D, 0x9E, 0x64, 0x8A, 0x9F,
    USB_LE32(kWindows81), USB_LE16(UsbUpdateLink::kMsOsBytes), UsbUpdateLink::kVendorCode, 0,
};
static_assert(sizeof(kBos) == UsbUpdateLink::kBosBytes, "BOS size");

// v の下位 16 ビットをリトルエンディアンで p へ書き、次の書き込み位置を返す。
// 引数: p = 書き込み先 (出力。2 バイト以上)、v = 値
// 戻り値: p + 2
std::uint8_t *put16(std::uint8_t *p, std::uint32_t v) {
    p[0] = static_cast<std::uint8_t>(v);
    p[1] = static_cast<std::uint8_t>(v >> 8);
    return p + 2;
}

// v をリトルエンディアンで p へ書き、次の書き込み位置を返す。
// 引数: p = 書き込み先 (出力。4 バイト以上)、v = 値
// 戻り値: p + 4
std::uint8_t *put32(std::uint8_t *p, std::uint32_t v) { return put16(put16(p, v), v >> 16); }

// ASCII 文字列を終端 NUL 込みで UTF-16LE にして p へ書き、次の書き込み位置を返す。
// 引数: p = 書き込み先 (出力。(strlen + 1) x 2 バイト以上)、s = 文字列 (NULL 不可)
// 戻り値: 書き終えた次の位置
std::uint8_t *put_utf16(std::uint8_t *p, const char *s) {
    do {
        p = put16(p, static_cast<std::uint8_t>(*s));
    } while (*s++);
    return p;
}

}  // namespace

UsbUpdateLink::UsbUpdateLink(std::uint8_t itf) {
    std::uint8_t *p = msos_;
    // セットヘッダ
    p = put16(p, kSetHeader);
    p = put16(p, 0x00);
    p = put32(p, kWindows81);
    p = put16(p, kMsOsBytes);
    // 構成サブセット (構成インデックス 0)
    p = put16(p, kConfigSubset);
    p = put16(p, 0x01);
    *p++ = 0;
    *p++ = 0;
    p = put16(p, kMsOsBytes - kSetHeader);
    // 機能サブセット (このインターフェースだけに WinUSB を割り当てる)
    p = put16(p, kFunctionSubset);
    p = put16(p, 0x02);
    *p++ = itf;
    *p++ = 0;
    p = put16(p, kMsOsBytes - kSetHeader - kConfigSubset);
    // 互換 ID "WINUSB"
    p = put16(p, kCompatibleId);
    p = put16(p, 0x03);
    std::memset(p, 0, 16);
    std::memcpy(p, "WINUSB", 6);
    p += 16;
    // レジストリプロパティ DeviceInterfaceGUIDs (REG_MULTI_SZ = 7)
    p = put16(p, kRegProperty);
    p = put16(p, 0x04);
    p = put16(p, 7);
    p = put16(p, kPropNameBytes);
    p = put_utf16(p, kPropName);
    p = put16(p, kPropDataBytes);
    p = put_utf16(p, kGuid);
    put16(p, 0);
}

const std::uint8_t *UsbUpdateLink::bos_descriptor(std::uint16_t &len) {
    len = sizeof kBos;
    return kBos;
}

bool UsbUpdateLink::on_control_in(const SetupPacket &s, const std::uint8_t *&data, std::uint16_t &len) {
    if (s.type() != kReqTypeVendor || s.request != kVendorCode || s.index != kMsOsDescriptorIndex) return false;
    data = msos_;
    len = kMsOsBytes;
    return true;
}

void UsbUpdateLink::reset_rx() {
    rx_len_ = 0;
    bad_ = false;
    ready_ = false;
}

void UsbUpdateLink::on_configured(UsbPort &port, bool configured) {
    port_ = &port;
    reset_rx();
    tx_busy_ = false;
    if (configured) {
        port.open_endpoint(kEpOut, EpType::kBulk, kMaxPacket);
        port.open_endpoint(kEpIn, EpType::kBulk, kMaxPacket);
    } else if (configured_) {
        port.close_endpoint(kEpOut);
        port.close_endpoint(kEpIn);
    }
    configured_ = configured;
}

void UsbUpdateLink::on_clear_halt(UsbPort &port, std::uint8_t ep) {
    if (!configured_ || (ep != kEpOut && ep != kEpIn)) return;
    port.open_endpoint(ep, EpType::kBulk, kMaxPacket);
    if (ep == kEpOut) {
        if (!ready_) reset_rx();
    } else {
        tx_busy_ = false;
    }
}

void UsbUpdateLink::on_out_complete(const std::uint8_t *data, std::uint16_t len) {
    if (!configured_ || ready_) return;  // 処理中の要求があるあいだは捨てる
    std::uint32_t n = rx_len_;
    if (n + len > update::kMaxRequestBytes) {
        bad_ = true;
        ready_ = true;
        return;
    }
    std::memcpy(buf_ + n, data, len);
    n += len;
    rx_len_ = n;
    if (n >= update::kHeaderBytes) {
        const std::uint32_t want = update::kHeaderBytes + (buf_[2] | (buf_[3] << 8));
        if (n >= want || want > update::kMaxRequestBytes) {
            bad_ = n != want;
            ready_ = true;
            return;
        }
    }
    if (len < kMaxPacket) {  // 短いパケット = 転送の終わり。ヘッダの長さに届いていない
        bad_ = true;
        ready_ = true;
    }
}

void UsbUpdateLink::respond(const std::uint8_t *resp) {
    reset_rx();
    if (!configured_ || !port_) return;
    tx_busy_ = true;
    if (!port_->write(kEpIn, resp, update::kResponseBytes)) tx_busy_ = false;
}

}  // namespace usb

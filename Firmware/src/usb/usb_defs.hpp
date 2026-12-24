#pragma once

#include <cstdint>

// USB の共通定義 (USB 2.0 の標準リクエスト・ディスクリプタ)
// 名前空間 usb: SETUP パケット、リクエストコード、ディスクリプタタイプ、ディスクリプタ用の展開マクロ。
namespace usb {

constexpr std::uint8_t kEp0Size = 64;  // EP0 最大パケット (フルスピード / ハイスピード共通)
constexpr std::uint8_t kEpDirIn = 0x80;  // エンドポイントアドレスの方向ビット (bit7 = IN)

// エンドポイントアドレスが IN (デバイス → ホスト) か判定する。
// 引数: ep = エンドポイントアドレス (bit7 = 方向 IN)
// 戻り値: true = IN、false = OUT
constexpr bool ep_is_in(std::uint8_t ep) { return (ep & kEpDirIn) != 0; }

// エンドポイントの転送タイプ (bmAttributes の下位 2bit)
enum class EpType : std::uint8_t { kControl = 0, kIsochronous = 1, kBulk = 2, kInterrupt = 3 };

// SETUP パケット (8 バイト、USB 2.0 の 9.3 節)。
// 各フィールドは bmRequestType / bRequest / wValue / wIndex / wLength に対応する
struct SetupPacket {
    std::uint8_t request_type;  // bmRequestType (bit7 = 方向、bit6..5 = タイプ、bit4..0 = 宛先)
    std::uint8_t request;       // bRequest
    std::uint16_t value;        // wValue
    std::uint16_t index;        // wIndex
    std::uint16_t length;       // wLength (データステージの最大バイト数)

    // データステージの方向。
    // 引数: なし
    // 戻り値: true = デバイス → ホスト (IN)
    bool is_in() const { return (request_type & 0x80) != 0; }

    // リクエストのタイプ。
    // 引数: なし
    // 戻り値: 0 = 標準 (kReqTypeStandard)、1 = クラス、2 = ベンダ
    unsigned type() const { return (request_type >> 5) & 3; }

    // リクエストの宛先。
    // 引数: なし
    // 戻り値: 0 = デバイス、1 = インターフェース、2 = エンドポイント (kRecipient*)
    unsigned recipient() const { return request_type & 0x1F; }
};

// SetupPacket::type() の値
constexpr unsigned kReqTypeStandard = 0;
constexpr unsigned kReqTypeClass = 1;
constexpr unsigned kReqTypeVendor = 2;

// SetupPacket::recipient() の値
constexpr unsigned kRecipientDevice = 0;
constexpr unsigned kRecipientInterface = 1;
constexpr unsigned kRecipientEndpoint = 2;

// 標準リクエスト (bRequest)
enum StdRequest : std::uint8_t {
    kGetStatus = 0,
    kClearFeature = 1,
    kSetFeature = 3,
    kSetAddress = 5,
    kGetDescriptor = 6,
    kGetConfiguration = 8,
    kSetConfiguration = 9,
    kGetInterface = 10,
    kSetInterface = 11,
};

// ディスクリプタタイプ
enum DescType : std::uint8_t {
    kDescDevice = 1,
    kDescConfig = 2,
    kDescString = 3,
    kDescInterface = 4,
    kDescEndpoint = 5,
    kDescDeviceQualifier = 6,
    kDescInterfaceAssoc = 11,
    kDescBos = 0x0F,               // BOS (bcdUSB 0x0201 以上で読まれる)
    kDescDeviceCapability = 0x10,  // BOS の中のデバイス能力
    kDescCsInterface = 0x24,
    kDescCsEndpoint = 0x25,
};

constexpr std::uint16_t kLangIdEnglishUs = 0x0409;  // 言語 ID (文字列ディスクリプタ 0 で返す英語 (米国))

// 16bit 値のリトルエンディアン 2 バイト展開 (ディスクリプタ配列用)。
// 引数: v = 16bit の値 (定数式)
// 戻り値: 下位、上位の順の 2 個の uint8_t (カンマ区切りの式列)
#define USB_LE16(v) static_cast<std::uint8_t>((v) & 0xFF), static_cast<std::uint8_t>(((v) >> 8) & 0xFF)
// 32bit 値のリトルエンディアン 4 バイト展開 (ディスクリプタ配列用)。
// 引数: v = 32bit の値 (定数式)
// 戻り値: 下位から順の 4 個の uint8_t (カンマ区切りの式列)
#define USB_LE32(v) USB_LE16((v) & 0xFFFF), USB_LE16(((v) >> 16) & 0xFFFF)

}  // namespace usb

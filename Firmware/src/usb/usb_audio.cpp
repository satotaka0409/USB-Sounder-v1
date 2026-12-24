// UsbAudioDevice の実装 (UAC2 のディスクリプタ、AudioControl のクラスリクエスト、フィードバック / 録音パケットの送信)。
// 仕様: USB Audio Class 2.0 のディスクリプタ / リクエスト定義。

#include "usb_audio.hpp"

namespace usb {

namespace {

// エンティティ ID
constexpr std::uint8_t kIdClock = 1;
constexpr std::uint8_t kIdPlayIn = 2;   // 入力ターミナル (USB ストリーム)
constexpr std::uint8_t kIdFeature = 3;  // 再生系のフィーチャユニット
constexpr std::uint8_t kIdPlayOut = 4;  // 出力ターミナル (スピーカ)
constexpr std::uint8_t kIdCapIn = 5;    // 入力ターミナル (ライン入力)
constexpr std::uint8_t kIdCapOut = 6;   // 出力ターミナル (USB ストリーム)

// インターフェース番号
constexpr std::uint8_t kItfControl = 0;
constexpr std::uint8_t kItfPlayback = 1;
constexpr std::uint8_t kItfCapture = 2;
constexpr std::uint8_t kItfUpdate = UsbAudioDevice::kItfUpdate;  // 更新ツール用のベンダインターフェース

// クラス固有リクエスト (UAC2 の bRequest / コントロールセレクタ)
constexpr std::uint8_t kReqCur = 0x01;       // CUR
constexpr std::uint8_t kReqRange = 0x02;     // RANGE
constexpr std::uint8_t kCsSamFreq = 0x01;    // CS_SAM_FREQ_CONTROL (クロックソース)
constexpr std::uint8_t kCsClockValid = 0x02; // CS_CLOCK_VALID_CONTROL (クロックソース)
constexpr std::uint8_t kFuMute = 0x01;       // FU_MUTE_CONTROL (フィーチャユニット)
constexpr std::uint8_t kFuVolume = 0x02;     // FU_VOLUME_CONTROL (フィーチャユニット)

// 音量範囲 -90dB〜0dB、刻み 1dB (1/256 dB 単位)
constexpr std::int16_t kVolMin = -90 * 256;
constexpr std::int16_t kVolMax = 0;
constexpr std::int16_t kVolRes = 256;

constexpr std::uint16_t kVid = 0x1209;  // 仮の値 (製品化時に取得し直すこと)
constexpr std::uint16_t kPid = 0x0001;

constexpr std::uint16_t kAcTotal = 93;       // AudioControl のクラス固有ディスクリプタ (ヘッダ自身を含む) の合計長
constexpr std::uint16_t kConfigTotal = 335 + UsbUpdateLink::kItfDescBytes;  // 構成ディスクリプタ全体の長さ (wTotalLength)

// デバイスディスクリプタ (USB 2.0 の標準デバイスディスクリプタ)
// bcdUSB 2.01 で BOS (MS OS 2.0) を読ませる。bcdDevice は Windows が MS OS ディスクリプタの有無を
// VID/PID/bcdDevice ごとにキャッシュするので、BOS を足したときに 1.01 へ上げた
constexpr std::uint8_t kDeviceDesc[] = {
    18, kDescDevice,
    USB_LE16(0x0201),  // bcdUSB
    0xEF, 0x02, 0x01,  // Miscellaneous / Common / IAD
    kEp0Size,
    USB_LE16(kVid),
    USB_LE16(kPid),
    USB_LE16(0x0101),  // bcdDevice
    1, 2, 0,           // 製造元 / 製品名 / シリアル (文字列インデックス)
    1,                 // 構成数
};

// 録音 / 再生で共通のストリーミングインターフェース記述 (alt1 / alt2)
// AS_GENERAL: クラス固有 AS インターフェース (bTerminalLink = link、bFormatType = 1、PCM、2ch、L/R)
// AS_FORMAT: Format Type I (bSubslotSize = subslot バイト、bBitResolution = bits)
// AS_CS_EP: クラス固有の等時エンドポイント記述 (制御なし)
#define AS_GENERAL(link)                                                                      \
    16, kDescCsInterface, 0x01, (link), 0x00, 0x01, USB_LE32(0x00000001), 2, USB_LE32(0x3), 0
#define AS_FORMAT(subslot, bits) 6, kDescCsInterface, 0x02, 0x01, (subslot), (bits)
#define AS_CS_EP 8, kDescCsEndpoint, 0x01, 0x00, 0x00, 0x00, USB_LE16(0)

// 再生の代替設定 1 つ分 (インターフェース + AS_GENERAL + 形式 + 等時 OUT + フィードバック IN)。
// 等時 OUT (非同期) は bInterval 1 (ハイスピードで 125us ごと)。フィードバックは 4B、bInterval 4 (= 1ms)
#define PLAY_ALT(alt, subslot, bits, maxpkt)                                                  \
    9, kDescInterface, kItfPlayback, (alt), 2, 0x01, 0x02, 0x20, 0,                           \
    AS_GENERAL(kIdPlayIn),                                                                    \
    AS_FORMAT(subslot, bits),                                                                 \
    7, kDescEndpoint, UsbAudioDevice::kEpPlayback, 0x05, USB_LE16(maxpkt), 1,                 \
    AS_CS_EP,                                                                                 \
    7, kDescEndpoint, UsbAudioDevice::kEpFeedback, 0x11, USB_LE16(4), 4

// 録音の代替設定 1 つ分 (インターフェース + AS_GENERAL + 形式 + 等時 IN (非同期、bInterval 1))
#define CAP_ALT(alt, subslot, bits, maxpkt)                                                   \
    9, kDescInterface, kItfCapture, (alt), 1, 0x01, 0x02, 0x20, 0,                            \
    AS_GENERAL(kIdCapOut),                                                                    \
    AS_FORMAT(subslot, bits),                                                                 \
    7, kDescEndpoint, UsbAudioDevice::kEpCapture, 0x05, USB_LE16(maxpkt), 1,                  \
    AS_CS_EP

// 構成ディスクリプタ全体 (IAD、AudioControl、再生 / 録音の AudioStreaming、更新用ベンダインターフェース)
constexpr std::uint8_t kConfigDesc[] = {
    // 構成 (4 インターフェース、構成値 1、バスパワー、最大 100mA)
    9, kDescConfig, USB_LE16(kConfigTotal), 4, 1, 0, 0x80, 50,
    // IAD (UAC2 の 3 インターフェースをまとめる)
    8, kDescInterfaceAssoc, kItfControl, 3, 0x01, 0x00, 0x20, 0,
    // AudioControl
    9, kDescInterface, kItfControl, 0, 0, 0x01, 0x01, 0x20, 0,
    9, kDescCsInterface, 0x01, USB_LE16(0x0200), 0x08, USB_LE16(kAcTotal), 0x00,
    // クロックソース (内部・可変、周波数 R/W、有効性 R)
    8, kDescCsInterface, 0x0A, kIdClock, 0x03, 0x07, 0, 0,
    // 入力ターミナル: USB ストリーム (再生)
    17, kDescCsInterface, 0x02, kIdPlayIn, USB_LE16(0x0101), 0, kIdClock, 2, USB_LE32(0x3), 0, USB_LE16(0), 0,
    // フィーチャユニット: マスタのミュート / 音量
    18, kDescCsInterface, 0x06, kIdFeature, kIdPlayIn, USB_LE32(0x0F), USB_LE32(0), USB_LE32(0), 0,
    // 出力ターミナル: スピーカ
    12, kDescCsInterface, 0x03, kIdPlayOut, USB_LE16(0x0301), 0, kIdFeature, kIdClock, USB_LE16(0), 0,
    // 入力ターミナル: ライン入力 (録音)
    17, kDescCsInterface, 0x02, kIdCapIn, USB_LE16(0x0603), 0, kIdClock, 2, USB_LE32(0x3), 0, USB_LE16(0), 0,
    // 出力ターミナル: USB ストリーム
    12, kDescCsInterface, 0x03, kIdCapOut, USB_LE16(0x0101), 0, kIdCapIn, kIdClock, USB_LE16(0), 0,

    // 再生 AudioStreaming alt0 (帯域なし) / alt1 (16bit) / alt2 (24bit)
    9, kDescInterface, kItfPlayback, 0, 0, 0x01, 0x02, 0x20, 0,
    PLAY_ALT(UsbAudioDevice::kAlt16, 2, 16, UsbAudioDevice::kMaxPacket16),
    PLAY_ALT(UsbAudioDevice::kAlt24, 3, 24, UsbAudioDevice::kMaxPacket24),

    // 録音 AudioStreaming alt0 / alt1 (16bit) / alt2 (24bit)
    9, kDescInterface, kItfCapture, 0, 0, 0x01, 0x02, 0x20, 0,
    CAP_ALT(UsbAudioDevice::kAlt16, 2, 16, UsbAudioDevice::kMaxPacket16),
    CAP_ALT(UsbAudioDevice::kAlt24, 3, 24, UsbAudioDevice::kMaxPacket24),

    // 更新ツール用のベンダインターフェース (IAD の外。WinUSB、バルク EP3 OUT / IN)
    USB_UPDATE_ITF_DESC(kItfUpdate, 3),
};

static_assert(sizeof(kDeviceDesc) == 18, "device descriptor size");
static_assert(sizeof(kConfigDesc) == kConfigTotal, "config descriptor size");

// v の下位 bytes バイトを、リトルエンディアンで p へ書く。
// 引数: p = 書き込み先 (出力。bytes バイト以上)、v = 値、bytes = 書くバイト数 (1〜4)
// 戻り値: なし
void put_le(std::uint8_t *p, std::uint32_t v, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) p[i] = static_cast<std::uint8_t>(v >> (8 * i));
}

// p からリトルエンディアンの bytes バイトを読んで値にする。
// 引数: p = 読み出し元 (bytes バイト以上)、bytes = 読むバイト数 (1〜4)
// 戻り値: 読んだ値 (符号なし)
std::uint32_t get_le(const std::uint8_t *p, unsigned bytes) {
    std::uint32_t v = 0;
    for (unsigned i = 0; i < bytes; ++i) v |= static_cast<std::uint32_t>(p[i]) << (8 * i);
    return v;
}

}  // namespace

const std::uint8_t *UsbAudioDevice::device_descriptor(std::uint16_t &len) {
    len = sizeof kDeviceDesc;
    return kDeviceDesc;
}

const std::uint8_t *UsbAudioDevice::config_descriptor(std::uint16_t &len) {
    len = sizeof kConfigDesc;
    return kConfigDesc;
}

const char *UsbAudioDevice::string(std::uint8_t index) {
    switch (index) {
    case 1: return "USB-Sounder";
    case 2: return "USB-Sounder Audio";
    case 3: return "USB-Sounder Update";
    default: return nullptr;
    }
}

const std::uint8_t *UsbAudioDevice::bos_descriptor(std::uint16_t &len) { return UsbUpdateLink::bos_descriptor(len); }

void UsbAudioDevice::on_clear_halt(std::uint8_t ep) {
    if (update_) update_->on_clear_halt(*port(), ep);
}

void UsbAudioDevice::set_playback_alt(std::uint8_t alt) {
    if (alt == play_alt_) return;
    if (play_alt_ != 0) {
        port()->close_endpoint(kEpPlayback);
        port()->close_endpoint(kEpFeedback);
        play_alt_ = 0;
        if (listener_) listener_->on_playback_state(false);
    }
    if (alt != 0) {
        port()->open_endpoint(kEpPlayback, EpType::kIsochronous, alt == kAlt16 ? kMaxPacket16 : kMaxPacket24);
        port()->open_endpoint(kEpFeedback, EpType::kIsochronous, 4);
        play_alt_ = alt;
        send_feedback();
        if (listener_) listener_->on_playback_state(true);
    }
}

void UsbAudioDevice::set_capture_alt(std::uint8_t alt) {
    if (alt == cap_alt_) return;
    if (cap_alt_ != 0) {
        port()->close_endpoint(kEpCapture);
        cap_alt_ = 0;
        if (listener_) listener_->on_capture_state(false);
    }
    if (alt != 0) {
        port()->open_endpoint(kEpCapture, EpType::kIsochronous, alt == kAlt16 ? kMaxPacket16 : kMaxPacket24);
        cap_alt_ = alt;
        capture_acc_ = 0;
        // 開始を先に通知して、最初のパケットからリスナーのデータを送れるようにする
        if (listener_) listener_->on_capture_state(true);
        send_capture_packet();
    }
}

void UsbAudioDevice::on_bus_reset() {
    set_playback_alt(0);
    set_capture_alt(0);
    if (update_) update_->on_configured(*port(), false);
}

void UsbAudioDevice::on_configured(std::uint8_t cfg) {
    if (cfg == 0) {
        on_bus_reset();
    } else if (update_) {
        update_->on_configured(*port(), true);
    }
}

bool UsbAudioDevice::on_set_interface(std::uint8_t itf, std::uint8_t alt) {
    switch (itf) {
    case kItfControl:
    case kItfUpdate:
        return alt == 0;
    case kItfPlayback:
        if (alt > kAlt24) return false;
        set_playback_alt(alt);
        return true;
    case kItfCapture:
        if (alt > kAlt24) return false;
        set_capture_alt(alt);
        return true;
    default:
        return false;
    }
}

std::uint8_t UsbAudioDevice::get_interface(std::uint8_t itf) {
    if (itf == kItfPlayback) return play_alt_;
    if (itf == kItfCapture) return cap_alt_;
    return 0;
}

std::uint8_t UsbAudioDevice::volume_percent() const {
    const int v = volume_db256_ - kVolMin;
    return static_cast<std::uint8_t>(v * 100 / (kVolMax - kVolMin));
}

bool UsbAudioDevice::set_rate(std::uint32_t hz) {
    for (std::uint32_t r : kRates) {
        if (r == hz) {
            rate_ = hz;
            // ハイスピードのフィードバックは 1 マイクロフレーム (125us) あたりのサンプル数 (Q16.16)
            feedback_ = static_cast<std::uint32_t>((static_cast<std::uint64_t>(hz) << 16) / kUframesPerSec);
            capture_acc_ = 0;
            if (listener_) listener_->on_sample_rate(hz);
            return true;
        }
    }
    return false;
}

ControlResult UsbAudioDevice::on_control_in(const SetupPacket &s, const std::uint8_t *&data, std::uint16_t &len) {
    if (update_ && update_->on_control_in(s, data, len)) return ControlResult::kOk;
    if (s.type() != kReqTypeClass || s.recipient() != kRecipientInterface) return ControlResult::kStall;
    if ((s.index & 0xFF) != kItfControl) return ControlResult::kStall;

    // wIndex = 上位がエンティティ ID、下位がインターフェース。wValue = 上位がコントロールセレクタ、下位がチャンネル
    const std::uint8_t entity = static_cast<std::uint8_t>(s.index >> 8);
    const std::uint8_t cs = static_cast<std::uint8_t>(s.value >> 8);
    const std::uint8_t ch = static_cast<std::uint8_t>(s.value & 0xFF);

    data = ctl_buf_;
    if (entity == kIdClock) {
        if (cs == kCsSamFreq && s.request == kReqCur) {
            put_le(ctl_buf_, rate_, 4);
            len = 4;
            return ControlResult::kOk;
        }
        if (cs == kCsSamFreq && s.request == kReqRange) {
            // 離散値を min = max, res = 0 のレンジとして並べる
            put_le(ctl_buf_, kRateCount, 2);
            for (unsigned i = 0; i < kRateCount; ++i) {
                put_le(ctl_buf_ + 2 + i * 12, kRates[i], 4);
                put_le(ctl_buf_ + 6 + i * 12, kRates[i], 4);
                put_le(ctl_buf_ + 10 + i * 12, 0, 4);
            }
            len = static_cast<std::uint16_t>(2 + 12 * kRateCount);
            return ControlResult::kOk;
        }
        if (cs == kCsClockValid && s.request == kReqCur) {
            ctl_buf_[0] = 1;
            len = 1;
            return ControlResult::kOk;
        }
    } else if (entity == kIdFeature && ch == 0) {  // ch = 0 はマスタ
        if (cs == kFuMute && s.request == kReqCur) {
            ctl_buf_[0] = mute_ ? 1 : 0;
            len = 1;
            return ControlResult::kOk;
        }
        if (cs == kFuVolume && s.request == kReqCur) {
            put_le(ctl_buf_, static_cast<std::uint16_t>(volume_db256_), 2);
            len = 2;
            return ControlResult::kOk;
        }
        if (cs == kFuVolume && s.request == kReqRange) {
            put_le(ctl_buf_, 1, 2);
            put_le(ctl_buf_ + 2, static_cast<std::uint16_t>(kVolMin), 2);
            put_le(ctl_buf_ + 4, static_cast<std::uint16_t>(kVolMax), 2);
            put_le(ctl_buf_ + 6, static_cast<std::uint16_t>(kVolRes), 2);
            len = 8;
            return ControlResult::kOk;
        }
    }
    return ControlResult::kStall;
}

ControlResult UsbAudioDevice::on_control_out(const SetupPacket &s, const std::uint8_t *data, std::uint16_t len) {
    if (s.type() != kReqTypeClass || s.recipient() != kRecipientInterface) return ControlResult::kStall;
    if ((s.index & 0xFF) != kItfControl || s.request != kReqCur) return ControlResult::kStall;

    // wIndex / wValue の読み方は on_control_in() と同じ
    const std::uint8_t entity = static_cast<std::uint8_t>(s.index >> 8);
    const std::uint8_t cs = static_cast<std::uint8_t>(s.value >> 8);
    const std::uint8_t ch = static_cast<std::uint8_t>(s.value & 0xFF);

    if (entity == kIdClock && cs == kCsSamFreq && len == 4) {
        return set_rate(get_le(data, 4)) ? ControlResult::kOk : ControlResult::kStall;
    }
    if (entity == kIdFeature && ch == 0) {
        if (cs == kFuMute && len == 1) {
            mute_ = data[0] != 0;
            if (listener_) listener_->on_mute(mute_);
            return ControlResult::kOk;
        }
        if (cs == kFuVolume && len == 2) {
            std::int16_t v = static_cast<std::int16_t>(get_le(data, 2));
            if (v < kVolMin) v = kVolMin;
            if (v > kVolMax) v = kVolMax;
            volume_db256_ = v;
            if (listener_) listener_->on_volume(volume_percent());
            return ControlResult::kOk;
        }
    }
    return ControlResult::kStall;
}

void UsbAudioDevice::send_feedback() {
    put_le(fb_buf_, feedback_, 4);
    port()->write(kEpFeedback, fb_buf_, 4);
}

// 1 マイクロフレーム (125us) ぶんのサンプル数 (rate/8000 の端数は持ち越し) を公称値として、リスナーのデータを詰めて送る
void UsbAudioDevice::send_capture_packet() {
    capture_acc_ += rate_;
    unsigned nominal = capture_acc_ / kUframesPerSec;
    capture_acc_ %= kUframesPerSec;
    if (nominal > kMaxFramesPerPacket - 1) nominal = kMaxFramesPerPacket - 1;
    const unsigned max_frames = nominal + 1;

    unsigned frames = nominal;
    if (listener_) {
        frames = listener_->on_capture_frames(frames_, nominal, max_frames);
        if (frames > max_frames) frames = max_frames;
    } else {
        for (unsigned i = 0; i < frames * 2; ++i) frames_[i] = 0;
    }

    // 上位に左詰めした 32bit から、上位 2 / 3 バイトをリトルエンディアンで取り出す
    const unsigned bytes = cap_alt_ == kAlt16 ? 2 : 3;
    const unsigned shift = 32 - 8 * bytes;
    std::uint8_t *p = cap_buf_;
    for (unsigned i = 0; i < frames * 2; ++i, p += bytes) {
        put_le(p, static_cast<std::uint32_t>(frames_[i]) >> shift, bytes);
    }
    port()->write(kEpCapture, cap_buf_, static_cast<std::uint16_t>(p - cap_buf_));
}

void UsbAudioDevice::on_in_complete(std::uint8_t ep) {
    if (ep == kEpFeedback && play_alt_ != 0) {
        send_feedback();
    } else if (ep == kEpCapture && cap_alt_ != 0) {
        send_capture_packet();
    } else if (ep == UsbUpdateLink::kEpIn && update_) {
        update_->on_in_complete();
    }
}

void UsbAudioDevice::on_out_complete(std::uint8_t ep, const std::uint8_t *data, std::uint16_t len) {
    if (ep == (UsbUpdateLink::kEpOut & 0x0F)) {
        if (update_) update_->on_out_complete(data, len);
        return;
    }
    if (ep != kEpPlayback || play_alt_ == 0 || !listener_) return;
    const unsigned bytes = play_alt_ == kAlt16 ? 2 : 3;
    const unsigned shift = 32 - 8 * bytes;
    unsigned frames = len / (2 * bytes);
    if (frames > kMaxFramesPerPacket) frames = kMaxFramesPerPacket;
    for (unsigned i = 0; i < frames * 2; ++i, data += bytes) {
        frames_[i] = static_cast<std::int32_t>(get_le(data, bytes) << shift);
    }
    listener_->on_playback_frames(frames_, frames);
}

}  // namespace usb

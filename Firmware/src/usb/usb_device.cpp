// UsbDevice の実装 (EP0 の制御転送の状態遷移、標準リクエスト、ディスクリプタの応答)。

#include "usb_device.hpp"

#include <cstring>

namespace usb {

bool UsbDevice::start(UsbFunction &fn) {
    if (fn_) stop();
    fn_ = &fn;
    fn.attach(&port_);
    state_ = State::kDefault;
    phase_ = Ep0Phase::kIdle;
    config_ = 0;
    if (!port_.init(this)) {
        fn_ = nullptr;
        state_ = State::kDetached;
        return false;
    }
    port_.connect();
    return true;
}

void UsbDevice::stop() {
    if (!fn_) return;
    port_.disconnect();
    fn_->on_configured(0);
    fn_ = nullptr;
    state_ = State::kDetached;
}

void UsbDevice::on_bus_reset() {
    if (!fn_) return;
    // 構成を破棄して Default 状態に戻る (アドレスは 0)
    port_.set_address(0);
    fn_->on_configured(0);
    fn_->on_bus_reset();
    config_ = 0;
    state_ = State::kDefault;
    phase_ = Ep0Phase::kIdle;
    address_pending_ = false;
}

void UsbDevice::on_sof() {
    if (fn_ && state_ == State::kConfigured) fn_->on_sof();
}

void UsbDevice::stall_ep0() {
    port_.stall(0x00);
    port_.stall(kEpDirIn);
    phase_ = Ep0Phase::kIdle;
}

// ステータスステージ (ゼロ長 IN) を返す
void UsbDevice::send_status() {
    phase_ = Ep0Phase::kStatusIn;
    port_.write(kEpDirIn, nullptr, 0);
}

void UsbDevice::on_setup(const SetupPacket &s) {
    if (!fn_) return;
    setup_ = s;
    phase_ = Ep0Phase::kIdle;

    // ホスト → デバイスでデータがあるものは、データを受けてから処理する
    if (!s.is_in() && s.length > 0) {
        if (s.length > sizeof rx_buf_) {
            stall_ep0();
            return;
        }
        rx_len_ = 0;
        phase_ = Ep0Phase::kDataOut;
        return;
    }

    const std::uint8_t *data = nullptr;
    std::uint16_t len = 0;
    ControlResult r = ControlResult::kOk;
    if (s.type() == kReqTypeStandard) {
        r = handle_standard(s, data, len) ? ControlResult::kOk : ControlResult::kStall;
    } else if (s.is_in()) {
        r = fn_->on_control_in(s, data, len);
    } else {
        r = fn_->on_control_out(s, nullptr, 0);
    }
    if (r != ControlResult::kOk) {
        stall_ep0();
        return;
    }

    if (s.is_in()) {
        send_control_data(data, len < s.length ? len : s.length);
    } else {
        send_status();
    }
}

// IN データステージを開始する。最後が 64 の倍数でホストの要求より短い場合はゼロ長パケットで終端する
void UsbDevice::send_control_data(const std::uint8_t *data, std::uint16_t len) {
    tx_ptr_ = data;
    tx_len_ = len;
    tx_sent_ = 0;
    tx_zlp_pending_ = (len % kEp0Size == 0) && len < setup_.length;
    phase_ = Ep0Phase::kDataIn;
    send_next_chunk();
}

void UsbDevice::send_next_chunk() {
    const std::uint16_t remain = tx_len_ - tx_sent_;
    if (remain > 0) {
        const std::uint16_t n = remain < kEp0Size ? remain : kEp0Size;
        port_.write(kEpDirIn, tx_ptr_ + tx_sent_, n);
        tx_sent_ += n;
    } else if (tx_len_ == 0 || tx_zlp_pending_) {
        port_.write(kEpDirIn, nullptr, 0);
        tx_zlp_pending_ = false;
        tx_len_ = 0;
        tx_sent_ = 0;
        phase_ = Ep0Phase::kIdle;  // 以降はホストのステータス (OUT) を待つだけ
    } else {
        phase_ = Ep0Phase::kIdle;
    }
}

void UsbDevice::on_in_complete(std::uint8_t ep) {
    if (!fn_) return;
    if (ep == kEpDirIn) {
        if (phase_ == Ep0Phase::kStatusIn) {
            // SET_ADDRESS はステータスステージ完了後に反映する
            if (address_pending_) {
                port_.set_address(pending_address_);
                address_pending_ = false;
                state_ = pending_address_ ? State::kAddressed : State::kDefault;
            }
            phase_ = Ep0Phase::kIdle;
        } else if (phase_ == Ep0Phase::kDataIn) {
            send_next_chunk();
        }
        return;
    }
    if (state_ == State::kConfigured) fn_->on_in_complete(ep);
}

void UsbDevice::on_out_complete(std::uint8_t ep, const std::uint8_t *data, std::uint16_t len) {
    if (!fn_) return;
    if (ep != 0) {
        if (state_ == State::kConfigured) fn_->on_out_complete(ep, data, len);
        return;
    }
    if (phase_ != Ep0Phase::kDataOut) return;  // IN データステージのステータス (ゼロ長 OUT) は無視

    if (rx_len_ + len > sizeof rx_buf_) {
        stall_ep0();
        return;
    }
    std::memcpy(rx_buf_ + rx_len_, data, len);
    rx_len_ += len;
    if (rx_len_ < setup_.length && len == kEp0Size) return;  // 続きを待つ

    ControlResult r = ControlResult::kStall;
    if (setup_.type() == kReqTypeStandard) {
        std::uint16_t dummy = 0;
        const std::uint8_t *d = nullptr;
        r = handle_standard(setup_, d, dummy) ? ControlResult::kOk : ControlResult::kStall;
    } else {
        r = fn_->on_control_out(setup_, rx_buf_, rx_len_);
    }
    if (r == ControlResult::kOk) {
        send_status();
    } else {
        stall_ep0();
    }
}

// 標準リクエスト。IN 応答は data / len に返す。処理できなければ false (STALL)
bool UsbDevice::handle_standard(const SetupPacket &s, const std::uint8_t *&data, std::uint16_t &len) {
    switch (s.recipient()) {
    case kRecipientDevice:
        switch (s.request) {
        case kGetDescriptor:
            return handle_get_descriptor(s, data, len);
        case kSetAddress:
            pending_address_ = static_cast<std::uint8_t>(s.value & 0x7F);
            address_pending_ = true;
            return true;
        case kGetConfiguration:
            scratch_[0] = config_;
            data = scratch_;
            len = 1;
            return true;
        case kSetConfiguration: {
            if (state_ == State::kDefault) return false;
            const std::uint8_t cfg = static_cast<std::uint8_t>(s.value & 0xFF);
            if (cfg > 1) return false;
            config_ = cfg;
            fn_->on_configured(cfg);
            state_ = cfg ? State::kConfigured : State::kAddressed;
            return true;
        }
        case kGetStatus:
            scratch_[0] = scratch_[1] = 0;  // バスパワー、リモートウェイクアップなし
            data = scratch_;
            len = 2;
            return true;
        case kSetFeature:
        case kClearFeature:
            return true;  // 対応する機能はない (無視して成功扱い)
        default:
            return false;
        }
    case kRecipientInterface:
        if (state_ != State::kConfigured) return false;
        switch (s.request) {
        case kGetInterface:
            scratch_[0] = fn_->get_interface(static_cast<std::uint8_t>(s.index));
            data = scratch_;
            len = 1;
            return true;
        case kSetInterface:
            return fn_->on_set_interface(static_cast<std::uint8_t>(s.index), static_cast<std::uint8_t>(s.value));
        case kGetStatus:
            scratch_[0] = scratch_[1] = 0;
            data = scratch_;
            len = 2;
            return true;
        default:
            return false;
        }
    case kRecipientEndpoint:
        if (s.request == kGetStatus) {
            scratch_[0] = scratch_[1] = 0;
            data = scratch_;
            len = 2;
            return true;
        }
        // SET_FEATURE(HALT) は無視。CLEAR_FEATURE(HALT) はデータトグルを戻せるよう機能へ通知する
        if (s.request == kClearFeature && s.value == 0 && (s.index & 0x0F) != 0 && state_ == State::kConfigured) {
            fn_->on_clear_halt(static_cast<std::uint8_t>(s.index & 0x8F));
        }
        return s.request == kSetFeature || s.request == kClearFeature;
    default:
        return false;
    }
}

bool UsbDevice::handle_get_descriptor(const SetupPacket &s, const std::uint8_t *&data, std::uint16_t &len) {
    const std::uint8_t type = static_cast<std::uint8_t>(s.value >> 8);
    const std::uint8_t index = static_cast<std::uint8_t>(s.value & 0xFF);

    switch (type) {
    case kDescDevice:
        data = fn_->device_descriptor(len);
        return data != nullptr;
    case kDescConfig:
        if (index != 0) return false;
        data = fn_->config_descriptor(len);
        return data != nullptr;
    case kDescBos:
        data = fn_->bos_descriptor(len);
        return data != nullptr;
    case kDescString: {
        if (index == 0) {
            scratch_[0] = 4;
            scratch_[1] = kDescString;
            scratch_[2] = kLangIdEnglishUs & 0xFF;
            scratch_[3] = kLangIdEnglishUs >> 8;
            data = scratch_;
            len = 4;
            return true;
        }
        const char *str = fn_->string(index);
        if (!str) return false;
        // ASCII → UTF-16LE (scratch_ に入る長さまで)
        unsigned n = 0;
        while (str[n] && 2 + (n + 1) * 2 <= sizeof scratch_) {
            scratch_[2 + n * 2] = static_cast<std::uint8_t>(str[n]);
            scratch_[3 + n * 2] = 0;
            ++n;
        }
        scratch_[0] = static_cast<std::uint8_t>(2 + n * 2);
        scratch_[1] = kDescString;
        data = scratch_;
        len = scratch_[0];
        return true;
    }
    case kDescDeviceQualifier: {
        // ハイスピード機は必須。デバイスディスクリプタのクラス情報と EP0 サイズを流用する
        std::uint16_t dlen = 0;
        const std::uint8_t *d = fn_->device_descriptor(dlen);
        if (!d || dlen < 18) return false;
        scratch_[0] = 10;
        scratch_[1] = kDescDeviceQualifier;
        std::memcpy(scratch_ + 2, d + 2, 6);  // bcdUSB, class, subclass, protocol, EP0 サイズ
        scratch_[2] = 0x00;                   // bcdUSB は 2.00 に固定 (デバイス側が 2.01 でも)
        scratch_[3] = 0x02;
        scratch_[8] = 1;                      // 他速度の構成数
        scratch_[9] = 0;
        data = scratch_;
        len = 10;
        return true;
    }
    default:
        return false;
    }
}

}  // namespace usb

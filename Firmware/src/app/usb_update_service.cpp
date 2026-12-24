// UsbUpdateService の実装 (更新ツールの要求の解釈と応答)。宣言は usb_update_service.hpp。
#include "usb_update_service.hpp"

#include "../board.hpp"
#include "../usb/update_protocol.hpp"

namespace app {

namespace {

using flash_store::Result;
using flash_store::Target;
namespace up = usb::update;

// リトルエンディアンの 4 バイトを u32 に読む。
// 引数: p = 先頭 (4 バイト以上、NULL 不可)
// 戻り値: 読んだ値
std::uint32_t le32(const std::uint8_t *p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

// v をリトルエンディアンで p へ書く。
// 引数: p = 書き込み先 (出力。4 バイト以上)、v = 値
// 戻り値: なし
void put32(std::uint8_t *p, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>(v >> (8 * i));
}

// プロトコルの target を StreamWriter の Target にする。
// 引数: t = 要求の target バイト
// 戻り値: Target (未知の値は kNone)
Target to_target(std::uint8_t t) {
    switch (t) {
    case up::kTargetFont: return Target::kFont;
    case up::kTargetGame: return Target::kGame;
    case up::kTargetFirm: return Target::kFirm;
    default: return Target::kNone;
    }
}

// StreamWriter の結果を応答の状態にする。
// 引数: r = 結果
// 戻り値: update::Status
std::uint8_t to_status(Result r) {
    switch (r) {
    case Result::kOk: return up::kStatusOk;
    case Result::kFlashFail: return up::kStatusFlashFail;
    default: return up::kStatusBadFile;
    }
}

}  // namespace

unsigned UsbUpdateService::percent() const {
    const std::uint32_t total = writer_.total();
    if (total == 0) return 0;
    return static_cast<unsigned>(static_cast<std::uint64_t>(writer_.written()) * 100 / total);
}

bool UsbUpdateService::wait_sent(std::uint32_t timeout_ms) const {
    const std::uint32_t start = board::millis();
    while (!link_.response_sent()) {
        if (board::millis() - start >= timeout_ms) return false;
        board::delay_ms(1);
    }
    return true;
}

UsbUpdateService::Action UsbUpdateService::poll() {
    if (!link_.ready()) return Action::kNone;
    std::uint32_t len = 0;
    bool ok = false;
    std::uint8_t *req = link_.request(len, ok);

    std::uint8_t resp[up::kResponseBytes] = {};
    resp[0] = len > 0 ? req[0] : 0;
    std::uint8_t status = up::kStatusOk;
    Action act = Action::kNone;

    if (!ok) {
        status = up::kStatusBadLength;  // 書き込み中でも状態は保つ (PC は同じ要求を送り直せる)
    } else {
        const std::uint8_t target = req[1];
        const std::uint32_t payload = req[2] | (req[3] << 8);
        const std::uint32_t arg0 = le32(req + 4);
        const std::uint32_t arg1 = le32(req + 8);
        switch (req[0]) {
        case up::kCmdInfo: {
            put32(resp + 4, up::kVersion);
            put32(resp + 8, up::kMaxPayload);
            std::uint32_t flags = 0;
            if (flash_store::present(flash_store::kFont)) flags |= 1u << 0;
            if (flash_store::present(flash_store::kGame)) flags |= 1u << 1;
            put32(resp + 12, flags);
            break;
        }
        case up::kCmdBegin: {
            const Target t = to_target(target);
            put32(resp + 4, flash_store::StreamWriter::max_bytes(t));
            if (writer_.begin(t, arg0, arg1) == Result::kOk) {
                last_target_ = t;
            } else {
                status = up::kStatusBadParam;
            }
            break;
        }
        case up::kCmdData: {
            if (!writer_.active()) {
                status = up::kStatusBadState;
            } else {
                // 順序と長さはここで確かめ、間違いなら書き込み中の状態を保ったまま断る (送り直しを許す)
                const std::uint32_t remaining = writer_.total() - writer_.written();
                const std::uint32_t want = remaining < up::kMaxPayload ? remaining : up::kMaxPayload;
                if (arg0 != writer_.written() || payload != want) {
                    status = up::kStatusBadParam;
                } else {
                    status = to_status(writer_.write(arg0, req + up::kHeaderBytes, payload));
                    if (status != up::kStatusOk) last_status_ = status;
                }
            }
            put32(resp + 4, writer_.written());
            break;
        }
        case up::kCmdEnd: {
            if (!writer_.active()) {
                status = up::kStatusBadState;
                break;
            }
            const Target t = writer_.target();
            // 要求は読み終えたので、要求バッファを読み戻しの作業バッファに使う
            status = to_status(writer_.finish(req));
            last_status_ = status;
            put32(resp + 4, writer_.total());
            if (status == up::kStatusOk && t == Target::kFirm) {
                firm_size_ = writer_.total();
                act = Action::kApplyFirmware;
            } else if (status == up::kStatusOk && t == Target::kFont) {
                act = Action::kRestartMode;
            }
            break;
        }
        case up::kCmdAbort:
            if (writer_.active()) last_status_ = kStatusAborted;
            writer_.abort();
            break;
        case up::kCmdReboot:
            writer_.abort();
            act = Action::kRebootPowerOn;
            break;
        default:
            status = up::kStatusBadCommand;
            break;
        }
    }

    resp[1] = status;
    link_.respond(resp);
    return act;
}

}  // namespace app

#pragma once

#include <cstdint>

#include "../flash_store/stream_writer.hpp"
#include "../usb/usb_update_link.hpp"

// 更新ツール (PC アプリ) からの要求を処理するサービス。メインループから poll() を呼ぶ。
// 要求の組み立ては UsbUpdateLink (割り込み)、Flash の書き込みは StreamWriter が受け持つ。
// 応答のあとでしかできない処理 (本体 FW の書き換え・リセット) は Action として呼び出し側へ返す。
// プロトコルは usb/update_protocol.hpp と .cursor/rules/USBConnect.mdc の「更新インターフェース」。
namespace app {

class UsbUpdateService {
public:
    static constexpr std::uint8_t kStatusAborted = 0xFE;  // last_status(): ABORT で中止した
    static constexpr std::uint8_t kStatusNone = 0xFF;     // last_status(): まだ一度も終わっていない
    // poll() のあとに呼び出し側がすること。どれも wait_sent() で応答を送り切ってから行う。
    enum class Action : std::uint8_t {
        kNone,
        kApplyFirmware,  // 退避領域の FW を内蔵 Flash へ書いてリセット (self_update::apply(firmware_size()))
        kRestartMode,    // フォントを書き換えたので、同じモードでやり直す (フォントの配置のキャッシュを捨てる)
        kRebootPowerOn,  // REBOOT コマンド (電源投入時と同じ起動モード判定でリセット)
    };

    // 通信部分を指定して作る。
    // 引数: link = 更新インターフェースの通信部分 (呼び出し側が寿命を保証する)
    // 戻り値: なし
    explicit UsbUpdateService(usb::UsbUpdateLink &link) : link_(link) {}

    // 処理待ちの要求があれば 1 つ処理して応答を予約する。Flash の消去・書き込みでブロックする
    // (DATA 1 回で 50ms 前後、END は読み戻しで全体の大きさに比例)。
    // 引数: なし
    // 戻り値: 応答のあとに呼び出し側がすること (Action)
    Action poll();

    // 予約した応答を PC が受け取るまで待つ。
    // 引数: timeout_ms = 最大の待ち時間 (ms)
    // 戻り値: true = 受け取った、false = 時間切れ
    bool wait_sent(std::uint32_t timeout_ms) const;

    // 書き込み中か。
    // 引数: なし
    // 戻り値: true = BEGIN のあと END / ABORT 前
    bool active() const { return writer_.active(); }

    // 書き込み先。
    // 引数: なし
    // 戻り値: Target (書き込み中でなければ最後に書いた先。一度も無ければ kNone)
    flash_store::Target target() const { return last_target_; }

    // 書き込みの進み具合。
    // 引数: なし
    // 戻り値: 0〜100 (%)
    unsigned percent() const;

    // 最後に終わった書き込み (END / ABORT / エラー) の状態。
    // 引数: なし
    // 戻り値: update::Status、kStatusAborted (ABORT で中止)、kStatusNone (まだ一度も終わっていない)
    std::uint8_t last_status() const { return last_status_; }

    // kApplyFirmware のときに内蔵 Flash へ書く大きさ。
    // 引数: なし
    // 戻り値: バイト数
    std::uint32_t firmware_size() const { return firm_size_; }

private:
    usb::UsbUpdateLink &link_;
    flash_store::StreamWriter writer_;
    flash_store::Target last_target_ = flash_store::Target::kNone;
    std::uint8_t last_status_ = kStatusNone;
    std::uint32_t firm_size_ = 0;
};

}  // namespace app

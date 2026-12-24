#pragma once

#include <cstdint>

#include "../chips/tac5212.hpp"

// 音声出力の抽象クラス。CODEC (TAC5212) と電子ボリューム (MCP4651) をまとめて扱う。
// 呼び出し側はチップのレジスタを意識せず、電源・ミュート・音量だけを操作する。
// 前提: I2C1 は初期化済み (chips::init_all() 等)。I2S のデータ転送はこのクラスの範囲外。
namespace sound {

constexpr std::uint8_t kMaxVolume = 100;      // 音量は 0〜100 (%)
constexpr std::uint8_t kDefaultVolume = 30;   // 保存が無いときの音量
constexpr std::uint32_t kAnalogEnableDelayMs = 100;  // TAC5212 / MCP4651 初期化から ±9V EN まで
constexpr std::uint32_t kVolumeRampMs = 100;         // EN のあと、前回音量へ戻す時間

// 前回の音量 (0〜100%)。W25Q16 の設定ログを読む。無いときは kDefaultVolume。
// 引数: なし
// 戻り値: 音量 (0〜100 %)
std::uint8_t saved_volume();

// 音量をログへ追記する。set_volume から呼ぶ。
// 引数: percent = 音量 (0〜100 %。範囲外は 100 に丸める)
// 戻り値: なし
void remember_volume(std::uint8_t percent);

// percent を MCP4651 のワイパ値 (0〜0x100) にする。
// 引数: percent = 音量 (0〜100 %。範囲外は 100 に丸める)
// 戻り値: ワイパ値 (0〜chips::mcp4651::kMaxStep)
std::uint16_t volume_step(std::uint8_t percent);

// 音声出力の抽象クラス。CODEC (TAC5212) と電子ボリューム (MCP4651) の状態 (音量・ミュート・スリープ) を保持する。
class Sound {
public:
    // 音量 0 にしてから TAC5212 を初期化し、kVolumeRampMs かけて前回音量へ戻す (ブロックする)。
    // mono = true なら DAC の左右に同じデータを出す (wake() でも同じ設定で復帰する)。
    // ±9V の EN は chips::init_all() が先に行う。
    // 引数: mono = true で左右に同じデータを出す (省略時 false)
    // 戻り値: true = 成功、false = I2C が通らない・初期化またはランプの書き込みに失敗
    bool init(bool mono = false);

    // 低消費電力にする (ミュートしてから CODEC をスリープ)。すでにスリープ中なら何もしない。
    // 引数: なし
    // 戻り値: true = スリープした (またはすでにスリープ中)、false = ミュートまたはスリープの失敗
    bool sleep();

    // スリープから復帰する (CODEC を再初期化し、音量を元に戻す)。すでに起きていれば何もしない。
    // 引数: なし
    // 戻り値: true = 復帰した (またはすでに起きている)、false = 失敗
    bool wake();

    // 音量 (0〜100 %)。範囲外は 100 に丸める。ミュート中は値だけ保持して出力は 0 のまま。
    // save = true なら設定ログへ保存する (ボタンで連続して変えるときは false にし、操作が止まってから remember_volume() で保存する)。
    // 引数: percent = 音量 (0〜100 %)、save = 設定ログへ保存するか (省略時 true)
    // 戻り値: true = 成功、false = 電子ボリュームへの書き込みに失敗
    bool set_volume(std::uint8_t percent, bool save = true);

    // 現在の音量。
    // 引数: なし
    // 戻り値: 音量 (0〜100 %。ミュート中も設定値を返す)
    std::uint8_t volume() const { return volume_; }

    // ミュート (ポップノイズ防止のため、再生開始/停止の前後で使う)。
    // 引数: on = true でミュート、false で解除
    // 戻り値: true = 成功、false = 電子ボリュームへの書き込みに失敗
    bool set_mute(bool on);

    // ミュート状態。
    // 引数: なし
    // 戻り値: true = ミュート中
    bool muted() const { return muted_; }

    // CODEC が動作中か。
    // 引数: なし
    // 戻り値: true = 動作中 (init() / wake() 済みでスリープしていない)
    bool awake() const { return awake_; }

    // TAC5212 のパワーアップ後に読み出したステータス (DEV_STS0 / DEV_STS1)。
    // 引数: なし
    // 戻り値: Status への参照 (init() / wake() のたびに更新される)
    const chips::tac5212::Status &status() const { return status_; }

private:
    // 現在の音量 / ミュート状態を電子ボリュームへ反映する。
    // 引数: なし
    // 戻り値: true = 成功、false = I2C 書き込みに失敗
    bool apply_volume();

    chips::tac5212::Status status_;
    std::uint8_t volume_ = kDefaultVolume;  // 音量 (0〜100 %)
    bool muted_ = true;
    bool awake_ = false;
    bool mono_ = false;  // DAC の左右に同じデータを出す
};

}  // namespace sound

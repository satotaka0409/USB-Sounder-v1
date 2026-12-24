// Sound クラスの実装 (CODEC の初期化 / スリープと、電子ボリュームへの音量・ミュートの反映)。

#include "sound.hpp"

#include "../chips/mcp4651.hpp"
#include "../flash_store/settings_log.hpp"

namespace sound {

std::uint8_t saved_volume() {
    return flash_store::load_volume(kDefaultVolume);
}

void remember_volume(std::uint8_t percent) {
    if (percent > kMaxVolume) percent = kMaxVolume;
    flash_store::store_volume(percent);
}

std::uint16_t volume_step(std::uint8_t percent) {
    if (percent > kMaxVolume) percent = kMaxVolume;
    return static_cast<std::uint16_t>(percent * chips::mcp4651::kMaxStep / kMaxVolume);
}

bool Sound::init(bool mono) {
    mono_ = mono;
    volume_ = saved_volume();
    muted_ = true;
    if (!chips::mcp4651::set_volume(chips::mcp4651::kMuteStep)) return false;
    awake_ = chips::tac5212::init(&status_, mono_);
    if (!awake_) return false;
    muted_ = false;
    return chips::mcp4651::ramp_volume(volume_step(volume_), kVolumeRampMs);
}

bool Sound::sleep() {
    if (!awake_) return true;
    muted_ = true;
    if (!apply_volume()) return false;
    awake_ = !chips::tac5212::sleep();
    return !awake_;
}

bool Sound::wake() {
    if (awake_) return true;
    awake_ = chips::tac5212::init(&status_, mono_);
    if (!awake_) return false;
    muted_ = false;
    return apply_volume();
}

bool Sound::set_volume(std::uint8_t percent, bool save) {
    volume_ = percent > kMaxVolume ? kMaxVolume : percent;
    if (save) remember_volume(volume_);
    return apply_volume();
}

bool Sound::set_mute(bool on) {
    muted_ = on;
    return apply_volume();
}

bool Sound::apply_volume() {
    const std::uint16_t step = muted_ ? chips::mcp4651::kMuteStep
                                      : static_cast<std::uint16_t>(volume_ * chips::mcp4651::kMaxStep / kMaxVolume);
    return chips::mcp4651::set_volume(step);
}

}  // namespace sound

// eatlead - when the Display type row (SDK kernel.display_gamma_type) needs the game to rebuild its
// gamma ramp. Header only, so the unit tests build it without the SDK. See notes/brightness.md.

#pragma once

#include <cstdint>
#include <optional>

namespace eatlead::display_type {

// The SDK setting, and the values of the row's two choices.
inline constexpr const char* kSetting = "kernel.display_gamma_type";
inline constexpr const char* kTv = "2";         // BT.709, an HDTV: what the console reports (default)
inline constexpr const char* kPcMonitor = "1";  // sRGB: the game's ramp reaches the display as is

// The game converts its ramp for the display type only when it rebuilds the ramp, which it does at
// boot and when its gamma changes. A new type must ask for a rebuild; the game's D3D then reads the
// new type, because it rebuilds its conversion table whenever the reported type changes.
class RampRefresh {
 public:
  // Once a frame, with the setting's generation, or nullopt while the setting is not registered
  // (an SDK without it). True when the setting changed since the last frame it was seen.
  bool OnFrame(std::optional<uint64_t> generation) {
    const bool changed = seen_ && generation && *generation != *seen_;
    seen_ = generation;
    return changed;
  }

 private:
  std::optional<uint64_t> seen_;
};

}  // namespace eatlead::display_type

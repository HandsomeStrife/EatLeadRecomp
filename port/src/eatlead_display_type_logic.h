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
//
// Generations are nullopt while the setting is not registered (an SDK without it).
class RampRefresh {
 public:
  // At install (App::OnInit), before the game runs: the generation its first ramp build will read,
  // since the config file and command line are already applied. A change after this point, even
  // one before the first frame, is then a change; an unchanged setting never asks for a rebuild.
  explicit RampRefresh(std::optional<uint64_t> at_install) : seen_(at_install) {}

  // Once a frame, with the setting's generation. True when the setting changed since the last
  // frame, or since install for the first frame.
  bool OnFrame(std::optional<uint64_t> generation) {
    const bool changed = generation && generation != seen_;
    seen_ = generation;
    return changed;
  }

 private:
  std::optional<uint64_t> seen_;
};

}  // namespace eatlead::display_type

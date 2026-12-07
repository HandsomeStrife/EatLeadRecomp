// eatlead - the field-of-view slider's rules, without the SDK, so they can be unit tested
// (port/tests/fov_logic_test.cpp). eatlead_fov.cpp applies them at the camera's projection call.
//
// The game's FOV is horizontal degrees at 16:9 (the projection converts it to vertical with the
// viewport aspect; the guest always renders 1280x720). Gameplay uses 60 (script Camera_FollowFoV),
// zoom blends toward 60 * ZoomScale (48 for the default 0.8), cutscenes use their own (70), the
// front end 75.

#pragma once

#include <cmath>

namespace eatlead::fov {

inline constexpr double kRetailFov = 60.0;  // Camera_FollowFoV
inline constexpr double kMinFov = 50.0;
inline constexpr double kMaxFov = 110.0;

struct FovInputs {
  double game_fov = kRetailFov;  // the FOV the game is about to use
  bool in_level = false;         // not the front end
  bool gameplay_camera = false;  // the player camera script ran this frame
  bool paused = false;           // pause menu, tutorial popup: keep the gameplay view as it was
  bool cutscene = false;         // an in-engine cutscene is running
};

// The player camera owns the view: scale. A pause or popup over gameplay keeps the scaled view, so
// the background doesn't jump; a cutscene (no player camera) and the front end keep theirs. The
// player camera is never wider than 60 (zoom only narrows it, sprint doesn't change it), so a wider
// FOV is always someone else's: the cutscene's 70 on its first frame, the front end's 75.
inline bool ShouldScale(const FovInputs& in) {
  if (!in.in_level || in.game_fov > kRetailFov + 0.01) {
    return false;
  }
  if (in.gameplay_camera) {
    return true;
  }
  return in.paused && !in.cutscene;
}

// Maps a game FOV to the player's: the retail 60 becomes `wanted` exactly, and every other gameplay
// FOV (zoom) keeps its magnification relative to it, by scaling in tangent space.
inline double ScaleFov(double game_fov_deg, double wanted_deg) {
  constexpr double kHalfRad = 3.14159265358979323846 / 360.0;
  if (wanted_deg == kRetailFov) {
    return game_fov_deg;
  }
  const double k = std::tan(wanted_deg * kHalfRad) / std::tan(kRetailFov * kHalfRad);
  return std::atan(std::tan(game_fov_deg * kHalfRad) * k) / kHalfRad;
}

}  // namespace eatlead::fov

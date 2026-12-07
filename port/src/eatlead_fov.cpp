// eatlead - field-of-view slider for the gameplay camera (eatlead.fov). See notes/fov-subtitles.md.
//
// The camera's per-frame update (0x821729A8) blends its FOV (camera +0xDBC, set by the script's
// gcDoCameraOp op 1) and hands it to the projection builder 0x8210E450. The slider rescales that
// argument only, so the game's own value, its blends and every other reader stay untouched.

#include "eatlead_fov_logic.h"

#include <chrono>

#include <rex/logging/log_category.h>
#include <rex/ppc/midasm.h>

#include "eatlead_game_state.h"
#include "eatlead_settings.h"

namespace eatlead::fov {

namespace {

bool g_was_scaling = false;
std::chrono::steady_clock::time_point g_last_log{};

FovInputs ReadInputs(double game_fov) {
  FovInputs in;
  in.game_fov = game_fov;
  in.in_level = game_state::InGameplayMap();
  in.gameplay_camera = game_state::GameplayCameraActive();
  in.paused = game_state::Paused();
  in.cutscene = game_state::CutsceneActive(nullptr);
  return in;
}

}  // namespace

}  // namespace eatlead::fov

using namespace eatlead::fov;

// Camera update 0x821729A8, the perspective branch: f1 is the blended FOV (horizontal degrees at
// 16:9) about to go to the projection builder.
REX_MIDASM_HOOK(EatleadFovProjection, (PPCRegister& fov)) {
  const double wanted = eatlead::Settings().fov.Get();
  const double game_fov = fov.f64;
  const bool scale = wanted != kRetailFov && ShouldScale(ReadInputs(game_fov));
  if (scale) {
    fov.f64 = ScaleFov(game_fov, wanted);
  }
  if (!eatlead::game_state::LogEnabled()) {
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  if (scale != g_was_scaling || now - g_last_log >= std::chrono::seconds(2)) {
    g_was_scaling = scale;
    g_last_log = now;
    REXLOG_INFO("eatlead: fov: game {:.1f} -> {:.1f} ({})", game_fov, fov.f64,
                scale ? "scaled" : "game's own");
  }
}
REX_MIDASM_AT(EatleadFovProjection, 0x82172A48, before, f1);

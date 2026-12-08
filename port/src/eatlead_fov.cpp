// eatlead - field-of-view slider for the gameplay camera (eatlead.fov). See notes/fov-subtitles.md.
//
// The camera's FOV (camera +0xDBC, set by the script's gcDoCameraOp op 1) reaches the projection
// builder 0x8210E450 from the per-frame update 0x821729A8 and from 0x821726D0, which op 1's setter
// 0x821D7AC8 calls to rebuild the projection at once. The slider rescales the builder's argument
// only, so the game's own value, its blends and every other reader stay untouched.

#include "eatlead_fov_logic.h"

#include <chrono>
#include <mutex>
#include <set>
#include <utility>

#include <rex/logging/log_category.h>
#include <rex/ppc/midasm.h>

#include "eatlead_game_state.h"
#include "eatlead_settings.h"

namespace eatlead::fov {

namespace {

// The main camera object, the one op 1 sets; the builder gets its projection at +0x11C0.
constexpr u32 kMainCamera = 0x825CF3B0;
constexpr u32 kProjection = 0x11C0;

// Debug logging only. The builder runs on more than one guest thread.
std::mutex g_log_mutex;
bool g_was_scaling = false;
std::chrono::steady_clock::time_point g_last_log{};
std::set<std::pair<u32, u32>> g_seen_callers;  // (main camera's projection or 0, return address)

// Only for the main camera: the builder also runs dozens of times a frame for other projections, some
// on another guest thread, and the game state below is the game thread's.
FovInputs ReadInputs(double game_fov) {
  FovInputs in;
  in.game_fov = game_fov;
  in.main_camera = true;
  in.in_level = game_state::InGameplayMap();
  in.gameplay_camera = game_state::GameplayCameraActive();
  in.paused = game_state::Paused();
  in.cutscene = game_state::CutsceneActive(nullptr);
  return in;
}

void LogCall(const FovInputs& in, double wanted, double fov, u32 projection, u32 caller) {
  if (!eatlead::game_state::LogEnabled()) {
    return;
  }
  std::lock_guard lock(g_log_mutex);
  if (g_seen_callers.emplace(in.main_camera ? projection : 0, caller).second) {
    if (in.main_camera) {
      REXLOG_INFO("eatlead: fov: main camera projection built from {:08X}", caller);
    } else {
      REXLOG_INFO("eatlead: fov: other projections built from {:08X} (left alone)", caller);
    }
  }
  if (!in.main_camera) {
    return;
  }
  const bool scaled = wanted != kRetailFov && PlayerOwnsView(in) && in.game_fov < kOwnFov;
  if (eatlead::game_state::Settings().log_fov_every_call.Get()) {
    REXLOG_INFO("eatlead: fov: call {:08X} game {:.1f} -> {:.1f}", caller, in.game_fov, fov);
  }
  const auto now = std::chrono::steady_clock::now();
  if (scaled != g_was_scaling || now - g_last_log >= std::chrono::seconds(2)) {
    g_was_scaling = scaled;
    g_last_log = now;
    REXLOG_INFO("eatlead: fov: game {:.1f} -> {:.1f} ({})", in.game_fov, fov,
                scaled ? "scaled" : "game's own");
  }
}

}  // namespace

}  // namespace eatlead::fov

using namespace eatlead::fov;

// Projection builder 0x8210E450, at its entry: r3 = the camera's projection (camera +0x11C0), f1 =
// the FOV (horizontal degrees at 16:9), lr = the caller.
REX_MIDASM_HOOK(EatleadFovProjection, (PPCRegister& projection, PPCRegister& fov, PPCContext& ctx)) {
  if (projection.u32 != kMainCamera + kProjection) {
    if (eatlead::game_state::LogEnabled()) {
      FovInputs other;
      other.game_fov = fov.f64;
      LogCall(other, kRetailFov, fov.f64, projection.u32, static_cast<u32>(ctx.lr));
    }
    return;
  }
  const double wanted = eatlead::Settings().fov.Get();
  const FovInputs in = ReadInputs(fov.f64);
  if (wanted != kRetailFov) {
    fov.f64 = MapFov(in, wanted);
  }
  LogCall(in, wanted, fov.f64, projection.u32, static_cast<u32>(ctx.lr));
}
REX_MIDASM_AT(EatleadFovProjection, 0x8210E450, before, r3, f1, ctx);

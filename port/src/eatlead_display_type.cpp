// eatlead - the Display type row (kernel.display_gamma_type) applies on the next frame. See
// notes/brightness.md.
//
// The game builds its gamma ramp (0x820E3C30) when the dirty flag u8 [0x8244DDF7] is set, then
// hands it to D3D's SetGammaRamp, which converts it for the display type VdGetCurrentDisplayGamma
// reports. Setting the flag after the type changes makes the game run that path again with its
// own gamma value, the same two stores' second half as its Options screen (console op 14).

#include "eatlead_display_type.h"

#include "eatlead_display_type_logic.h"
#include "eatlead_game_state.h"

#include <rex/kernel/thread_state.h>
#include <rex/logging/log_category.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/settings_registry.h>

namespace eatlead::display_type {

namespace {

constexpr u32 kGammaDirty = 0x8244DDF7;

RampRefresh g_refresh;  // game thread only

// World tick, game thread, every gameplay and front end frame, also while paused.
void OnFrame() {
  auto found = REX_SETTINGS().Find(kSetting);
  const rex::SettingBase* setting = found ? *found : nullptr;
  if (!g_refresh.OnFrame(setting ? std::optional<uint64_t>(setting->GetGeneration()) : std::nullopt)) {
    return;
  }
  u8* base = rex::kernel::ThreadState::Get()->GetAddressSpace()->GetVirtualMembase();
  *rex::memory::GuestPtr<u8*>(base, kGammaDirty) = 1;
  REXLOG_INFO("eatlead: display type {}: gamma ramp rebuild requested",
              setting->GetText());
}

}  // namespace

void Install() {
  game_state::AddFrameCallback(OnFrame);
}

}  // namespace eatlead::display_type

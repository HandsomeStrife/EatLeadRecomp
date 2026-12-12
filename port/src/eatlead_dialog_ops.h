// eatlead - the game's UI dialog script ops (gcDoUIShowDialog::Execute 0x82259630,
// gcDoUIHideDialog::Execute 0x82259258) as one hook with listeners, so several features (quit,
// keyboard and mouse glyphs) can watch dialogs open and close without each hooking them.

#pragma once

#include <cstdint>
#include <string>

#include <rex/ppc/context.h>

namespace eatlead::dialog_ops {

enum class Kind { kShow, kHide };

// Called on the game thread before the game runs the op. `op` is the op object (the hook's r3);
// ctx and base are the hook's, so a listener may read guest memory or call guest functions.
// Returns true to consume the op: the game then does not run it (the later listeners still see it).
using Listener = bool (*)(Kind kind, uint32_t op, PPCContext& ctx, uint8_t* base);

// Adds a listener after the others; adding one that is already there does nothing. Call during
// start-up (OnInit / OnTitleLaunch), not while the game runs.
void AddListener(Listener listener);

// The op's own debug text (its ToString, vtable slot 0x60, e.g. "CurrentUI.ShowDialog( DG_Splash"),
// run on the guest stack below the caller's frame. Empty when the printer is not a known function.
std::string PrintOp(PPCContext& ctx, uint8_t* base, uint32_t op);

}  // namespace eatlead::dialog_ops

// eatlead - the "What happened?" box of the PC Settings menu's Report a problem dialog
// (eatlead_settings_menu.cpp). ImGui only, no SDK, so report_box_test drives it with real ImGui.

#pragma once

#include <cstddef>

#include <imgui.h>

namespace eatlead::settings_menu {

// Kept between frames by the caller.
struct ReportBoxState {
  bool typing = false;  // the box had the keyboard after the last frame
  bool focus = false;   // give it the keyboard (A on the box, or the dialog opening with a keyboard)
  bool to_end = false;  // the next active frame puts the cursor after the text
};

struct ReportBoxFrame {
  bool changed = false;  // the text changed this frame
  bool ended = false;    // Esc or Tab ended the typing this frame; the text is kept
};

// Draws the box over buffer (UTF-8, size bytes with the terminator). The text is never lost:
// - Esc and Tab end typing before the box sees them. ImGui's box takes Esc as "revert", which
//   would erase everything typed since it got the keyboard (review of PR #41, finding 1).
// - Focus from code (state.focus) puts the cursor at the end. ImGui selects all text on that kind
//   of activation, and the next key typed would replace it.
ReportBoxFrame ReportTextBox(char* buffer, size_t size, ImVec2 box_size, ReportBoxState& state);

}  // namespace eatlead::settings_menu

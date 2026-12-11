// eatlead - the Report a problem dialog's text box. See eatlead_report_box.h.

// imgui_internal.h needs these before imgui.h (the game's build defines them for every file; the
// unit test's doesn't).
#ifndef IMGUI_DEFINE_MATH_OPERATORS
#define IMGUI_DEFINE_MATH_OPERATORS
#endif

#include "eatlead_report_box.h"

#include <imgui_internal.h>

namespace eatlead::settings_menu {

namespace {

int PlaceCursor(ImGuiInputTextCallbackData* data) {
  auto* state = static_cast<ReportBoxState*>(data->UserData);
  if (state->to_end) {
    state->to_end = false;
    data->CursorPos = data->BufTextLen;
    data->ClearSelection();
  }
  return 0;
}

}  // namespace

ReportBoxFrame ReportTextBox(char* buffer, size_t size, ImVec2 box_size, ReportBoxState& state) {
  ReportBoxFrame frame;
  if (state.typing && (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_Tab, false))) {
    ImGui::ClearActiveID();  // before the box runs: it never sees the key
    frame.ended = true;
  }
  frame.changed = ImGui::InputTextMultiline("##what", buffer, size, box_size, ImGuiInputTextFlags_CallbackAlways,
                                            PlaceCursor, &state);
  if (state.focus && !frame.ended) {
    state.focus = false;
    state.to_end = true;
    ImGui::SetKeyboardFocusHere(-1);
  }
  state.typing = ImGui::IsItemActive();
  return frame;
}

}  // namespace eatlead::settings_menu

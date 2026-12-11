// Tests for the Report a problem dialog's text box (port/src/eatlead_report_box.h) with real ImGui,
// headless: no backend, keys and characters fed through ImGuiIO. The game's panel is not drawn in
// the headless game runs, so this is where the box's keyboard behaviour is checked.
//   port/tests/run_unit_tests.sh (EATLEAD_IMGUI_DIR: the SDK's ImGui sources).
// test-sources: eatlead_report_box.cpp
// test-needs: imgui

#define IMGUI_DEFINE_MATH_OPERATORS
#include "eatlead_report_box.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <string>

// ImGui itself, built into this test.
#include "imgui.cpp"
#include "imgui_draw.cpp"
#include "imgui_tables.cpp"
#include "imgui_widgets.cpp"

using namespace eatlead::settings_menu;

namespace {

int g_failures = 0;

void Check(bool ok, const std::string& what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what.c_str());
    ++g_failures;
  }
}

struct Box {
  std::array<char, 256> buffer{};
  ReportBoxState state;
  ReportBoxFrame last;
  bool ended = false;  // any frame since the last Clear

  // One frame: the dialog's window with the box in it.
  void Frame() {
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(10, 10));
    ImGui::SetNextWindowSize(ImVec2(400, 300));
    // The panel's flags: no ImGui navigation.
    ImGui::Begin("dialog", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoNav);
    last = ReportTextBox(buffer.data(), buffer.size(), ImVec2(380, 120), state);
    ended = ended || last.ended;
    ImGui::End();
    ImGui::Render();
  }
  void Frames(int n) {
    for (int i = 0; i < n; ++i) Frame();
  }
  void Type(const char* text) {
    ImGui::GetIO().AddInputCharactersUTF8(text);
    Frame();
  }
  void Press(ImGuiKey key) {
    ImGui::GetIO().AddKeyEvent(key, true);
    Frame();
    ImGui::GetIO().AddKeyEvent(key, false);
    Frame();
  }
  // Focus from code (A on the box), then let the activation land.
  void Focus() {
    state.focus = true;
    Frames(3);
  }
  std::string Text() const { return buffer.data(); }
};

void TestEscKeepsTheText() {
  Box box;
  box.Focus();
  Check(box.state.typing, "focus from code gives the box the keyboard");
  box.Type("It froze");
  Check(box.Text() == "It froze", "typing goes in");
  box.Press(ImGuiKey_Escape);
  Check(box.ended, "Esc ends typing");
  Check(!box.state.typing, "Esc: the box lets go of the keyboard");
  Check(box.Text() == "It froze", "Esc keeps the text (ImGui's own Esc would revert it to empty)");
  box.Frames(3);
  Check(box.Text() == "It froze", "the text stays after Esc");
}

void TestTabKeepsTheText() {
  Box box;
  box.Focus();
  box.Type("Crashed");
  box.Press(ImGuiKey_Tab);
  Check(box.ended && !box.state.typing, "Tab ends typing");
  Check(box.Text() == "Crashed", "Tab keeps the text, no tab character");
}

void TestRefocusAppends() {
  // A on the box again: typing carries on after the text, not over it.
  Box box;
  std::strcpy(box.buffer.data(), "It froze");
  box.Focus();
  Check(box.state.typing, "refocus: typing");
  box.Type(" at the docks");
  Check(box.Text() == "It froze at the docks", "refocus: typing goes after the text (got '" + box.Text() + "')");
  box.Press(ImGuiKey_Escape);
  Check(box.Text() == "It froze at the docks", "refocus: Esc keeps everything");
}

void TestKeysWhenNotTyping() {
  // Not typing: Esc and Tab are the menu's, the box does nothing with them.
  Box box;
  std::strcpy(box.buffer.data(), "kept");
  box.Frames(2);
  box.Press(ImGuiKey_Escape);
  box.Press(ImGuiKey_Tab);
  Check(!box.ended && !box.state.typing && box.Text() == "kept", "not typing: Esc and Tab leave the box alone");
}

}  // namespace

int main() {
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(800, 600);
  io.IniFilename = nullptr;
  io.Fonts->AddFontDefault();
  unsigned char* pixels = nullptr;
  int width = 0, height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);  // no renderer: build the atlas here
  TestEscKeepsTheText();
  TestTabKeepsTheText();
  TestRefocusAppends();
  TestKeysWhenNotTyping();
  ImGui::DestroyContext();
  if (g_failures == 0) {
    std::printf("report_box_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}

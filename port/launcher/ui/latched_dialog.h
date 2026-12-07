// eatlead launcher - a full-window ImGui dialog that doesn't lose quick clicks
//
// With no title running, the SDK repaints the UI about ten times a second, and it hands mouse
// buttons to ImGui as state rather than queued events. A click shorter than a frame would be lost.
// The dialog also listens to raw input: a release with no frame having seen the button held becomes
// a click on whatever is under the pointer on the next frame. Clicks ImGui did see are never
// counted twice. Enter's key-up is latched the same way for text fields.

#pragma once

#include <atomic>

#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>

struct ImGuiIO;

namespace eatlead::launcher {

class LatchedDialog : public rex::ui::DialogBase, public rex::ui::IUIEventListener {
 public:
  bool WantsExclusiveInput() const override { return true; }
  void OnUIEvent(const rex::ui::UIEvent&) override {}
  void OnInputEvent(rex::InputEvent& event) override;
  /** Drops any latched click or Enter, for the next couple of frames too (after a native picker). */
  void SuppressLatchedClicks();

 protected:
  /** Call first in Draw: takes the latched input for this frame. */
  void BeginLatchedFrame(ImGuiIO& io);
  /** Opens the full-window panel; returns its width. Pair with EndPanel. */
  float BeginPanel(ImGuiIO& io, const char* id);
  void EndPanel();

  /**
   * True when the last item was clicked, by ImGui or by a click it missed (see AcceptMissedClick).
   * destructive: the item deletes something, so a missed click needs a steadier pointer.
   */
  bool Clicked(bool imgui_clicked, bool destructive = false);
  bool Button(const char* label, bool enabled = true);
  /** A button that deletes something: missed clicks only count after the pointer rested on it. */
  bool DangerButton(const char* label);
  bool Radio(const char* label, bool active);
  /** A collapsing header whose open state is kept in `open`, toggled by missed clicks too. */
  bool Section(const char* label, bool& open);
  /** True once per Enter release that landed between frames. */
  bool EnterThisFrame() const { return enter_this_frame_ && !input_blocked_; }
  /** While set, Clicked only reports ImGui's own clicks and Enter is never latched. */
  void SetInputBlocked(bool blocked) { input_blocked_ = blocked; }

 private:
  std::atomic<bool> saw_down_{false};
  std::atomic<bool> missed_click_{false};
  std::atomic<bool> enter_released_{false};
  bool click_this_frame_ = false;
  bool enter_this_frame_ = false;
  bool input_blocked_ = false;
  std::atomic<int> suppress_frames_{0};
};

/** The wizard's size factor for this frame (1 at 720 lines), and its normal text scale. */
float UiScale();
float BaseFontScale();

/** Shared text helpers. */
void Heading(const char* text);
void Wrapped(const std::string& text);
void Warning(const std::string& text);

}  // namespace eatlead::launcher

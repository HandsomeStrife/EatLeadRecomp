// eatlead launcher - waiting for a native file picker without ever trapping the player

#pragma once

#include <chrono>
#include <optional>

#include "wizard_model.h"

namespace eatlead::launcher {

/** Work the wizard hands to the UI thread between frames. */
enum class PickRequest { kNone, kImage, kFolder, kTarget, kOpenGuide, kOpenLink, kReport };

/**
 * One native picker the wizard is waiting for. While it is open the wizard's pages are disabled, so
 * a result can't race the player. But a picker may never show a window at all (the original
 * Windows bug: Show never returned and nothing appeared), so the wait must always have a way out:
 * Quit stays enabled, "Close it" abandons the pick even with no window to close, and after a few
 * seconds with no window the path box comes back. Once abandoned, a late result is dropped.
 */
class PickWait {
 public:
  using Clock = std::chrono::steady_clock;
  static constexpr std::chrono::seconds kNoWindowGrace{5};

  void Begin(PickRequest request, WizardModel::PickToken token, Clock::time_point now);
  /** Waiting for a picker: the wizard's pages are disabled. */
  bool Active() const { return open_.has_value(); }
  /** What is being picked, while active. */
  std::optional<PickRequest> Request() const {
    return open_ ? std::optional(open_->request) : std::nullopt;
  }
  /** Called every frame while active, with whether the picker's window exists. */
  void Observe(bool picker_window, Clock::time_point now);
  /** No window has appeared for kNoWindowGrace: say so and offer the path box. */
  bool ShowNoWindowHelp() const { return Active() && no_window_help_; }

  /** Quit is never blocked by a pick. */
  bool QuitEnabled() const { return true; }
  /** The path box works when nothing is waiting, or when the picker never appeared. */
  bool PathEntryEnabled() const { return !Active() || no_window_help_; }

  /** "Close it": always stops waiting. Returns whether there is a picker window to close as well. */
  bool Close(bool picker_window);
  /** Stops waiting without a result (the player typed a path, or quit). */
  void Abandon() { open_.reset(); }

  /**
   * The picker returned: the token to apply its result with, or nothing when the pick was
   * abandoned, or the result is for another request. Ends the wait either way.
   */
  std::optional<WizardModel::PickToken> Finish(PickRequest request);

 private:
  struct Open {
    PickRequest request;
    WizardModel::PickToken token;
    Clock::time_point started;
  };
  std::optional<Open> open_;
  bool no_window_help_ = false;
};

}  // namespace eatlead::launcher

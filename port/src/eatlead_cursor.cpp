// eatlead - mouse pointer shown only while the mouse is in use. See eatlead_cursor.h.

#include "eatlead_cursor.h"

#include "eatlead_cursor_logic.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>

#include <SDL3/SDL.h>

#include <rex/hid/input_system.h>
#include <rex/input_keys.h>
#include <rex/logging/log_category.h>
#include <rex/ui/ui_system.h>

namespace eatlead::cursor {

namespace {

std::mutex g_mutex;
Rule g_rule;  // g_mutex
rex::ui::IUISystem* g_ui = nullptr;
rex::hid::IInputSystem* g_input = nullptr;
bool g_watching = false;  // UI thread or start-up
std::atomic<int64_t> g_last_check_ms{0};
constexpr int64_t kCheckEveryMs = 250;

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

// UI thread: puts SDL's pointer where the rule wants it. changed: the rule has just changed, so
// it is logged (with what SDL then shows, which the headless test reads).
void Apply(bool changed) {
  if (!g_ui || !g_input || !g_ui->HasWindow()) {
    return;
  }
  bool visible = true;
  Cause cause = Cause::kNone;
  {
    std::lock_guard lock(g_mutex);
    visible = g_rule.Visible();
    cause = g_rule.HiddenBy();
  }
  const bool mouse_look = g_input->GetPointerModeToApply() != rex::PointerMode::kFree;
  const bool was_visible = SDL_CursorVisible();
  switch (Decide(visible, changed, was_visible, mouse_look)) {
    case Action::kHide:
      SDL_HideCursor();
      break;
    case Action::kShow:
      SDL_ShowCursor();
      break;
    case Action::kNone:
      break;
  }
  const bool now_visible = SDL_CursorVisible();
  if (changed) {
    REXLOG_INFO("eatlead_cursor: {} used, pointer {}{}", visible ? "mouse" : CauseName(cause),
                now_visible ? "shown" : "hidden", mouse_look ? " (mouse look)" : "");
  } else if (was_visible && !now_visible) {
    REXLOG_INFO("eatlead_cursor: pointer shown meanwhile, hidden again ({} used last)",
                CauseName(cause));
  }
}

void Post(bool changed) {
  if (!g_ui) {
    return;
  }
  if (g_ui->IsUIThread()) {
    Apply(changed);
  } else {
    g_ui->PostTask([changed] { Apply(changed); });
  }
}

template <typename F>
void Note(F&& step) {
  bool changed = false;
  {
    std::lock_guard lock(g_mutex);
    changed = step(g_rule);
  }
  if (changed) {
    Post(true);
  }
}

bool Hidden() {
  std::lock_guard lock(g_mutex);
  return !g_rule.Visible();
}

// SDL's own events, before the SDK sees them: they reach us even when an ImGui screen (PC Settings,
// the launcher's) holds the input from the SDK's listeners. The UI thread pumps them.
bool SDLCALL Watch(void*, SDL_Event* event) {
  switch (event->type) {
    case SDL_EVENT_KEY_DOWN:
      if (!event->key.repeat) {
        Note([](Rule& rule) { return rule.OnKey(); });
      }
      break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_WHEEL:
      Note([](Rule& rule) { return rule.OnMouseButton(); });
      break;
    case SDL_EVENT_MOUSE_MOTION:
      // Only while hidden: the desktop position costs a call to the window system.
      if (Hidden()) {
        float x = 0.0f;
        float y = 0.0f;
        SDL_GetGlobalMouseState(&x, &y);
        Note([x, y](Rule& rule) { return rule.OnPointer(x, y); });
      }
      break;
    default:
      break;
  }
  return true;
}

}  // namespace

void Init(rex::ui::IUISystem& ui, rex::hid::IInputSystem& input) {
  g_ui = &ui;
  g_input = &input;
  g_watching = SDL_AddEventWatch(Watch, nullptr);
  if (!g_watching) {
    REXLOG_WARN("eatlead_cursor: can't watch input, the pointer stays as the SDK sets it: {}",
                SDL_GetError());
  }
}

void Shutdown() {
  if (g_watching) {
    SDL_RemoveEventWatch(Watch, nullptr);
    g_watching = false;
  }
}

void NotePad() {
  // Called on every pad read with input: only the change takes the lock's other path.
  Note([](Rule& rule) { return rule.OnPad(); });
}

void Reassert() {
  if (Hidden()) {
    Post(false);
  }
}

void Tick() {
  const int64_t now = NowMs();
  if (now - g_last_check_ms.load(std::memory_order_relaxed) < kCheckEveryMs || !Hidden()) {
    return;
  }
  g_last_check_ms.store(now, std::memory_order_relaxed);
  Post(false);
}

}  // namespace eatlead::cursor

// eatlead launcher - an ordinary window for the launcher's screens

#include "launcher_window.h"

#include <SDL3/SDL.h>

#include <rex/logging/log_category.h>
#include <rex/settings_registry.h>

namespace eatlead::launcher {

namespace {

constexpr std::string_view kFullscreen = "ui.fullscreen";

/** The SDK's window. It opens one; SDL shares its state with us through the one SDL3 library. */
SDL_Window* GameWindow(rex::ui::IUISystem& ui) {
  if (ui.IsHeadless() || !ui.HasWindow()) return nullptr;
  int count = 0;
  SDL_Window** windows = SDL_GetWindows(&count);
  if (!windows) return nullptr;
  SDL_Window* found = nullptr;
#ifdef _WIN32
  if (auto native = ui.GetNativeWindow()) {
    for (int i = 0; i < count && !found; ++i) {
      void* hwnd = SDL_GetPointerProperty(SDL_GetWindowProperties(windows[i]),
                                          SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
      if (hwnd == native->window) found = windows[i];
    }
  }
#endif
  if (!found && count == 1) found = windows[0];
  SDL_free(windows);
  if (!found) REXLOG_WARN("launcher: window: couldn't find the game's window ({} open)", count);
  return found;
}

/** Runs fn with the window on the UI thread, where SDL wants window calls. */
template <typename Fn>
void WithWindow(rex::ui::IUISystem& ui, Fn fn) {
  if (ui.IsHeadless()) return;
  (void)ui.RunSynchronous([&ui, &fn] {
    if (SDL_Window* window = GameWindow(ui)) fn(window);
  });
}

}  // namespace

void LauncherWindow::OpenWindowed(rex::ui::IUISystem& ui) {
  auto& fullscreen = ui.GetSettings().fullscreen;
  // The title layer sits under the config file and command line, so a player's choice still wins.
  if (fullscreen.GetLayer() <= rex::SettingLayer::kTitle) {
    if (auto set = fullscreen.Set(rex::SettingLayer::kTitle, false); !set) {
      REXLOG_WARN("launcher: window: couldn't open windowed: {}", set.error().GetDescription());
    }
  }
}

void LauncherWindow::Show() {
  if (shown_) return;
  WithWindow(ui_, [this](SDL_Window* window) {
    shown_ = true;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    was_maximized_ = (flags & SDL_WINDOW_MAXIMIZED) != 0;
    previous_.reset();
    if (flags & SDL_WINDOW_FULLSCREEN) {
      SDL_SetWindowFullscreen(window, false);
      SDL_SyncWindow(window);
    } else if (was_maximized_) {
      SDL_RestoreWindow(window);
      SDL_SyncWindow(window);
    } else {
      WindowRect rect;
      SDL_GetWindowPosition(window, &rect.x, &rect.y);
      SDL_GetWindowSize(window, &rect.width, &rect.height);
      previous_ = rect;
    }
    SDL_Rect usable{};
    if (!SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &usable)) {
      REXLOG_WARN("launcher: window: no work area ({}); leaving the size alone", SDL_GetError());
      return;
    }
    // Window coordinates per logical pixel: the display scale, less what the pixel density
    // already covers (1 on Windows, where window coordinates are pixels).
    const float density = SDL_GetWindowPixelDensity(window);
    const double scale = SDL_GetWindowDisplayScale(window) / (density > 0.0f ? density : 1.0f);
    WindowBorders borders;
    SDL_GetWindowBordersSize(window, &borders.top, &borders.left, &borders.bottom, &borders.right);
    const WindowRect rect =
        LauncherWindowRect({usable.x, usable.y, usable.w, usable.h}, scale, borders);
    SDL_SetWindowSize(window, rect.width, rect.height);
    SDL_SetWindowPosition(window, rect.x, rect.y);
    SDL_SyncWindow(window);
    SDL_RaiseWindow(window);
    REXLOG_INFO("launcher: window: {}x{} at {},{} (scale {:.2f}, work area {}x{})", rect.width,
                rect.height, rect.x, rect.y, scale, usable.w, usable.h);
  });
}

void LauncherWindow::Restore() {
  // Our title-layer value goes first, whether or not a screen showed: the SDK then applies the
  // player's own value through its settings watch, and nothing of ours reaches the config file.
  if (ui_.GetSettings().fullscreen.GetLayer() == rex::SettingLayer::kTitle) {
    if (auto reset = REX_SETTINGS().Reset(kFullscreen); !reset) {
      REXLOG_WARN("launcher: window: couldn't reset {}: {}", kFullscreen, reset.error().GetDescription());
    }
  }
  if (!shown_) return;
  shown_ = false;
  const bool fullscreen = ui_.GetSettings().fullscreen.Get();
  WithWindow(ui_, [this, fullscreen](SDL_Window* window) {
    if (previous_) {
      SDL_SetWindowSize(window, previous_->width, previous_->height);
      SDL_SetWindowPosition(window, previous_->x, previous_->y);
    } else if (was_maximized_) {
      SDL_MaximizeWindow(window);
    }
    // The exclusive display mode, if the player chose one, is still set on the window from when
    // the SDK opened it, so this returns to exclusive or borderless as before.
    SDL_SetWindowFullscreen(window, fullscreen);
    SDL_SyncWindow(window);
    REXLOG_INFO("launcher: window: handed to the game {}", fullscreen ? "fullscreen" : "windowed");
  });
}

}  // namespace eatlead::launcher

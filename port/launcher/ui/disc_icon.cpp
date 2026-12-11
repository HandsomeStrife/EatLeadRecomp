// eatlead launcher - the game's own icon from the player's disc. See disc_icon.h.

#include "disc_icon.h"

#include <rex/filesystem/xdbf.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/platform/native_window.h>
#include <rex/ui/ui_system.h>

#include "core/shortcut_icon.h"
#include "core/title_icon.h"
#include "core/window_icon.h"
#include "launcher.h"

#include <condition_variable>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace eatlead::launcher {

namespace {

DiscIconSettings g_settings;

rex::ui::IUISystem* g_ui = nullptr;
// Set once in DiscIconOnTitleLaunch, before the worker and the watch start; read-only after.
std::vector<uint8_t> g_png;
std::vector<uint8_t> g_ico;
fs::path g_ico_path;  // Empty in portable mode and under Recomp Launcher.
fs::path g_exe;

std::mutex g_mutex;
std::condition_variable_any g_cv;
bool g_pending = false;
std::unique_ptr<std::jthread> g_worker;
std::unique_ptr<rex::ScopeGuard> g_watch;

/** Writes title.ico when it's missing or different, then points the shortcuts at it or back. */
void ApplyToShortcuts(bool from_disc) {
  if (g_ico_path.empty()) return;  // Portable, or Recomp Launcher.
  bool icon_file = false;
  std::string error;
  if (from_disc) {
    switch (WriteIconIfChanged(g_ico_path, g_ico, &error)) {
      case IconWrite::kWritten:
        REXLOG_INFO("launcher: disc icon: wrote {}", kTitleIconName);
        icon_file = true;
        break;
      case IconWrite::kUnchanged:
        icon_file = true;
        break;
      case IconWrite::kFailed:
        // The shortcuts must not point at a file that isn't there: they get the exe's icon back.
        REXLOG_WARN("launcher: disc icon: {}", error);
        break;
    }
  }
  for (const fs::path& shortcut : InstallerShortcuts()) {
    // "Programs" or "Desktop": never the full path, which holds the player's user name.
    const std::string where = PathToUtf8(shortcut.parent_path().filename());
    const ShortcutResult result = UpdateShortcutIcon(shortcut, g_exe, g_ico_path, from_disc && icon_file);
    if (!result.error.empty()) {
      REXLOG_WARN("launcher: disc icon: {} shortcut: {}", where, result.error);
    } else if (result.change == ShortcutChange::kSetTitleIcon) {
      REXLOG_INFO("launcher: disc icon: {} shortcut now shows the disc icon", where);
    } else if (result.change == ShortcutChange::kRestoreExeIcon) {
      REXLOG_INFO("launcher: disc icon: {} shortcut shows the port's icon again", where);
    }
  }
}

void Work(std::stop_token stop) {
  for (;;) {
    {
      std::unique_lock lock(g_mutex);
      if (!g_cv.wait(lock, stop, [] { return g_pending; })) return;
      g_pending = false;
    }
    // The latest value: a few quick changes end in one pass with the last.
    ApplyToShortcuts(g_settings.from_disc.Get());
  }
}

/** The UI thread: the window and its taskbar button. */
void ApplyToWindow(bool from_disc) {
  auto native = g_ui->GetNativeWindow();
  if (!native || native->type != rex::NativeWindow::Type::kWin32 || !native->window) return;
  if (!from_disc) {
    ResetWindowIcon(native->window);
  } else if (!SetWindowIconFromPng(native->window, g_png)) {
    REXLOG_WARN("launcher: disc icon: Windows couldn't read the disc's image as a window icon");
  }
}

/** A change function: it must not wait, so it only hands the work on. */
void OnChange(bool from_disc) {
  {
    std::lock_guard lock(g_mutex);
    g_pending = true;
  }
  g_cv.notify_one();
  g_ui->PostTask([from_disc] { ApplyToWindow(from_disc); });
}

}  // namespace

DiscIconSettings& GetDiscIconSettings() {
  return g_settings;
}

void DiscIconOnTitleLaunch(rex::kernel::TitleRuntime& title, rex::ui::IUISystem& ui) {
  if (g_worker) return;  // Already running: the title launched before in this process.
  const std::unique_ptr<rex::filesystem::IXDBFTitleData> xdbf = title.GetTitleXDBF();
  const rex::filesystem::XDBFBlock image =
      xdbf && xdbf->IsValid() ? xdbf->GetIcon() : rex::filesystem::XDBFBlock{nullptr, 0};
  if (!image) {
    REXLOG_INFO("launcher: disc icon: the title has no image; the port's icon stays");
    return;
  }
  std::vector<uint8_t> png(image.buffer, image.buffer + image.size);
  const std::optional<PngSize> size = ReadPngSize(png);
  std::optional<std::vector<uint8_t>> ico = WrapPngAsIco(png);
  if (!ico) {
    REXLOG_WARN("launcher: disc icon: the title image ({} bytes) is not a PNG an icon can hold; "
                "the port's icon stays",
                png.size());
    return;
  }
  REXLOG_INFO("launcher: disc icon: {}x{} PNG on the disc ({} bytes)", size->width, size->height,
              png.size());
#ifdef _WIN32
  g_ui = &ui;
  g_png = std::move(png);
  g_ico = std::move(*ico);
  // Portable mode and Recomp Launcher keep no file and leave shortcuts alone (they have none of the
  // installer's); the window still shows the disc icon.
  const LauncherPaths paths = CurrentPaths();
  g_ico_path = TitleIconPath(paths);
  g_exe = CurrentExePath();
  if (g_ico_path.empty()) {
    REXLOG_INFO("launcher: disc icon: {}, the window only", paths.recomp_launcher ? "Recomp Launcher" : "portable mode");
  }
  g_worker = std::make_unique<std::jthread>(Work);
  g_watch = std::make_unique<rex::ScopeGuard>(g_settings.from_disc.Bind(OnChange));
#else
  (void)ui;
  REXLOG_INFO("launcher: disc icon: shortcuts and the window icon are Windows only");
#endif
}

void DiscIconShutdown() {
  // The watch first, so no change hands on work after the worker has gone.
  g_watch.reset();
  g_worker.reset();  // Asks it to stop and joins.
}

}  // namespace eatlead::launcher

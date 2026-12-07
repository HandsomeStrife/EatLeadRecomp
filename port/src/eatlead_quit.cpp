// eatlead - "Quit Game" / "Quit to Desktop" menu items and the exit path behind them.
// See notes/menu-quit.md.

#include "eatlead_quit.h"

#include "generated/default/eatlead_funcs.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <map>
#include <span>
#include <string>

#include <rex/filesystem/file_system.h>
#include <rex/kernel/guest_memory.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/ppc/hook.h>

namespace eatlead::quit {

namespace {

QuitSettings g_settings;

// Guest addresses, see notes/menu-quit.md.
constexpr u32 kLaunchData = 0x824F9378;    // char[0x80], read by main after GameMain returns
constexpr char kDashArcade[] = "XLNI_DASH_ARCADE";
constexpr u32 kConsoleOpOp = 0x0C;         // gcDoConsoleOp: op enum
constexpr u32 kConsoleOpQuitToDash = 0;    // op 0: launch data = XLNI_DASH_ARCADE, RequestExit
constexpr char kFrontEndMap[] = "maps\\ce314ea5f3f1f99e.map";

constexpr char kPatchDevice[] = "\\Device\\EatleadPatch";
constexpr char kPatchLink[] = "patch:";

// Set when the player confirms one of our quit items (gcDoConsoleOp op 0, which only our patched
// data uses) or the debug quit trigger fires. Read when the title exits.
std::atomic<bool> g_quit_requested{false};
// Set by the launch hook from what the game actually passes to XamLoaderLaunchTitle.
std::atomic<bool> g_exit_to_dashboard{false};

// Patched files: lower case path relative to the disc root -> guest address of "patch:\<path>".
std::map<std::string, u32> g_redirects;

std::chrono::steady_clock::time_point g_front_end_opened{};
std::atomic<bool> g_front_end_seen{false};
bool g_debug_fired = false;

std::string ReadGuestString(const u8* base, u32 addr, size_t max_len = 260) {
  std::string out;
  const char* p = reinterpret_cast<const char*>(base + addr);
  for (size_t i = 0; i < max_len && p[i]; ++i) {
    out.push_back(p[i]);
  }
  return out;
}

std::string Lower(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return s;
}

// "D:\Maps\X.map" or "game:\Maps\X.map" -> "maps\x.map"; empty for anything not on the disc.
std::string DiscRelative(const std::string& path) {
  const std::string lower = Lower(path);
  for (const char* prefix : {"d:\\", "game:\\"}) {
    const size_t n = std::strlen(prefix);
    if (lower.compare(0, n, prefix) == 0) {
      return lower.substr(n);
    }
  }
  return {};
}

void MarkQuitRequested(const char* source) {
  if (!g_quit_requested.exchange(true)) {
    REXLOG_INFO("eatlead_quit: quit to desktop requested ({})", source);
  }
}

}  // namespace

QuitSettings& Settings() {
  return g_settings;
}

rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) {
  g_quit_requested = false;
  g_exit_to_dashboard = false;
  g_front_end_seen = false;
  g_debug_fired = false;
  g_redirects.clear();
  if (!g_settings.menu_items.Get()) {
    REXLOG_INFO("eatlead_quit: menu items off (eatlead_quit.menu_items=false)");
    return {};
  }

  const std::filesystem::path dir = REX_PATHS().cache_root.Get() / "eatlead_patch";
  std::error_code ec;
  if (!std::filesystem::is_directory(dir, ec)) {
    REXLOG_WARN("eatlead_quit: no patch folder {}", dir.string());
    return {};
  }
  rex::filesystem::IFileSystem& fs = title.GetFileSystem();
  if (auto mounted = fs.Mount({kPatchDevice, rex::filesystem::ProviderType::kHostDirectory, dir,
                               rex::filesystem::MountFlags::kNone, {}});
      !mounted) {
    REXLOG_ERROR("eatlead_quit: cannot mount {}, {}", dir.string(), mounted.error().message);
    return {};
  }
  if (auto linked = fs.Link(kPatchLink, kPatchDevice); !linked) {
    REXLOG_ERROR("eatlead_quit: cannot link {}, {}", kPatchLink, linked.error().message);
    return {};
  }

  rex::kernel::GuestMemory& memory = title.GetGuestMemory();
  for (const auto& entry : std::filesystem::recursive_directory_iterator(dir, ec)) {
    if (!entry.is_regular_file()) {
      continue;
    }
    std::string rel = std::filesystem::relative(entry.path(), dir).string();
    for (char& c : rel) {
      if (c == '/') {
        c = '\\';
      }
    }
    const std::string guest_path = std::string(kPatchLink) + "\\" + rel;
    auto addr = memory.Allocate(0x1000, 0x1000, rex::kernel::GuestProtect::kReadWrite,
                                rex::kernel::GuestHeap::kSystem);
    if (!addr) {
      REXLOG_ERROR("eatlead_quit: guest allocation failed");
      break;
    }
    if (auto copied = memory.CopyTo(
            *addr, std::as_bytes(std::span(guest_path.c_str(), guest_path.size() + 1)));
        !copied) {
      REXLOG_ERROR("eatlead_quit: cannot write the guest path, {}", copied.error().message);
      break;
    }
    g_redirects[Lower(rel)] = *addr;
    REXLOG_INFO("eatlead_quit: serving {} from {}", rel, guest_path);
  }
  return {};
}

bool ShouldCloseOnTitleExit(rex::kernel::TitleExitReason reason) {
  const bool requested = g_quit_requested.load();
  const bool to_dashboard = g_exit_to_dashboard.load();
  const bool close = reason == rex::kernel::TitleExitReason::kNormalExit && requested &&
                     to_dashboard;
  REXLOG_INFO("eatlead_quit: title exit, reason {} quit_requested {} to_dashboard {} -> {}",
              static_cast<int>(reason), requested, to_dashboard,
              close ? "close the app" : "stock prompt");
  return close;
}

}  // namespace eatlead::quit

using namespace eatlead::quit;

// CRT CreateFileA(path, ...). Every disc file the game loads comes through here; patched files are
// served from the patch: mount instead.
REX_HOOK_RAW(sub_82268A50) {
  const std::string path = ReadGuestString(base, ctx.r3.u32);
  const std::string rel = DiscRelative(path);
  if (rel == kFrontEndMap && !g_front_end_seen.exchange(true)) {
    g_front_end_opened = std::chrono::steady_clock::now();
  }
  if (rel.ends_with(".map")) {
    // A map load, for logs and autoplay's wait_for (notes/autoplay.md).
    REXLOG_INFO("eatlead: loading {}", rel);
  }
  if (!rel.empty()) {
    if (auto it = g_redirects.find(rel); it != g_redirects.end()) {
      REXLOG_INFO("eatlead_quit: {} -> {}", path, ReadGuestString(base, it->second));
      ctx.r3.u64 = it->second;
    }
  }
  __imp__sub_82268A50(ctx, base);
}

// gcDoConsoleOp::Execute. Op 0 ("quit to dashboard") is never used by the retail data, only by the
// items the patch adds, so seeing it means the player confirmed one of them.
REX_HOOK_RAW(sub_821974D8) {
  const u32 self = ctx.r3.u32;
  const u32 op = __builtin_bswap32(*reinterpret_cast<const u32*>(base + self + kConsoleOpOp));
  if (op == kConsoleOpQuitToDash) {
    MarkQuitRequested("menu");
  }
  __imp__sub_821974D8(ctx, base);
}

// main's post-GameMain launch (0x82269860(launch_data, flags)): records where the game is going.
// "XLNI_DASH_ARCADE" means the dashboard (console op 0); an empty string relaunches the game
// (console op 1, e.g. "Return to Title Screen" after a storage device is removed).
REX_HOOK_RAW(sub_82269860) {
  const std::string data = ctx.r3.u32 ? ReadGuestString(base, ctx.r3.u32, 0x80) : std::string();
  g_exit_to_dashboard = data == kDashArcade;
  REXLOG_INFO("eatlead_quit: game exit, launch data '{}'", data);
  __imp__sub_82269860(ctx, base);
}

// KeepRunning (0x8209B248), polled by every game loop on the main thread. Hosts the debug triggers,
// so they run on the game's own thread exactly where a script action would.
REX_HOOK_RAW(sub_8209B248) {
  if (!g_debug_fired && g_front_end_seen.load()) {
    const i32 quit_after = g_settings.debug_quit_after_s.Get();
    const i32 relaunch_after = g_settings.debug_relaunch_after_s.Get();
    const auto elapsed = std::chrono::steady_clock::now() - g_front_end_opened;
    if (quit_after > 0 && elapsed >= std::chrono::seconds(quit_after)) {
      // What console op 0 does: launch data = XLNI_DASH_ARCADE, then RequestExit.
      g_debug_fired = true;
      MarkQuitRequested("debug_quit_after_s");
      std::memcpy(base + kLaunchData, kDashArcade, sizeof(kDashArcade));
      sub_82093630(ctx, base);
    } else if (relaunch_after > 0 && elapsed >= std::chrono::seconds(relaunch_after)) {
      // What console op 1 does: RequestExit with the launch data left empty (relaunch).
      g_debug_fired = true;
      REXLOG_INFO("eatlead_quit: debug relaunch exit (console op 1)");
      sub_82093630(ctx, base);
    }
  }
  __imp__sub_8209B248(ctx, base);
}

// TEMP DEBUG: object reader trace inside the patched widget range.
REX_HOOK_RAW(sub_82099640) {
  auto be32 = [&](u32 a) { return __builtin_bswap32(*reinterpret_cast<const u32*>(base + a)); };
  const u32 reader = ctx.r3.u32;
  const u32 stream = be32(be32(reader));
  const u32 tell = be32(stream + (be32(stream + 0xC) + 5) * 4) + be32(stream + 0x10);
  const bool trace = g_front_end_seen.load() && tell >= 0x647800 && tell < 0x648300;
  if (trace) {
    const u32 type = be32(be32(stream + (be32(stream + 0xC) + 5) * 4) + be32(stream + 0x10) - be32(stream + 0x10) + be32(stream + 0x10));
    (void)type;
    REXLOG_INFO("eatlead_quit TRACE obj at tell {:08X} stream {:08X} idx {} off {:08X}", tell, stream, be32(stream + 0xC), be32(stream + 0x10));
  }
  __imp__sub_82099640(ctx, base);
  if (trace) {
    REXLOG_INFO("eatlead_quit TRACE  -> {:08X}", ctx.r3.u32);
  }
}

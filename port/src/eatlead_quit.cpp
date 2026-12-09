// eatlead - "Quit Game" (main menu) and "Quit to Desktop" (pause menu), and the exit path behind
// them. The menu items are data (eatlead_quit_data.cpp); this file serves that data and turns a YES
// in their confirmation into the game's own quit-to-dashboard exit. See notes/menu-quit.md.

#include "eatlead_quit.h"

#include "eatlead_dialog_ops.h"
#include "eatlead_quit_data.h"
#include "generated/default/eatlead_funcs.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <span>
#include <string>
#include <vector>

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
constexpr u32 kLaunchData = 0x824F9378;  // char[0x80], passed to XamLoaderLaunchTitle by main
constexpr char kDashArcade[] = "XLNI_DASH_ARCADE";

constexpr char kPatchDevice[] = "\\Device\\EatleadPatch";
constexpr char kPatchLink[] = "patch:";

// Set when the player says YES to one of our confirmations (or the debug quit fires).
std::atomic<bool> g_quit_requested{false};
// What the game actually passes to XamLoaderLaunchTitle when it ends.
std::atomic<bool> g_exit_to_dashboard{false};

// Patched files: lower case disc-relative path -> guest address of "patch:\<path>".
std::map<std::string, u32> g_redirects;
u32 g_main_menu_show_dialog_pos = 0;
u32 g_pause_show_dialog_pos = 0;
u32 g_options_show_dialog_pos = 0;
std::atomic<u32> g_pc_settings_op{0};  // the PC Settings row's ShowDialog op in DG_Options

// The data reader (one stream object, reused for every file) and which patched file it last opened;
// the objects the confirmations are recognised by are recorded while those files load.
enum class DataFile : u8 { kOther, kFrontEnd, kGame };
std::atomic<u32> g_data_stream{0};
std::atomic<DataFile> g_data_file{DataFile::kOther};
std::atomic<u32> g_main_menu_confirm{0}, g_pause_confirm{0}, g_yes_hide{0}, g_no_hide{0};
enum class Confirm : u8 { kNone, kMainMenu, kPause };
std::atomic<Confirm> g_confirm{Confirm::kNone};

std::chrono::steady_clock::time_point g_front_end_opened{};
std::atomic<bool> g_front_end_seen{false};
bool g_debug_fired = false;

u32 Load32(const u8* base, u32 addr) {
  return __builtin_bswap32(*reinterpret_cast<const u32*>(base + addr));
}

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

// "D:\Maps\X.map", "D:/Maps/X.map" or "game:\Maps\X.map" -> "maps\x.map"; empty for anything not
// on the disc.
std::string DiscRelative(const std::string& path) {
  std::string lower = Lower(path);
  std::replace(lower.begin(), lower.end(), '/', '\\');
  for (const char* prefix : {"d:\\", "game:\\"}) {
    const size_t n = std::strlen(prefix);
    if (lower.compare(0, n, prefix) == 0) {
      return lower.substr(n);
    }
  }
  return {};
}

// What console op 0 ("quit to dashboard") does: launch data = XLNI_DASH_ARCADE, then RequestExit.
// Runs on the game's main thread, from a hook. The call runs on the hook's registers, which the op
// that follows still needs, so they are put back (RequestExit is a leaf today, but r3, CR and CTR
// would not survive a non-leaf).
void QuitGame(PPCContext& ctx, u8* base, const char* source) {
  if (!g_quit_requested.exchange(true)) {
    REXLOG_INFO("eatlead_quit: quit to desktop requested ({})", source);
  }
  std::memcpy(base + kLaunchData, kDashArcade, sizeof(kDashArcade));
  const PPCContext saved = ctx;
  sub_82093630(ctx, base);
  ctx = saved;
}

// Dialog ops (eatlead_dialog_ops). Show: the last dialog shown is the one a DG_YesNo answer belongs
// to. Hide: DG_YesNo's YES and NO close it with 1 and 0; YES on one of our confirmations quits.
// The pause menu's retail YES actions (fade, load the title map) still start, but the level loops
// end first.
bool OnDialogOp(dialog_ops::Kind kind, u32 op, PPCContext& ctx, u8* base) {
  if (op == 0) {
    return false;
  }
  if (kind == dialog_ops::Kind::kShow) {
    Confirm shown = Confirm::kNone;
    if (op == g_main_menu_confirm.load()) {
      shown = Confirm::kMainMenu;
    } else if (op == g_pause_confirm.load()) {
      shown = Confirm::kPause;
    }
    g_confirm = shown;
    if (shown != Confirm::kNone) {
      REXLOG_INFO("eatlead_quit: {} confirmation shown",
                  shown == Confirm::kMainMenu ? "main menu" : "pause");
    }
  } else if (op == g_yes_hide.load()) {
    const Confirm answered = g_confirm.exchange(Confirm::kNone);
    if (answered == Confirm::kMainMenu) {
      QuitGame(ctx, base, "main menu Quit Game");
    } else if (answered == Confirm::kPause) {
      QuitGame(ctx, base, "pause Quit to Desktop");
    }
  } else if (op == g_no_hide.load()) {
    if (g_confirm.exchange(Confirm::kNone) != Confirm::kNone) {
      REXLOG_INFO("eatlead_quit: confirmation answered NO");
    }
  }
  return false;
}

}  // namespace

QuitSettings& Settings() {
  return g_settings;
}

u32 PcSettingsOp() {
  return g_pc_settings_op.load();
}

rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) {
  dialog_ops::AddListener(OnDialogOp);
  g_quit_requested = false;
  g_exit_to_dashboard = false;
  g_front_end_seen = false;
  g_debug_fired = false;
  g_data_stream = 0;
  g_data_file = DataFile::kOther;
  g_main_menu_confirm = 0;
  g_pause_confirm = 0;
  g_yes_hide = 0;
  g_no_hide = 0;
  g_confirm = Confirm::kNone;
  g_pc_settings_op = 0;
  g_redirects.clear();
  // The menu data always adds PC Settings to the game's Options; menu_items adds the quit rows.
  const bool quit_rows = g_settings.menu_items.Get();
  if (!quit_rows) {
    REXLOG_INFO("eatlead_quit: quit items off (eatlead_quit.menu_items=false), PC Settings only");
  }

  // Any failure here leaves the retail menus; the game itself still runs.
  rex::filesystem::IFileSystem& fs = title.GetFileSystem();
  auto built = data::Build(fs, REX_PATHS().cache_root.Get() / "eatlead_patch", quit_rows);
  if (!built) {
    REXLOG_WARN("eatlead_quit: menu items disabled, {}", built.error().message);
    return {};
  }
  g_main_menu_show_dialog_pos = built->main_menu_show_dialog;
  g_pause_show_dialog_pos = built->pause_show_dialog;
  g_options_show_dialog_pos = built->options_show_dialog;
  if (auto mounted = fs.Mount({kPatchDevice, rex::filesystem::ProviderType::kHostDirectory,
                               built->dir, rex::filesystem::MountFlags::kNone, {}});
      !mounted) {
    REXLOG_WARN("eatlead_quit: menu items disabled, cannot mount {}: {}", built->dir.string(),
                mounted.error().message);
    return {};
  }
  if (auto linked = fs.Link(kPatchLink, kPatchDevice); !linked) {
    REXLOG_WARN("eatlead_quit: menu items disabled, cannot link {}: {}", kPatchLink,
                linked.error().message);
    return {};
  }

  rex::kernel::GuestMemory& memory = title.GetGuestMemory();
  std::vector<std::string> files = {"Games\\0000000100000001.gam"};
  if (built->front_end_patched) {
    files.push_back("Maps\\CE314EA5F3F1F99E.map");
  }
  for (const char* lang : {"eng", "fre", "ger", "ita", "spa"}) {
    files.push_back(std::string("Games\\") + lang + "\\0000000100000001.loc");
  }
  std::map<std::string, u32> redirects;
  for (const std::string& rel : files) {
    const std::string guest_path = std::string(kPatchLink) + "\\" + rel;
    auto addr = memory.Allocate(0x1000, 0x1000, rex::kernel::GuestProtect::kReadWrite,
                                rex::kernel::GuestHeap::kSystem);
    if (!addr || !memory.CopyTo(*addr, std::as_bytes(std::span(guest_path.c_str(),
                                                                guest_path.size() + 1)))) {
      REXLOG_WARN("eatlead_quit: menu items disabled, guest allocation failed");
      return {};
    }
    redirects[Lower(rel)] = *addr;
  }
  g_redirects = std::move(redirects);
  REXLOG_INFO("eatlead_quit: serving patched menu data from {}", built->dir.string());
  return {};
}

bool ShouldCloseOnTitleExit(rex::kernel::TitleExitReason reason) {
  const bool requested = g_quit_requested.load();
  const bool to_dashboard = g_exit_to_dashboard.load();
  const bool close =
      reason == rex::kernel::TitleExitReason::kNormalExit && requested && to_dashboard;
  REXLOG_INFO("eatlead_quit: title exit, reason {} quit_requested {} to_dashboard {} -> {}",
              static_cast<int>(reason), requested, to_dashboard,
              close ? "close the app" : "stock prompt");
  return close;
}

}  // namespace eatlead::quit

using namespace eatlead::quit;
namespace qdata = eatlead::quit::data;

// CRT CreateFileA(path, ...). Every disc file the game loads comes through here; patched files are
// served from the patch: mount instead.
REX_HOOK_RAW(sub_82268A50) {
  const std::string rel = DiscRelative(ReadGuestString(base, ctx.r3.u32));
  if (rel == qdata::kFrontEndMap && !g_front_end_seen.exchange(true)) {
    g_front_end_opened = std::chrono::steady_clock::now();
  }
  if (rel.ends_with(".map")) {
    // A map load, for logs and autoplay's wait_for (notes/autoplay.md).
    REXLOG_INFO("eatlead: loading {}", rel);
  }
  if (!rel.empty()) {
    if (auto it = g_redirects.find(rel); it != g_redirects.end()) {
      REXLOG_DEBUG("eatlead_quit: {} -> patch:", rel);
      ctx.r3.u64 = it->second;
    }
  }
  __imp__sub_82268A50(ctx, base);
}

// Opens a data file by path ("D:/Games/...") and returns the reader stream. Remembers which file
// the stream now reads, so objects of the two patched data files can be found by position.
REX_HOOK_RAW(sub_82098860) {
  const std::string rel = DiscRelative(ReadGuestString(base, ctx.r3.u32));
  __imp__sub_82098860(ctx, base);
  if (g_redirects.empty() || ctx.r3.u32 == 0) {
    return;
  }
  g_data_stream = ctx.r3.u32;
  g_data_file = rel == qdata::kFrontEndMap ? DataFile::kFrontEnd
                : rel == qdata::kGameData  ? DataFile::kGame
                                           : DataFile::kOther;
}

// Creates the next object of a data stream; its type id is at the stream position. Records the
// objects the confirmations are recognised by.
REX_HOOK_RAW(sub_82099640) {
  const u32 slot = ctx.r6.u32;
  u32 stream = 0;
  u32 position = 0;
  if (!g_redirects.empty()) {
    stream = Load32(base, Load32(base, ctx.r3.u32));
    position = Load32(base, stream + (Load32(base, stream + 0xC) + 5) * 4) +
               Load32(base, stream + 0x10);
  }
  __imp__sub_82099640(ctx, base);
  if (stream == 0 || stream != g_data_stream.load()) {
    return;
  }
  const u32 object = Load32(base, slot);
  const DataFile file = g_data_file.load();
  if (file == DataFile::kFrontEnd && position == g_main_menu_show_dialog_pos) {
    g_main_menu_confirm = object;
    REXLOG_INFO("eatlead_quit: main menu Quit Game item loaded (confirmation {:08X})", object);
  } else if (file == DataFile::kGame) {
    if (position == g_pause_show_dialog_pos) {
      g_pause_confirm = object;
      REXLOG_INFO("eatlead_quit: pause Quit to Desktop item loaded (confirmation {:08X})",
                  object);
    } else if (position == g_options_show_dialog_pos) {
      g_pc_settings_op = object;
      REXLOG_INFO("eatlead_quit: Options PC Settings item loaded (op {:08X})", object);
    } else if (position == qdata::kGameYesNoYesHide) {
      g_yes_hide = object;
    } else if (position == qdata::kGameYesNoNoHide) {
      g_no_hide = object;
    }
  }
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
// so they run on the game's own thread like a script action would.
REX_HOOK_RAW(sub_8209B248) {
  if (!g_debug_fired && g_front_end_seen.load()) {
    const i32 quit_after = g_settings.debug_quit_after_s.Get();
    const i32 relaunch_after = g_settings.debug_relaunch_after_s.Get();
    const auto elapsed = std::chrono::steady_clock::now() - g_front_end_opened;
    if (quit_after > 0 && elapsed >= std::chrono::seconds(quit_after)) {
      g_debug_fired = true;
      QuitGame(ctx, base, "debug_quit_after_s");
    } else if (relaunch_after > 0 && elapsed >= std::chrono::seconds(relaunch_after)) {
      // What console op 1 does: RequestExit with the launch data left empty (relaunch).
      g_debug_fired = true;
      REXLOG_INFO("eatlead_quit: debug relaunch exit (console op 1)");
      sub_82093630(ctx, base);
    }
  }
  __imp__sub_8209B248(ctx, base);
}

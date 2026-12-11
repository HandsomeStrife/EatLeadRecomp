// eatlead - resume where you left off. See eatlead_resume.h, eatlead_resume_logic.h and
// notes/savestate.md section 3.
//
// The walk (ResumeFlow) is fed from: the world tick (game thread, also on the title and in menus),
// the dialog ops (eatlead_dialog_ops), the save-game ops (the hook below), map file opens
// (eatlead_game_state, another thread) and a pad filter (BACK held, the player's own presses).
// Its presses go in through eatlead_pad_inject, after the pad filters, so the filter never sees
// them as the player's.

#include "eatlead_resume.h"

#include "generated/default/eatlead_funcs.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <system_error>

#include <rex/hid/input_system.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

#include "eatlead_dialog_ops.h"
#include "eatlead_game_options.h"
#include "eatlead_game_state.h"
#include "eatlead_pad.h"
#include "eatlead_resume_logic.h"
#include "eatlead_settings.h"

namespace eatlead::resume {

namespace {

ResumeSettings g_settings;

constexpr char kFrontEndMap[] = "maps\\ce314ea5f3f1f99e.map";

rex::hid::IInputSystem* g_input = nullptr;
std::filesystem::path g_user_root;

std::mutex g_mutex;  // the flow: game thread, the map-open thread
ResumeFlow g_flow;
std::atomic<bool> g_running{false};  // a cheap check before taking the mutex

// Pad filter (polling thread) -> game thread.
std::atomic<uint32_t> g_back_held{0};  // a bit per pad
std::atomic<bool> g_player_pressed{false};
PadSample g_previous[4] = {};

int64_t NowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void LogChange() {  // g_mutex held
  if (const char* why = g_flow.TakeLog()) {
    REXLOG_INFO("eatlead_resume: {}", why);
  }
  g_running.store(g_flow.Running());
}

u32 Load32(u8* base, u32 addr) {
  return __builtin_bswap32(*reinterpret_cast<const u32*>(base + addr));
}

// A script op's own debug text (its ToString, vtable slot 0x60), called on the guest stack below
// the caller's frame (as eatlead_glyphs.cpp does for dialog ops).
std::string PrintOp(PPCContext& ctx, u8* base, u32 op) {
  const u32 printer = Load32(base, Load32(base, op) + 0x60);
  PPCFunc* fn = rex::ppc::ResolveFunction(printer);
  if (!fn) {
    return {};
  }
  const PPCContext saved = ctx;
  const u32 sp = ctx.r1.u32;
  const u32 buffer = (sp - 0x500) & ~0xFu;
  constexpr u32 kBufferSize = 0x300;
  std::memset(base + buffer, 0, kBufferSize);
  ctx.r1.u32 = sp - 0xA00;
  ctx.r3.u32 = op;
  ctx.r4.u32 = buffer;
  fn(ctx, base);
  const char* text = reinterpret_cast<const char*>(base + buffer);
  std::string out(text, strnlen(text, kBufferSize - 1));
  ctx = saved;
  return out;
}

std::string Words(u8* base, u32 addr, u32 count) {
  std::string out;
  for (u32 i = 0; i < count; ++i) {
    char word[12];
    std::snprintf(word, sizeof(word), "%s%08X", i ? " " : "", Load32(base, addr + i * 4));
    out += word;
  }
  return out;
}

// A save file of this title on disk: <user_root>/<profile>/445007EB/.../Save<n>.sav, not empty.
// Only the first guard; the walk itself checks what the game says about it.
bool SaveOnDisk(const std::filesystem::path& user_root) {
  std::error_code ec;
  for (const auto& profile : std::filesystem::directory_iterator(user_root, ec)) {
    const std::filesystem::path title = profile.path() / "445007EB";
    if (!std::filesystem::is_directory(title, ec)) {
      continue;
    }
    for (auto it = std::filesystem::recursive_directory_iterator(title, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
      const std::string name = it->path().filename().string();
      if (it->is_regular_file(ec) && name.starts_with("Save") && name.ends_with(".sav") &&
          it->file_size(ec) > 0) {
        return true;
      }
    }
  }
  return false;
}

void OnFrame() {
  if (!g_running.load()) {
    return;
  }
  const bool shift = g_input && g_input->IsKeyDown(rex::VirtualKey::kShift);
  const bool back = g_back_held.load() != 0;
  const bool player = g_player_pressed.exchange(false);
  const bool title_up = game_state::CurrentMap() == kFrontEndMap && game_state::Paused();
  uint16_t press = 0;
  {
    std::lock_guard lock(g_mutex);
    if (shift || back) {
      g_flow.OnBypassHeld();
    }
    if (player) {
      g_flow.OnPlayerInput();
    }
    press = g_flow.Tick(NowMs(), title_up);
    LogChange();
  }
  if (press) {
    game_state::PressButtons(press);
  }
}

void OnMap(const std::string& map) {
  if (!g_running.load()) {
    return;
  }
  std::lock_guard lock(g_mutex);
  g_flow.OnMap(map, map == kFrontEndMap);
  LogChange();
}

// Watches only: never consumes the op.
bool OnDialogOp(dialog_ops::Kind kind, u32 op, PPCContext& ctx, u8* base) {
  const bool log = g_settings.debug_log.Get();
  if ((kind != dialog_ops::Kind::kShow || !g_running.load()) && !log) {
    return false;
  }
  const std::string text = PrintOp(ctx, base, op);
  if (log) {
    REXLOG_INFO("eatlead_resume: {} '{}'", kind == dialog_ops::Kind::kShow ? "show" : "hide", text);
  }
  if (kind != dialog_ops::Kind::kShow || !g_running.load()) {
    return false;
  }
  std::lock_guard lock(g_mutex);
  g_flow.OnDialog(text, NowMs());
  LogChange();
  return false;
}

// BACK held on any pad, and the player's own input: buttons, sticks, triggers (IsPlayerInput).
// The walk's own presses go in after the filters, so they never show here.
void PadFilter(uint32_t user, pad::Gamepad& pad, bool& connected) {
  if (user >= 4 || !g_running.load(std::memory_order_relaxed)) {
    return;
  }
  PadSample now;
  if (connected) {
    now = {pad.buttons, pad.left_trigger, pad.right_trigger, pad.lx, pad.ly, pad.rx, pad.ry};
  }
  if (now.buttons & ResumeFlow::kButtonBack) {
    g_back_held.fetch_or(1u << user);
  } else {
    g_back_held.fetch_and(~(1u << user));
  }
  if (IsPlayerInput(g_previous[user], now)) {
    g_player_pressed.store(true);
  }
  g_previous[user] = now;
}

}  // namespace

ResumeSettings& Settings() {
  return g_settings;
}

void Init(rex::hid::IInputSystem& input) {
  g_input = &input;
}

void OnTitleLaunch(const std::filesystem::path& user_root) {
  // Read now, not at OnInit: the launcher settles the save slot between the two.
  g_user_root = user_root;
  const bool enabled = eatlead::Settings().resume_on_launch.Get();
  if (enabled) {
    REXLOG_INFO("eatlead_resume: looking for a save in {}", g_user_root.string());
  }
  {
    std::lock_guard lock(g_mutex);
    g_flow.Start(enabled, enabled && SaveOnDisk(g_user_root), NowMs());
    LogChange();
  }
  if (g_settings.debug_log.Get()) {
    dialog_ops::AddListener(OnDialogOp);  // every dialog, for the logging pass
  }
  if (!enabled) {
    return;
  }
  pad::AddFilter(PadFilter);
  game_state::AddFrameCallback(OnFrame);
  game_state::AddMapCallback(OnMap);
  dialog_ops::AddListener(OnDialogOp);
}

}  // namespace eatlead::resume

using namespace eatlead::resume;

// gcDoSaveGameOp::Execute (vtable 0x8200B6F0, op at +0x0C, params at +0x10..+0x1C).
REX_HOOK_RAW(sub_82235138) {
  const u32 op = ctx.r3.u32;
  const bool log = g_settings.debug_log.Get();
  const u32 number = Load32(base, op + 0x0C);
  std::string text;
  if (log) {
    text = PrintOp(ctx, base, op);
  }
  if (g_running.load()) {
    std::lock_guard lock(g_mutex);
    g_flow.OnSaveOp(static_cast<int>(number), NowMs());
    LogChange();
  }
  __imp__sub_82235138(ctx, base);
  eatlead::game_options::AfterSaveOp(static_cast<int>(number));
  if (log) {
    REXLOG_INFO("eatlead_resume: save op {:08X} op {} params {} -> {} '{}'", op, number,
                Words(base, op + 0x10, 4), ctx.r3.u32, text);
  }
}

// gcDoLoadMap::Execute (vtable 0x8200AFB0, 0x38 bytes; factory 0x821AD3F0, class id 0xB2). New Game
// loads through it; Continue does not (the save ops load the saved map). Logged for the notes.
REX_HOOK_RAW(sub_82183918) {
  const u32 op = ctx.r3.u32;
  if (g_settings.debug_log.Get()) {
    REXLOG_INFO("eatlead_resume: load map op {:08X} fields {} '{}'", op, Words(base, op + 0x08, 12),
                PrintOp(ctx, base, op));
  }
  __imp__sub_82183918(ctx, base);
}

// eatlead - what the game is doing right now, for the flow features (presses go through
// eatlead_pad_inject).
// See notes/qol-flow.md, "Flow".
//
// Its mid hooks sit at addresses no other feature uses (the cutscene skip has its own world tick and
// pad poll hooks), so the features stay independent.

#include "eatlead_game_state.h"

#include "eatlead_pad_inject.h"

#include "generated/default/eatlead_funcs.h"

#include <atomic>
#include <chrono>
#include <mutex>
#include <vector>

#include <rex/kernel/heap.h>
#include <rex/kernel/thread_state.h>
#include <rex/logging/log_category.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/ppc/midasm.h>

namespace eatlead::game_state {

namespace {

GameStateSettings g_settings;

using Clock = std::chrono::steady_clock;

// Guest addresses, see notes/qol-flow.md.
constexpr u32 kCineManagers = 0x824FA3E8;      // u32[2], indexed by [kCineManagerIndex]
constexpr u32 kCineManagerIndex = 0x824FA3F0;
constexpr u32 kCineController = 0xF8;          // manager: the running cinematic, 0 when none
constexpr u32 kCineSkippable = 0xC4;           // manager: u8, the content allows the START skip
constexpr char kFrontEndMap[] = "maps\\ce314ea5f3f1f99e.map";

constexpr auto kTickWindow = std::chrono::milliseconds(150);

// Written on the guest main thread. Atomic: the FOV hook reads them from the camera update.
std::atomic<bool> g_paused = false;
std::atomic<Clock::time_point> g_last_gameplay_camera{};
// Guest main thread.
Clock::time_point g_first_frame{};
Clock::time_point g_last_world_tick{};
Clock::time_point g_last_movie_frame{};
u32 g_camera_writes = 0;  // debug: per-second count
Clock::time_point g_camera_count_since{};
// Written by the loader thread (file opens), read by the game thread.
std::mutex g_map_mutex;
std::string g_current_map;
std::vector<FrameCallback> g_frame_callbacks;
std::vector<MapCallback> g_map_callbacks;

u8* Membase() {
  return rex::kernel::ThreadState::Get()->GetAddressSpace()->GetVirtualMembase();
}

u32 Load32(u8* base, u32 addr) {
  return __builtin_bswap32(*rex::memory::GuestPtr<const u32*>(base, addr));
}

std::string Lower(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return s;
}

void Log(std::string_view what) {
  if (g_settings.log_game_state.Get()) {
    REXLOG_INFO("eatlead: game_state: {}", what);
  }
}

}  // namespace

GameStateSettings& Settings() {
  return g_settings;
}

bool Paused() {
  return g_paused;
}

bool WorldTicking() {
  return Clock::now() - g_last_world_tick < kTickWindow;
}

bool GameplayCameraActive() {
  return Clock::now() - g_last_gameplay_camera.load() < kTickWindow;
}

bool MoviePlaying() {
  return Clock::now() - g_last_movie_frame < kTickWindow;
}

bool Readable(u32 addr, u32 size) {
  auto* space = rex::kernel::ThreadState::Get()->GetAddressSpace();
  for (u32 page : {addr, addr + size - 1}) {
    rex::kernel::BaseHeap* heap = space->LookupHeap(page);
    u32 protect = 0;
    u32 state = 0;
    if (!heap || !heap->QueryProtect(page, &protect, &state) ||
        !(state & rex::kernel::kMemoryAllocationCommit) ||
        !(protect & rex::kernel::kMemoryProtectRead)) {
      return false;
    }
  }
  return true;
}

u32 ActiveCineManager() {
  u8* base = Membase();
  const u32 index = Load32(base, kCineManagerIndex);
  if (index > 1) {
    static bool logged = false;
    if (!logged) {
      logged = true;
      REXLOG_WARN("eatlead: game_state: unexpected cine manager index {}", index);
    }
    return 0;
  }
  const u32 manager = Load32(base, kCineManagers + index * 4);
  if (manager == 0 || !Readable(manager, kCineController + 4) ||
      Load32(base, manager + kCineController) == 0) {
    return 0;
  }
  return manager;
}

bool CutsceneActive(bool* retail_skippable) {
  const u32 manager = ActiveCineManager();
  if (manager == 0) {
    return false;
  }
  u8* base = Membase();
  if (retail_skippable) {
    *retail_skippable = *rex::memory::GuestPtr<const u8*>(base, manager + kCineSkippable) != 0;
  }
  return true;
}

bool InGameplayMap() {
  std::lock_guard lock(g_map_mutex);
  return !g_current_map.empty() && g_current_map != kFrontEndMap;
}

bool InFrontEndMap() {
  std::lock_guard lock(g_map_mutex);
  return g_current_map == kFrontEndMap;
}

std::string CurrentMap() {
  std::lock_guard lock(g_map_mutex);
  return g_current_map;
}

double SecondsSinceFirstFrame() {
  if (g_first_frame == Clock::time_point{}) {
    return 0.0;
  }
  return std::chrono::duration<double>(Clock::now() - g_first_frame).count();
}

bool LogEnabled() {
  return g_settings.log_game_state.Get();
}

void PressButtons(u16 buttons, int polls) {
  pad_inject::PressButtons(buttons, polls);
}

void AddFrameCallback(FrameCallback callback) {
  g_frame_callbacks.push_back(callback);
}

void AddMapCallback(MapCallback callback) {
  g_map_callbacks.push_back(callback);
}

}  // namespace eatlead::game_state

using namespace eatlead::game_state;

// World tick 0x8225E028, one instruction after the cutscene feature's hook: r31 is "paused" (level
// flag 0x20 or the pause stack). Runs every gameplay and front end frame, also while paused.
REX_MIDASM_HOOK(EatleadStateWorldTick, (u32 paused)) {
  const Clock::time_point now = Clock::now();
  if (g_first_frame == Clock::time_point{}) {
    g_first_frame = now;
  }
  const bool now_paused = (paused & 0xFF) != 0;
  if (g_paused.exchange(now_paused) != now_paused) {
    Log(now_paused ? "paused" : "unpaused");
  }
  g_last_world_tick = now;

  for (FrameCallback callback : g_frame_callbacks) {
    callback();
  }
}
REX_MIDASM_AT(EatleadStateWorldTick, 0x8225E06C, before, r31);

// PlayMovie's loop head (0x8225D958): a movie frame is being decoded.
REX_MIDASM_HOOK(EatleadStateMovieFrame, (u32 unused)) {
  (void)unused;
  g_last_movie_frame = Clock::now();
}
REX_MIDASM_AT(EatleadStateMovieFrame, 0x8225DBD0, before, r30);

// CRT CreateFileA body (0x82268A50; the quit feature's hook calls it): r3 is the path.
REX_MIDASM_HOOK(EatleadStateFileOpen, (u32 path_addr)) {
  if (path_addr == 0) {
    return;
  }
  u8* base = Membase();
  std::string path;
  const char* p = rex::memory::GuestPtr<const char*>(base, path_addr);
  for (size_t i = 0; i < 260 && p[i]; ++i) {
    path.push_back(p[i]);
  }
  path = Lower(path);
  if (const size_t cin = path.find("cinematics\\"); cin != std::string::npos) {
    Log("cinematic file " + path.substr(cin));
    return;
  }
  const size_t maps = path.find("maps\\");
  if (maps == std::string::npos || path.size() < 4 || path.compare(path.size() - 4, 4, ".map")) {
    return;
  }
  const std::string map = path.substr(maps);
  {
    std::lock_guard lock(g_map_mutex);
    g_current_map = map;
  }
  Log("map " + map);
  for (MapCallback callback : g_map_callbacks) {
    callback(map);
  }
}
REX_MIDASM_AT(EatleadStateFileOpen, 0x82268A50, before, r3);

// gcValCameraVariable set (0x822599C8), the store of camera variable 9 (state +0x110, the wanted
// heading). The player camera script writes it every gameplay frame (notes/kbm.md 3.2); cutscenes,
// menus and other screens with their own cameras don't.
REX_MIDASM_HOOK(EatleadStateGameplayCamera, (u32 unused)) {
  (void)unused;
  const Clock::time_point now = Clock::now();
  g_last_gameplay_camera = now;
  ++g_camera_writes;
  if (now - g_camera_count_since >= std::chrono::seconds(1)) {
    if (g_settings.log_game_state.Get()) {
      REXLOG_INFO("eatlead: game_state: gameplay camera writes {}/s", g_camera_writes);
    }
    g_camera_writes = 0;
    g_camera_count_since = now;
  }
}
REX_MIDASM_AT(EatleadStateGameplayCamera, 0x82259A98, before, r11);

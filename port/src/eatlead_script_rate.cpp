// eatlead - the game's scripts at 60 Hz: UPDATES_PER_SEC follows the real update rate.
// See notes/60fps.md, "Script frame counts (QTE speed)".
//
// The engine runs on ticks (600/s) and is right at any frame rate, but the game's scripts turn
// seconds into "updates" with a script constant, UPDATES_PER_SEC, which the disc sets to 30. At
// 60 fps each such countdown runs out in half the time: the boss fights' button-prompt meter, the
// slow-motion manager (MGR_GameTime), health regen, the HUD hit arc and heartbeat, cover lean
// delays, a fuse, material fades, the aim assist and camera ramps. Answering 600 / ticks-per-frame
// when a script reads it keeps them in real time at any frame rate. That is 30 at 30 fps, so the
// retail mode is unchanged.

#include "eatlead_script_rate.h"

#include "eatlead_game_state.h"
#include "generated/default/eatlead_funcs.h"

#include <chrono>
#include <cstring>
#include <format>
#include <map>
#include <mutex>
#include <string>

#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>

namespace eatlead::script_rate {

namespace {

ScriptRateDebugSettings g_debug;

// Guest addresses, see notes/60fps.md.
constexpr u32 kTicksPerSecond = 600;
constexpr u32 kTicksPerFrame = 0x824B4C40;  // 20 at 30 Hz, 10 at 60 Hz
constexpr u32 kScaledTicks = 0x824FA83C;    // ticks the world tick advances (time scale applied)
constexpr u32 kFrameCounter = 0x82411678;   // presents so far
constexpr u32 kGameTime = 0x8244E9F0;       // game time in ticks: what animations and timers follow
constexpr u32 kHandleTable = 0x82420300;    // object handles: [handle & 0xFFFF] -> object
constexpr u32 kHandleCheck = 0x44;          // the object's own handle, checked after the lookup
// Script objects: the owner at +0x04, a named object's name inline at +0x08. A constant's
// definition (what gcConstant::Evaluate resolves) is named, with its f32 value at +0x58.
constexpr u32 kOwner = 0x04;
constexpr u32 kName = 0x08;
constexpr u32 kNameMax = 0x24;
constexpr char kUpdatesPerSec[] = "UPDATES_PER_SEC";  // compared with its NUL
constexpr u32 kReadsLoggedPerSite = 240;

u8* GuestPtr(u8* base, u32 addr) {
  return base + addr + (REX_PHYSICAL_OFFSET_IN_CODE && addr >= 0xE0000000u ? 0x1000u : 0u);
}
u32 Load32(u8* base, u32 addr) {
  return __builtin_bswap32(*reinterpret_cast<volatile u32*>(GuestPtr(base, addr)));
}

double NowMs() {
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

// The definition a gcConstant (self) points at, looked up as Evaluate does; 0 when stale.
u32 ConstantDefinition(u8* base, u32 self) {
  const u32 handle = Load32(base, self + 8);
  if (handle == 0) {
    return 0;
  }
  const u32 object = Load32(base, kHandleTable + (handle & 0xFFFF) * 4);
  return object != 0 && Load32(base, object + kHandleCheck) == handle ? object : 0;
}

bool IsUpdatesPerSec(u8* base, u32 definition) {
  return std::memcmp(GuestPtr(base, definition + kName), kUpdatesPerSec, sizeof(kUpdatesPerSec)) == 0;
}

// Debug: the named script objects above a reference, innermost last ("MGR_GameTime.Running").
std::string ScriptPath(u8* base, u32 self) {
  std::string path;
  u32 node = self;
  for (int depth = 0; depth < 16; ++depth) {
    if (!game_state::Readable(node + kOwner, 4)) {
      break;
    }
    node = Load32(base, node + kOwner);
    if (node == 0 || !game_state::Readable(node + kName, kNameMax)) {
      break;
    }
    const char* text = reinterpret_cast<const char*>(GuestPtr(base, node + kName));
    std::string name;
    for (u32 i = 0; i < kNameMax && text[i] >= 0x20 && text[i] < 0x7F; ++i) {
      name += text[i];
    }
    if (name == "Game") {
      break;
    }
    if (name.size() > 2) {
      path = path.empty() ? name : name + "." + path;
    }
  }
  return path.empty() ? "?" : path;
}

// Debug: who reads UPDATES_PER_SEC and how often, logged about once a second while it is read.
void LogRead(u8* base, u32 self, f64 value, f64 disc_value) {
  struct Site {
    std::string path;
    u32 reads = 0;  // in this window
    u32 total = 0;
  };
  static std::mutex mutex;
  static std::map<u32, Site> sites;
  static double window_start = -1.0;
  std::lock_guard lock(mutex);
  auto [it, added] = sites.try_emplace(self);
  if (added) {
    it->second.path = ScriptPath(base, self);
    REXLOG_INFO("eatlead: script_rate: {} reads UPDATES_PER_SEC = {} (disc {}) at frame {}",
                it->second.path, value, disc_value, Load32(base, kFrameCounter));
  }
  ++it->second.reads;
  const double now = NowMs();
  // Each site's first reads one by one, so a short countdown can be timed from the log.
  if (++it->second.total <= kReadsLoggedPerSite) {
    REXLOG_INFO("eatlead: script_rate: {} read {} at frame {} game {} t {:.1f} ms", it->second.path,
                it->second.total, Load32(base, kFrameCounter), Load32(base, kGameTime), now);
  }
  if (window_start < 0.0) {
    window_start = now;
  }
  if (now - window_start < 1000.0) {
    return;
  }
  std::string counts;
  for (auto& [site, entry] : sites) {
    if (entry.reads != 0) {
      counts += std::format(" {}:{}", entry.path, entry.reads);
      entry.reads = 0;
    }
  }
  REXLOG_INFO("eatlead: script_rate: UPDATES_PER_SEC = {}, reads in {:.0f} ms:{}", value,
              now - window_start, counts);
  window_start = now;
}

}  // namespace

ScriptRateDebugSettings& DebugSettings() {
  return g_debug;
}

}  // namespace eatlead::script_rate

using namespace eatlead::script_rate;

// gcConstant::Evaluate (vtable 0x8200C478 slot 13, 0x82190F68): f1 = the definition's value.
REX_HOOK_RAW(sub_82190F68) {
  const u32 self = ctx.r3.u32;
  __imp__sub_82190F68(ctx, base);
  const u32 definition = ConstantDefinition(base, self);
  if (definition == 0 || !IsUpdatesPerSec(base, definition)) {
    return;
  }
  const f64 disc_value = ctx.f1.f64;
  const u32 ticks_per_frame = Load32(base, kTicksPerFrame);
  if (g_debug.script_rate_fix.Get() && ticks_per_frame != 0) {
    ctx.f1.f64 = static_cast<f64>(kTicksPerSecond) / ticks_per_frame;
  }
  if (g_debug.log_script_rate.Get()) {
    LogRead(base, self, ctx.f1.f64, disc_value);
  }
}

// SetTimeScale(f32 s), 0x82167DC8: scaled ticks = round(ticks/frame * s). Logged only: at 60 fps
// the rounding is twice as coarse (notes/60fps.md).
REX_HOOK_RAW(sub_82167DC8) {
  const f64 requested = ctx.f1.f64;
  __imp__sub_82167DC8(ctx, base);
  if (g_debug.log_script_rate.Get()) {
    REXLOG_INFO("eatlead: script_rate: time scale {:.4f} -> {} of {} ticks/frame at frame {}",
                requested, Load32(base, kScaledTicks), Load32(base, kTicksPerFrame),
                Load32(base, kFrameCounter));
  }
}

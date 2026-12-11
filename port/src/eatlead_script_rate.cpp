// eatlead - the game's scripts at 60 Hz: the seconds-to-updates uses of UPDATES_PER_SEC get the
// real update rate. See notes/60fps.md section 9 and notes/review-qte-speed.md.
//
// The engine runs on ticks (600/s) and is right at any frame rate, but the game's scripts turn
// seconds into "updates" with a script constant, UPDATES_PER_SEC, which the disc sets to 30. At
// 60 fps each such countdown runs out in half the time: the boss fights' button-prompt meter, the
// slow-motion manager (MGR_GameTime), health regen, the HUD hit arc and heartbeat, a fuse, material
// and music fades, the aim-assist rates. Other uses go the other way (an authored 30 Hz frame count
// / UPDATES_PER_SEC = seconds, for a timer that already runs on game time: the cover lean, idle,
// edge and move delays, an aim-assist check, the camera reorient); those were right before and must
// keep 30. So the real rate (600 / ticks-per-frame: 30 at 30 fps, retail unchanged) is given only
// to the references on the allow-list in eatlead_script_rate_logic.h, each identified by its owner
// path and expression; any other reference keeps the disc's 30.

#include "eatlead_script_rate.h"

#include "eatlead_game_state.h"
#include "eatlead_script_rate_logic.h"
#include "generated/default/eatlead_funcs.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>

#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>

namespace eatlead::script_rate {

namespace {

ScriptRateDebugSettings g_debug;

// Guest addresses, see notes/60fps.md.
constexpr u32 kTicksPerFrame = 0x824B4C40;  // 20 at 30 Hz, 10 at 60 Hz
constexpr u32 kScaledTicks = 0x824FA83C;    // ticks the world tick advances (time scale applied)
constexpr u32 kFrameCounter = 0x82411678;   // presents so far
constexpr u32 kGameTime = 0x8244E9F0;       // game time in ticks: what animations and timers follow
constexpr u32 kHandleTable = 0x82420300;    // object handles: [handle & 0xFFFF] -> object
constexpr u32 kHandleCheck = 0x44;          // the object's own handle, checked after the lookup
// Script objects: the vtable at +0, the owner at +0x04, a named object's name inline at +0x08. A
// constant's definition (what gcConstant::Evaluate resolves) is named, with its f32 value at +0x58.
constexpr u32 kOwner = 0x04;
constexpr u32 kName = 0x08;
constexpr u32 kNameMax = 0x24;
constexpr char kUpdatesPerSec[] = "UPDATES_PER_SEC";  // compared with its NUL
// Expression nodes (vtables from their factories, see notes/60fps.md section 9):
// gcConstant (class 0x9E, 12 bytes): the definition's handle at +0x08.
constexpr u32 kConstantVtable = 0x8200C478;
// Binary op (class 0x6F, 20 bytes): the operator at +0x08, at +0x0C a pointer to its operands
// (an array of node pointers with its length at -4), +0x10 points back at the node.
constexpr u32 kBinaryOpVtable = 0x8200C2A8;
constexpr u32 kBinaryOp = 0x08;
constexpr u32 kBinaryOperands = 0x0C;
// Float literal (class 0x72, 12 bytes): the value (f32) at +0x08.
constexpr u32 kFloatLiteralVtable = 0x82009FE8;
constexpr u32 kFloatLiteralValue = 0x08;
constexpr u32 kReadsLoggedPerSite = 240;

u8* GuestPtr(u8* base, u32 addr) {
  return base + addr + (REX_PHYSICAL_OFFSET_IN_CODE && addr >= 0xE0000000u ? 0x1000u : 0u);
}
u32 Load32(u8* base, u32 addr) {
  return __builtin_bswap32(*reinterpret_cast<volatile u32*>(GuestPtr(base, addr)));
}
f32 LoadF32(u8* base, u32 addr) {
  const u32 bits = Load32(base, addr);
  f32 value;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}

double NowMs() {
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

// The definition a gcConstant (self) points at, looked up as Evaluate does; 0 when stale. checked:
// also check the object is readable first, for a gcConstant the census found by scanning memory
// (stray data can match the vtable); the hook's self is a live node Evaluate just used.
u32 ConstantDefinition(u8* base, u32 self, bool checked = false) {
  const u32 handle = Load32(base, self + 8);
  if (handle == 0) {
    return 0;
  }
  const u32 object = Load32(base, kHandleTable + (handle & 0xFFFF) * 4);
  if (object == 0 || (checked && !game_state::Readable(object + kHandleCheck, 4))) {
    return 0;
  }
  return Load32(base, object + kHandleCheck) == handle ? object : 0;
}

bool IsUpdatesPerSec(u8* base, u32 definition) {
  return std::memcmp(GuestPtr(base, definition + kName), kUpdatesPerSec, sizeof(kUpdatesPerSec)) == 0;
}

// A named object's name ("" when it has none): see CleanName.
std::string NameOf(u8* base, u32 object) {
  if (object == 0 || !game_state::Readable(object + kName, kNameMax)) {
    return {};
  }
  char field[kNameMax];
  std::memcpy(field, GuestPtr(base, object + kName), kNameMax);
  return std::string(CleanName(std::string_view(field, kNameMax)));
}

// The named script objects above a reference, innermost last ("MGR_GameTime.Running").
std::string ScriptPath(u8* base, u32 self) {
  std::string path;
  u32 node = self;
  for (int depth = 0; depth < 16; ++depth) {
    if (!game_state::Readable(node + kOwner, 4)) {
      break;
    }
    node = Load32(base, node + kOwner);
    if (node == 0) {
      break;
    }
    const std::string name = NameOf(base, node);
    if (name == "Game") {
      break;
    }
    if (name.size() > 2) {
      path = path.empty() ? name : name + "." + path;
    }
  }
  return path.empty() ? "?" : path;
}

// An operand next to the reference, as BinaryShape wants it.
std::string Operand(u8* base, u32 node) {
  if (node == 0 || !game_state::Readable(node, 12)) {
    return "?";
  }
  const u32 vtable = Load32(base, node);
  if (vtable == kFloatLiteralVtable) {
    return std::format("{:g}", LoadF32(base, node + kFloatLiteralValue));
  }
  if (vtable == kConstantVtable) {
    const u32 definition = ConstantDefinition(base, node, true);
    const std::string name = definition != 0 ? NameOf(base, definition) : std::string();
    return name.empty() ? "?" : name;
  }
  if (vtable == kBinaryOpVtable) {
    return std::format("({})", OpName(Load32(base, node + kBinaryOp)));
  }
  return "x";
}

// The expression the reference (self) is in: "6 / UPS", "x * UPS", "f(UPS)", "?".
std::string Shape(u8* base, u32 self) {
  const u32 parent = Load32(base, self + kOwner);
  if (parent == 0 || !game_state::Readable(parent, 0x14)) {
    return "?";
  }
  if (Load32(base, parent) != kBinaryOpVtable) {
    return "f(UPS)";
  }
  const u32 operands = Load32(base, parent + kBinaryOperands);
  if (operands < 4 || !game_state::Readable(operands - 4, 12) || Load32(base, operands - 4) != 2) {
    return "?";
  }
  const u32 left = Load32(base, operands);
  const u32 right = Load32(base, operands + 4);
  const u32 op = Load32(base, parent + kBinaryOp);
  if (right == self && left != self) {
    return BinaryShape(op, true, Operand(base, left));
  }
  if (left == self && right != self) {
    return BinaryShape(op, false, Operand(base, right));
  }
  return "?";
}

// Who a reference is and whether it gets the real rate. Cached per reference object; the cache is
// dropped at every map load (script objects come and go with maps) and an entry is used only while
// the object still has the same owner and definition handle.
struct Identity {
  u32 owner = 0;
  u32 handle = 0;
  std::string path;
  std::string shape;
  const AllowedReference* allowed = nullptr;
};

std::mutex g_mutex;
std::unordered_map<u32, Identity> g_identities;
std::atomic<u32> g_map_generation{0};
u32 g_cached_generation = 0;

Identity Identify(u8* base, u32 self) {
  Identity id;
  id.owner = Load32(base, self + kOwner);
  id.handle = Load32(base, self + 8);
  id.path = ScriptPath(base, self);
  id.shape = Shape(base, self);
  id.allowed = FindAllowed(id.path, id.shape);
  return id;
}

const Identity& Lookup(u8* base, u32 self) {  // g_mutex held
  const u32 generation = g_map_generation.load();
  if (generation != g_cached_generation) {
    g_identities.clear();
    g_cached_generation = generation;
  }
  auto it = g_identities.find(self);
  if (it == g_identities.end() || it->second.owner != Load32(base, self + kOwner) ||
      it->second.handle != Load32(base, self + 8)) {
    it = g_identities.insert_or_assign(self, Identify(base, self)).first;
  }
  return it->second;
}

std::string Verdict(const Identity& id) {
  return id.allowed ? std::format("real rate: {}", id.allowed->what)
                    : std::string("keeps the disc's value: not on the allow-list");
}

// Debug: every UPDATES_PER_SEC reference in guest memory, with its owner, expression and verdict.
// Runs once at the first read and again at the first read after each map change.
void Census(u8* base, f64 disc_value, const std::string& map) {
  const u32 ticks_per_frame = Load32(base, kTicksPerFrame);
  u32 found = 0;
  u32 allowed = 0;
  const double start = NowMs();
  struct Range {
    u64 begin;
    u64 end;
  };
  for (const Range range : {Range{0x40000000ull, 0x80000000ull}, Range{0xA0000000ull, 0x100000000ull}}) {
    for (u64 page = range.begin; page < range.end; page += 0x1000) {
      if (!game_state::Readable(static_cast<u32>(page), 0x1000)) {
        continue;
      }
      for (u32 offset = 0; offset < 0x1000; offset += 4) {
        const u32 self = static_cast<u32>(page) + offset;
        if (Load32(base, self) != kConstantVtable ||
            (offset > 0x1000 - 12 && !game_state::Readable(self, 12))) {
          continue;
        }
        const u32 definition = ConstantDefinition(base, self, true);
        if (definition == 0 || !game_state::Readable(definition + kName, sizeof(kUpdatesPerSec)) ||
            !IsUpdatesPerSec(base, definition)) {
          continue;
        }
        const Identity id = Identify(base, self);
        const f64 value = ScriptRate(id.allowed != nullptr, g_debug.script_rate_fix.Get(),
                                     ticks_per_frame, disc_value);
        ++found;
        allowed += id.allowed ? 1 : 0;
        REXLOG_INFO("eatlead: script_rate: census: {} [{}] gets {} ({}) at {:08X}", id.path,
                    id.shape, value, Verdict(id), self);
      }
    }
  }
  REXLOG_INFO("eatlead: script_rate: census in {}: {} references, {} on the allow-list, {} keep {} "
              "({:.0f} ms)",
              map.empty() ? "boot" : map, found, allowed, found - allowed, disc_value,
              NowMs() - start);
}

// Debug: who reads UPDATES_PER_SEC and how often, logged about once a second while it is read.
void LogRead(u8* base, const Identity& id, f64 value, f64 disc_value) {  // g_mutex held
  struct Site {
    std::string label;
    u32 reads = 0;  // in this window
    u32 total = 0;
  };
  static std::map<std::string, Site> sites;
  static double window_start = -1.0;
  const std::string label = std::format("{} [{}]", id.path, id.shape);
  auto [it, added] = sites.try_emplace(label);
  if (added) {
    it->second.label = label;
    REXLOG_INFO("eatlead: script_rate: {} reads UPDATES_PER_SEC = {} (disc {}; {}) at frame {}",
                label, value, disc_value, Verdict(id), Load32(base, kFrameCounter));
  }
  ++it->second.reads;
  const double now = NowMs();
  // Each site's first reads one by one, so a short countdown can be timed from the log.
  if (++it->second.total <= kReadsLoggedPerSite) {
    REXLOG_INFO("eatlead: script_rate: {} read {} = {} at frame {} game {} t {:.1f} ms", label,
                it->second.total, value, Load32(base, kFrameCounter), Load32(base, kGameTime), now);
  }
  if (window_start < 0.0) {
    window_start = now;
  }
  if (now - window_start < 1000.0) {
    return;
  }
  std::string counts;
  for (auto& [key, entry] : sites) {
    if (entry.reads != 0) {
      counts += std::format(" {}:{}", entry.label, entry.reads);
      entry.reads = 0;
    }
  }
  REXLOG_INFO("eatlead: script_rate: reads in {:.0f} ms:{}", now - window_start, counts);
  window_start = now;
}

void OnMap(const std::string&) {
  g_map_generation.fetch_add(1);
}

}  // namespace

ScriptRateDebugSettings& DebugSettings() {
  return g_debug;
}

void Install() {
  game_state::AddMapCallback(OnMap);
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
  const bool fix_on = g_debug.script_rate_fix.Get();
  const bool log = g_debug.log_script_rate.Get();
  if (!fix_on && !log && !g_debug.script_rate_census.Get()) {
    return;
  }
  std::lock_guard lock(g_mutex);
  if (g_debug.script_rate_census.Get()) {
    static std::string census_map = "\x01";  // never a map name: the first read runs it
    const std::string map = eatlead::game_state::CurrentMap();
    if (map != census_map) {
      census_map = map;
      Census(base, disc_value, map);
    }
  }
  const Identity& id = Lookup(base, self);
  ctx.f1.f64 = ScriptRate(id.allowed != nullptr, fix_on, Load32(base, kTicksPerFrame), disc_value);
  if (log) {
    LogRead(base, id, ctx.f1.f64, disc_value);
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

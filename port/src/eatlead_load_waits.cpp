// eatlead - remove the artificial load waits (eatlead.no_min_load_time, eatlead.no_save_message_hold).
// See notes/qol-flow.md, section c.

#include "generated/default/eatlead_funcs.h"

#include <chrono>
#include <cstring>

#include <rex/kernel/heap.h>
#include <rex/kernel/thread_state.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>

#include "eatlead_game_state.h"
#include "eatlead_settings.h"

namespace eatlead::load_waits {

namespace {

// The script variable LoadingMapMinTime (2.0 s in Games\0000000100000001.gam) as it sits in guest
// memory once the script data is loaded: the 0x24-byte name, its name hash, the float variable type,
// and the value 0x50 bytes after the start of the name. Matching all of it keeps the patch from
// touching anything else.
constexpr char kVarName[] = "LoadingMapMinTime";
constexpr u32 kNameField = 0x24;
constexpr u32 kHashOffset = 0x24;
constexpr u32 kNameHash = 0x00112149;
constexpr u32 kTypeOffset = 0x28;
constexpr u32 kTypeIdHi = 0x1103E121;
constexpr u32 kTypeIdLo = 0x83615D92;
constexpr u32 kValueOffset = 0x50;
constexpr u32 kRetailValue = 0x40000000;  // 2.0f
constexpr u32 kPatchedValue = 0x00000000;  // 0.0f
constexpr u32 kPage = 0x1000;

// The front end has no minimum load time (its own script says so), so its map opens are not
// scanned; that keeps the scan out of boot.
constexpr char kFrontEndMap[] = "maps\\ce314ea5f3f1f99e.map";
// Where the script data is allocated (both copies at 0xF5D8xxxx / 0xF97Exxxx in every boot measured).
// Only this range is scanned: it is the physical view, always host mapped, so a page can't be
// decommitted under the scan. The low virtual heaps are never scanned from the loader thread.
constexpr u64 kScanStart = 0xE0000000ull;

u32 Be32(const u8* p) {
  u32 v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}

bool Readable(rex::kernel::GuestAddressSpace* space, u32 addr, u32 need_protect) {
  rex::kernel::BaseHeap* heap = space->LookupHeap(addr);
  u32 protect = 0;
  u32 state = 0;
  return heap && heap->QueryProtect(addr, &protect, &state) &&
         (state & rex::kernel::kMemoryAllocationCommit) && (protect & need_protect) == need_protect;
}

// Zeroes every in-memory copy of the variable in [begin, end). Counts what it found and set.
void PatchRange(u64 begin, u64 end, int& found, int& patched) {
  auto* space = rex::kernel::ThreadState::Get()->GetAddressSpace();
  for (u64 page = begin; page < end; page += kPage) {
    const u32 addr = static_cast<u32>(page);
    if (!Readable(space, addr, rex::kernel::kMemoryProtectRead)) {
      continue;
    }
    const u8* p = space->TranslateVirtual<const u8*>(addr);
    for (u32 i = 0; i + sizeof(kVarName) <= kPage; ++i) {
      if (p[i] != 'L' || std::memcmp(p + i, kVarName, sizeof(kVarName)) != 0) {
        continue;
      }
      const u32 name = addr + i;
      // The value's page must be readable and writable, whether or not the record crosses a page.
      const u32 value_addr = name + kValueOffset;
      if (!Readable(space, value_addr, rex::kernel::kMemoryProtectRead |
                                           rex::kernel::kMemoryProtectWrite) ||
          !Readable(space, value_addr + 3, rex::kernel::kMemoryProtectRead |
                                               rex::kernel::kMemoryProtectWrite)) {
        continue;
      }
      const u8* q = space->TranslateVirtual<const u8*>(name);
      if (Be32(q + kHashOffset) != kNameHash || Be32(q + kTypeOffset) != kTypeIdHi ||
          Be32(q + kTypeOffset + 4) != kTypeIdLo) {
        continue;
      }
      ++found;
      u8* value = space->TranslateVirtual<u8*>(name + kValueOffset);
      if (Be32(value) == kRetailValue) {
        const u32 zero = __builtin_bswap32(kPatchedValue);
        std::memcpy(value, &zero, 4);
        ++patched;
      }
    }
  }
}

int PatchMinLoadTime(const char* when) {
  int found = 0;
  int patched = 0;
  PatchRange(kScanStart, 0xFFFF0000ull, found, patched);
  if (found == 0) {
    REXLOG_WARN("eatlead: load_waits: LoadingMapMinTime not found ({}), tried again at the next map",
                when);
    return 0;
  }
  REXLOG_INFO("eatlead: load_waits: LoadingMapMinTime ({}): {} copies, {} set from 2.0 to 0", when,
              found, patched);
  return patched;
}

void OnMap(const std::string& map) {
  if (Settings().no_min_load_time.Get() && map != kFrontEndMap) {
    PatchMinLoadTime(map.c_str());
  }
}

}  // namespace

void Install() {
  game_state::AddMapCallback(OnMap);
}

}  // namespace eatlead::load_waits

// The minimum time a save, load or profile message stays up (1.0 s; the save/profile ops wait it out
// in the spin wait 0x821672B0). The console needed it so "don't switch off" stayed readable.
REX_HOOK_RAW(sub_8216C8C0) {
  __imp__sub_8216C8C0(ctx, base);
  if (eatlead::Settings().no_save_message_hold.Get()) {
    ctx.f1.f64 = 0.0;
  }
}

// The save/profile worker's wait for that minimum (0x821672B0). Only timed for the debug log, so the
// headless tests can see the hold come and go.
REX_HOOK_RAW(sub_821672B0) {
  const auto start = std::chrono::steady_clock::now();
  __imp__sub_821672B0(ctx, base);
  if (eatlead::game_state::LogEnabled()) {
    REXLOG_INFO("eatlead: load_waits: save message held {:.3f} s",
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
  }
}

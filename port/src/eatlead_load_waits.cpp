// eatlead - remove the artificial load waits (eatlead.no_min_load_time, eatlead.no_save_message_hold).
// See notes/qol-flow.md, section c.

#include "generated/default/eatlead_funcs.h"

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

bool g_patched_once = false;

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

// Zeroes every in-memory copy of the variable. Returns how many copies were set to 0 now.
int PatchMinLoadTime(const char* when) {
  auto* space = rex::kernel::ThreadState::Get()->GetAddressSpace();
  int found = 0;
  int patched = 0;
  for (u64 page = 0x10000; page < 0xFFFF0000ull; page += kPage) {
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
      const u32 end = name + kValueOffset + 4;
      if (end - addr > kPage &&
          !Readable(space, end - 1, rex::kernel::kMemoryProtectRead |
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
  REXLOG_INFO("eatlead: load_waits: LoadingMapMinTime ({}): {} copies, {} set from 2.0 to 0", when,
              found, patched);
  return patched;
}

void OnFrame() {
  if (g_patched_once || !Settings().no_min_load_time.Get()) {
    return;
  }
  g_patched_once = true;
  PatchMinLoadTime("first frame");
}

void OnMap(const std::string& map) {
  if (Settings().no_min_load_time.Get()) {
    PatchMinLoadTime(map.c_str());
  }
}

}  // namespace

void Install() {
  game_state::AddFrameCallback(OnFrame);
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

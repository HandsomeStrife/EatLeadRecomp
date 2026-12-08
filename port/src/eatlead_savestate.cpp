// eatlead - SPIKE (spike/savestate only), see eatlead_savestate.h and notes/savestate.md section 5.
//
// Dump file: "EATSS1\0\0", then records until the end:
//   u32 kind (1 region, 2 thread), then
//   region: u32 addr, u32 size, u32 protect, u32 heap_base, u32 heap_page_size, bytes[size]
//   thread: u32 thread_id, u32 pcr, u32 stack_lo, u32 stack_hi, u32 tls, u32 kthread, u32 name_len, name
// Regions are committed, readable allocations of every guest heap, read through the virtual views
// (the 0xA0000000+ views alias physical memory).

#include "eatlead_savestate.h"

#include "eatlead_game_state.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <atomic>
#include <format>
#include <chrono>
#include <fstream>
#include <thread>
#include <string>
#include <vector>

#include <rex/kernel/heap.h>
#include <rex/kernel/object/kernel_thread.h>
#include <rex/kernel/thread_registry.h>
#include <rex/kernel/thread_state.h>
#include <rex/kernel/title_runtime.h>
#include <rex/kernel/types/thread.h>
#include <rex/logging/log_category.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/ppc/context.h>

namespace eatlead::savestate {

namespace {

SavestateSettings g_settings;
std::string g_last_dump;
std::string g_last_restore;
double g_last_probe = 0;
std::atomic<u64> g_frames{0};
u32 Be32(const u8* p);

// After a restore: if the game thread stops ticking, sample its PPC context (through the PCR's
// host_stash) and walk its guest stack, to see where it is stuck.
void StartWatchdog(u8* base, u32 pcr) {
  const u64 stash = *reinterpret_cast<const u64*>(
      rex::memory::GuestPtr<const u8*>(base, pcr) + offsetof(rex::kernel::X_KPCR, host_stash));
  std::thread([base, stash] {
    auto* ctx = reinterpret_cast<const PPCContext*>(stash);
    u64 last = g_frames.load();
    int still = 0;
    for (int i = 0; i < 80; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(250));
      const u64 now = g_frames.load();
      still = now == last ? still + 1 : 0;
      last = now;
      if (still < 8 || still % 4 != 0) {
        continue;
      }
      std::string chain;
      u32 frame = ctx->r1.u32;
      for (int d = 0; d < 14 && frame >= 0x70000000 && frame < 0x80000000; ++d) {
        chain += std::format(" {:08X}", Be32(rex::memory::GuestPtr<const u8*>(base, frame - 8)));
        frame = Be32(rex::memory::GuestPtr<const u8*>(base, frame));
      }
      REXLOG_INFO("eatlead: savestate: watchdog main stuck {:.1f}s lr {:08X} ctr {:08X} r1 {:08X} r3 "
                  "{:08X} r29 {:08X} r30 {:08X} r31 {:08X} chain{}",
                  still * 0.25, static_cast<u32>(ctx->lr), ctx->ctr.u32, ctx->r1.u32, ctx->r3.u32,
                  ctx->r29.u32, ctx->r30.u32, ctx->r31.u32, chain);
    }
  }).detach();
}

constexpr u32 kHeapStarts[] = {0x00000000, 0x40000000, 0x80000000, 0x90000000,
                               0xA0000000, 0xC0000000, 0xE0000000};

constexpr u32 kFunctionTable = 0x82690000;
constexpr u32 kFunctionTableEnd = 0x82DB0000;

struct Thread {
  u32 id, pcr, stack_lo, stack_hi, tls, kthread;
  std::string name;
};

u32 Be32(const u8* p) {
  u32 v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}

float BeF(u8* base, u32 addr) {
  const u32 w = Be32(rex::memory::GuestPtr<const u8*>(base, addr));
  float f;
  std::memcpy(&f, &w, 4);
  return f;
}

std::vector<Thread> Threads(u8* base) {
  std::vector<Thread> out;
  rex::kernel::TitleRuntime* runtime = REX_RUNTIME();
  if (!runtime) {
    return out;
  }
  for (auto& pin : runtime->GetThreadRegistry().All()) {
    rex::kernel::KernelThread* t = pin.GetThread();
    if (!t || !t->IsGuestThread()) {
      continue;
    }
    Thread th{};
    th.id = t->GetThreadID();
    th.pcr = t->GetPCRPtr();
    th.kthread = t->GetGuestObject();
    th.tls = t->GetTLSPtr();
    th.name = t->GetName();
    if (th.pcr) {
      const u8* pcr = rex::memory::GuestPtr<const u8*>(base, th.pcr);
      th.stack_hi = Be32(pcr + offsetof(rex::kernel::X_KPCR, stack_base_ptr));
      th.stack_lo = Be32(pcr + offsetof(rex::kernel::X_KPCR, stack_end_ptr));
    }
    out.push_back(std::move(th));
  }
  return out;
}

struct Region {
  u32 addr, size, protect, heap_base, page_size;
};

std::vector<Region> Regions() {
  std::vector<Region> out;
  auto* space = rex::kernel::ThreadState::Get()->GetAddressSpace();
  for (u32 start : kHeapStarts) {
    rex::kernel::BaseHeap* heap = space->LookupHeap(start);
    if (!heap) {
      continue;
    }
    const u64 hb = heap->GetHeapBase();
    const u64 end = hb + heap->GetHeapSize();
    for (u64 addr = hb; addr < end;) {
      rex::kernel::HeapAllocation info{};
      if (!heap->QueryRegionInfo(static_cast<u32>(addr), &info) || info.region_size == 0) {
        addr += heap->GetPageSize();
        continue;
      }
      if ((info.state & rex::kernel::kMemoryAllocationCommit) &&
          (info.protect & rex::kernel::kMemoryProtectRead)) {
        out.push_back({static_cast<u32>(addr), info.region_size, info.protect,
                       static_cast<u32>(hb), heap->GetPageSize()});
      }
      addr += info.region_size;
    }
  }
  return out;
}

void Put32(std::ofstream& f, u32 v) { f.write(reinterpret_cast<const char*>(&v), 4); }

void Dump(const std::string& name) {
  u8* base = rex::kernel::ThreadState::Get()->GetAddressSpace()->GetVirtualMembase();
  const auto path = std::filesystem::path(g_settings.dir.Get()) / (name + ".bin");
  std::ofstream f(path, std::ios::binary);
  f.write("EATSS1\0\0", 8);
  u64 bytes = 0;
  const auto regions = Regions();
  for (const Region& r : regions) {
    Put32(f, 1);
    Put32(f, r.addr);
    Put32(f, r.size);
    Put32(f, r.protect);
    Put32(f, r.heap_base);
    Put32(f, r.page_size);
    f.write(reinterpret_cast<const char*>(rex::memory::GuestPtr<const u8*>(base, r.addr)), r.size);
    bytes += r.size;
  }
  const auto threads = Threads(base);
  for (const Thread& t : threads) {
    Put32(f, 2);
    for (u32 v : {t.id, t.pcr, t.stack_lo, t.stack_hi, t.tls, t.kthread,
                  static_cast<u32>(t.name.size())}) {
      Put32(f, v);
    }
    f.write(t.name.data(), static_cast<std::streamsize>(t.name.size()));
  }
  REXLOG_INFO("eatlead: savestate: dumped {} ({} regions, {} MiB, {} threads, map {}, t={:.1f})",
              path.string(), regions.size(), bytes >> 20, threads.size(),
              game_state::CurrentMap(), game_state::SecondsSinceFirstFrame());
}

bool Skips(const std::string& what) {
  const std::string list = "," + g_settings.restore_skip.Get() + ",";
  return list.find("," + what + ",") != std::string::npos;
}

void Restore(const std::string& name) {
  auto* space = rex::kernel::ThreadState::Get()->GetAddressSpace();
  u8* base = space->GetVirtualMembase();
  const auto path = std::filesystem::path(g_settings.dir.Get()) / (name + ".bin");
  std::ifstream f(path, std::ios::binary);
  char magic[8] = {};
  f.read(magic, 8);
  if (!f || std::memcmp(magic, "EATSS1", 6) != 0) {
    REXLOG_ERROR("eatlead: savestate: can't read {}", path.string());
    return;
  }
  // The ranges this run's threads own are left alone: their stacks hold this run's host-side call
  // state, and the PCR holds host pointers.
  std::vector<std::pair<u32, u32>> skip;
  for (const Thread& t : Threads(base)) {
    if (Skips("stacks") && t.stack_lo < t.stack_hi) {
      skip.push_back({t.stack_lo, t.stack_hi});
    }
    if (Skips("pcr") && t.pcr) {
      skip.push_back({t.pcr, t.pcr + 0x1000});
    }
    if (Skips("kthread") && t.kthread) {
      skip.push_back({t.kthread & ~0xFFFu, (t.kthread & ~0xFFFu) + 0x1000});
    }
  }
  // The recompiled code's function table (image base + image size): raw host function pointers.
  if (Skips("functable")) {
    skip.push_back({kFunctionTable, kFunctionTableEnd});
  }
  {
    std::string list = g_settings.restore_skip_ranges.Get();
    size_t pos = 0;
    while (pos < list.size()) {
      size_t end = list.find(',', pos);
      if (end == std::string::npos) end = list.size();
      const std::string item = list.substr(pos, end - pos);
      const size_t dash = item.find('-');
      if (dash != std::string::npos) {
        skip.push_back({static_cast<u32>(std::stoul(item.substr(0, dash), nullptr, 16)),
                        static_cast<u32>(std::stoul(item.substr(dash + 1), nullptr, 16))});
      }
      pos = end + 1;
    }
  }
  if (Skips("system")) {
    skip.push_back({0x2FF00000, 0x30100000});
  }
  const auto now = Regions();
  auto committed_now = [&](u32 addr, u32 size) {
    for (const Region& r : now) {
      if (addr >= r.addr && u64(addr) + size <= u64(r.addr) + r.size) {
        return (r.protect & rex::kernel::kMemoryProtectWrite) != 0;
      }
    }
    return false;
  };
  // Stop every other guest thread while the memory changes under them: a thread in recompiled code
  // stops at once, one in a kernel call at its next stop check.
  std::vector<rex::kernel::ThreadPin> stopped;
  rex::kernel::KernelThread* self = nullptr;
  for (auto& pin : REX_RUNTIME()->GetThreadRegistry().All()) {
    rex::kernel::KernelThread* t = pin.GetThread();
    if (!t || !t->IsGuestThread()) {
      continue;
    }
    if (t->GetThreadID() == rex::kernel::ThreadState::GetBoundThreadID()) {
      self = t;
      continue;
    }
    if (t->Suspend() == rex::kernel::X_STATUS_SUCCESS) {
      const auto* cp = t->GetCreationParams();
      REXLOG_INFO("eatlead: savestate: suspended thread {:X} {} start {:08X} ctx {:08X}",
                  t->GetThreadID(), t->GetName(), cp->start_address, cp->start_context);
      stopped.push_back(std::move(pin));
    }
  }
  REXLOG_INFO("eatlead: savestate: suspended {} threads (self {})", stopped.size(),
              self ? self->GetName() : std::string("?"));
  std::vector<std::pair<u32, u32>> keep;  // address, this run's big-endian word
  {
    const std::string list = g_settings.keep_fresh_words.Get();
    size_t pos = 0;
    while (pos < list.size()) {
      size_t end = list.find(',', pos);
      if (end == std::string::npos) end = list.size();
      const u32 a = static_cast<u32>(std::stoul(list.substr(pos, end - pos), nullptr, 16));
      u32 v;
      std::memcpy(&v, rex::memory::GuestPtr<const u8*>(base, a), 4);
      keep.push_back({a, v});
      pos = end + 1;
    }
  }
  // The captured D3D device's next-fence counter (dev + 0x2A9C), to rebase the fresh device's.
  constexpr u32 kDevice = 0x40002080, kNextFence = kDevice + 0x2A9C;
  u32 captured_fence = 0;
  std::vector<u8> buf;
  u64 written = 0, skipped_missing = 0, skipped_rule = 0;
  u32 regions = 0, missing = 0;
  for (;;) {
    u32 kind = 0;
    if (!f.read(reinterpret_cast<char*>(&kind), 4)) {
      break;
    }
    if (kind == 2) {
      u32 v[7];
      f.read(reinterpret_cast<char*>(v), sizeof(v));
      f.seekg(v[6], std::ios::cur);
      continue;
    }
    u32 h[5];
    f.read(reinterpret_cast<char*>(h), sizeof(h));
    const u32 addr = h[0], size = h[1], heap_base = h[3];
    buf.resize(size);
    f.read(reinterpret_cast<char*>(buf.data()), size);
    ++regions;
    if (kNextFence >= addr && kNextFence + 4 <= u64(addr) + size) {
      captured_fence = Be32(buf.data() + (kNextFence - addr));
    }
    if ((heap_base == 0x80000000 && Skips("xex")) || (heap_base >= 0xA0000000 && Skips("physical")) ||
        (heap_base == 0xA0000000 && Skips("a000"))) {
      skipped_rule += size;
      continue;
    }
    // Page by page: a page outside this run's committed, writable memory, or in a skipped range,
    // is left as it is.
    for (u32 off = 0; off < size; off += 0x1000) {
      const u32 page = addr + off;
      const u32 n = std::min<u32>(0x1000, size - off);
      bool skipped = false;
      for (const auto& [lo, hi] : skip) {
        if (page < hi && page + n > lo) {
          skipped = true;
          break;
        }
      }
      if (skipped) {
        skipped_rule += n;
        continue;
      }
      if (!committed_now(page, n)) {
        skipped_missing += n;
        ++missing;
        continue;
      }
      std::memcpy(rex::memory::GuestPtr<u8*>(base, page), buf.data() + off, n);
      written += n;
    }
  }
  for (const auto& [a, v] : keep) {
    std::memcpy(rex::memory::GuestPtr<u8*>(base, a), &v, 4);
    REXLOG_INFO("eatlead: savestate: kept {:08X} = {:X}", a, __builtin_bswap32(v));
  }
  if (g_settings.rebase_fence.Get() && captured_fence) {
    u8* p = rex::memory::GuestPtr<u8*>(base, kNextFence);
    const u32 fresh = Be32(p);
    if (captured_fence > fresh) {
      const u32 v = __builtin_bswap32(captured_fence);
      std::memcpy(p, &v, 4);
    }
    REXLOG_INFO("eatlead: savestate: next fence fresh {:X} captured {:X}", fresh, captured_fence);
  }
  for (auto& pin : stopped) {
    pin.GetThread()->Resume();
  }
  if (self) {
    StartWatchdog(base, self->GetPCRPtr());
  }
  REXLOG_INFO(
      "eatlead: savestate: restored {} ({} regions, {} MiB written, {} MiB skipped by rule, "
      "{} pages ({} MiB) not committed/writable now)",
      path.string(), regions, written >> 20, skipped_rule >> 20, missing, skipped_missing >> 20);
}

void ProbeLog() {
  // Main camera state, notes/kbm.md 3.1: cam = [0x824FA410] + 0x10, current state =
  // cam + [cam + 0x20] * 0x240 - 0x210.
  u8* base = rex::kernel::ThreadState::Get()->GetAddressSpace()->GetVirtualMembase();
  const u32 holder = Be32(rex::memory::GuestPtr<const u8*>(base, 0x824FA410));
  if (!holder || !game_state::Readable(holder + 0x10, 0x30)) {
    return;
  }
  const u32 cam = holder + 0x10;
  const u32 depth = Be32(rex::memory::GuestPtr<const u8*>(base, cam + 0x20));
  const u32 state = cam + depth * 0x240 - 0x210;
  if (depth > 64 || !game_state::Readable(state, 0x240)) {
    return;
  }
  REXLOG_INFO(
      "eatlead: savestate: probe t={:.1f} paused={} state+60 ({:.2f} {:.2f} {:.2f}) heading {:.2f} "
      "pitch {:.2f} +0 ({:.2f} {:.2f} {:.2f})",
      game_state::SecondsSinceFirstFrame(), game_state::Paused(), BeF(base, state + 0x60),
      BeF(base, state + 0x64), BeF(base, state + 0x68), BeF(base, state + 0x100),
      BeF(base, state + 0x104), BeF(base, state + 0x0), BeF(base, state + 0x4),
      BeF(base, state + 0x8));
}

void OnFrame() {
  g_frames.fetch_add(1);
  if (g_settings.dir.Get().empty()) {
    return;
  }
  const std::string dump = g_settings.dump.Get();
  if (!dump.empty() && dump != g_last_dump) {
    g_last_dump = dump;
    Dump(dump);
  }
  const std::string restore = g_settings.restore.Get();
  if (!restore.empty() && restore != g_last_restore) {
    g_last_restore = restore;
    Restore(restore);
  }
  const double t = game_state::SecondsSinceFirstFrame();
  if (g_settings.probe_log.Get() && game_state::InGameplayMap() && t - g_last_probe >= 1.0) {
    g_last_probe = t;
    ProbeLog();
  }
}

}  // namespace

SavestateSettings& Settings() { return g_settings; }

void Install() { game_state::AddFrameCallback(OnFrame); }

}  // namespace eatlead::savestate

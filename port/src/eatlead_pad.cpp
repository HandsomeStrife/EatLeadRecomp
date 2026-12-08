// eatlead - pad filter chain on the game's XInputGetState wrapper. See eatlead_pad.h.

#include "eatlead_pad.h"

#include "generated/default/eatlead_funcs.h"

#include <array>
#include <atomic>
#include <cstring>

#include <rex/ppc/hook.h>

namespace eatlead::pad {

namespace {

constexpr size_t kMaxFilters = 8;
std::array<Filter, kMaxFilters> g_filters{};
std::atomic<size_t> g_filter_count{0};

// The packet number must change whenever the state the game sees changes, per user.
std::array<Gamepad, 4> g_last_seen{};
std::array<uint32_t, 4> g_packet_bump{};

u8* GuestPtr(u8* base, u32 addr) {
  return base + addr + (REX_PHYSICAL_OFFSET_IN_CODE && addr >= 0xE0000000u ? 0x1000u : 0u);
}
u16 Load16(u8* base, u32 addr) {
  return __builtin_bswap16(*reinterpret_cast<volatile u16*>(GuestPtr(base, addr)));
}
u32 Load32(u8* base, u32 addr) {
  return __builtin_bswap32(*reinterpret_cast<volatile u32*>(GuestPtr(base, addr)));
}
void Store16(u8* base, u32 addr, u16 value) {
  *reinterpret_cast<volatile u16*>(GuestPtr(base, addr)) = __builtin_bswap16(value);
}
void Store32(u8* base, u32 addr, u32 value) {
  *reinterpret_cast<volatile u32*>(GuestPtr(base, addr)) = __builtin_bswap32(value);
}

// XINPUT_STATE (guest, big endian): dwPacketNumber +0, wButtons +4, triggers +6/+7, thumbs +8..+E.
Gamepad Read(u8* base, u32 state) {
  Gamepad pad;
  pad.buttons = Load16(base, state + 4);
  pad.left_trigger = *GuestPtr(base, state + 6);
  pad.right_trigger = *GuestPtr(base, state + 7);
  pad.lx = static_cast<int16_t>(Load16(base, state + 8));
  pad.ly = static_cast<int16_t>(Load16(base, state + 0xA));
  pad.rx = static_cast<int16_t>(Load16(base, state + 0xC));
  pad.ry = static_cast<int16_t>(Load16(base, state + 0xE));
  return pad;
}

void Write(u8* base, u32 state, const Gamepad& pad) {
  Store16(base, state + 4, pad.buttons);
  *GuestPtr(base, state + 6) = pad.left_trigger;
  *GuestPtr(base, state + 7) = pad.right_trigger;
  Store16(base, state + 8, static_cast<u16>(pad.lx));
  Store16(base, state + 0xA, static_cast<u16>(pad.ly));
  Store16(base, state + 0xC, static_cast<u16>(pad.rx));
  Store16(base, state + 0xE, static_cast<u16>(pad.ry));
}

}  // namespace

void AddFilter(Filter filter, bool first) {
  const size_t count = g_filter_count.load();
  if (count == kMaxFilters) {
    return;
  }
  if (first) {
    for (size_t i = count; i > 0; --i) {
      g_filters[i] = g_filters[i - 1];
    }
    g_filters[0] = filter;
  } else {
    g_filters[count] = filter;
  }
  g_filter_count.store(count + 1, std::memory_order_release);
}

}  // namespace eatlead::pad

using namespace eatlead::pad;

// XInputGetState(user, state): r3 = user, r4 = guest XINPUT_STATE*; returns 0 when connected,
// ERROR_DEVICE_NOT_CONNECTED (1167) otherwise.
REX_HOOK_RAW(sub_82268C50) {
  const u32 user = ctx.r3.u32;
  const u32 state = ctx.r4.u32;
  __imp__sub_82268C50(ctx, base);
  const size_t count = g_filter_count.load(std::memory_order_acquire);
  if (count == 0 || user >= 4 || state == 0) {
    return;
  }
  const bool was_connected = ctx.r3.u32 == 0;
  bool connected = was_connected;
  const Gamepad original = connected ? Read(base, state) : Gamepad{};
  Gamepad pad = original;
  for (size_t i = 0; i < count; ++i) {
    g_filters[i](user, pad, connected);
  }
  if (!(pad == g_last_seen[user])) {
    g_last_seen[user] = pad;
    ++g_packet_bump[user];
  }
  if (connected && (!was_connected || !(pad == original))) {
    const u32 packet = was_connected ? Load32(base, state) : 0;
    Write(base, state, pad);
    Store32(base, state, packet + g_packet_bump[user]);
    ctx.r3.u32 = 0;
  } else if (!connected && was_connected) {
    ctx.r3.u32 = 1167;
  }
}

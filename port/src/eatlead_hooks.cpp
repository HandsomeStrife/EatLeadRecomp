// eatlead - ReXGlue Recompiled Project

#include "generated/default/eatlead_funcs.h"

#include <chrono>
#include <cstring>

#include <rex/gpu/graphics_system.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/midasm.h>

#include "eatlead_settings.h"

namespace eatlead {

namespace {

EatleadSettings g_settings;
rex::gpu::IGraphicsSystem* g_graphics = nullptr;

// Guest addresses, see notes/60fps.md.
constexpr u32 kTicksPerFrame = 0x824B4C40;     // 20 at 30Hz, 10 at 60Hz (600 ticks/s)
constexpr u32 kScaledTicks = 0x824FA83C;       // ticks the world tick actually advances
constexpr u32 kFramePeriod = 0x824114A8;       // f64 seconds per frame
constexpr u32 kDevicePtr = 0x8244DF70;         // D3D device, written by CreateDevice
constexpr u32 kDevicePresentInterval = 0x351C; // D3DRS_PRESENTINTERVAL copy on the device
constexpr u32 kSettingsFrameRate = 0x10;       // settings field: 1 = 60Hz mode

// Same address rule as the generated code's REX_RAW_ADDR.
u8* GuestPtr(u8* base, u32 addr) {
  return base + addr + (REX_PHYSICAL_OFFSET_IN_CODE && addr >= 0xE0000000u ? 0x1000u : 0u);
}
u32 Load32(u8* base, u32 addr) {
  return __builtin_bswap32(*reinterpret_cast<volatile u32*>(GuestPtr(base, addr)));
}
void Store32(u8* base, u32 addr, u32 value) {
  *reinterpret_cast<volatile u32*>(GuestPtr(base, addr)) = __builtin_bswap32(value);
}
f64 LoadF64(u8* base, u32 addr) {
  u64 bits = __builtin_bswap64(*reinterpret_cast<volatile u64*>(GuestPtr(base, addr)));
  f64 value;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}

bool Want60() {
  return g_settings.fps.Get() == 60;
}

}  // namespace

EatleadSettings& Settings() {
  return g_settings;
}

void SetGraphics(rex::gpu::IGraphicsSystem* graphics) {
  g_graphics = graphics;
}

}  // namespace eatlead

using namespace eatlead;

// ApplyFrameRate(settings): the settings deserializer calls it once the config is read. Set the
// 60Hz field on the game's settings object first, so the tick rate, the frame period and anything
// else that reads the field agree.
REX_HOOK_RAW(sub_820A19F0) {
  const u32 settings = ctx.r3.u32;
  const u32 old_value = Load32(base, settings + kSettingsFrameRate);
  Store32(base, settings + kSettingsFrameRate, Want60() ? 1 : 0);
  __imp__sub_820A19F0(ctx, base);
  REXLOG_INFO("eatlead: ApplyFrameRate field_10 {} -> {}, ticks/frame {}, period {:.7f}",
              old_value, Want60() ? 1 : 0, Load32(base, kTicksPerFrame),
              LoadF64(base, kFramePeriod));
}

// Render init (0x8214EC00) computes PresentationInterval from the same field just before
// CreateDevice. The settings load first, so the game already picks the right value; pin it anyway
// so the interval never depends on that order.
REX_MIDASM_HOOK(EatleadPresentInterval, (PPCRegister& interval)) {
  const u32 game_value = interval.u32;
  interval.u64 = Want60() ? 1 : 2;
  REXLOG_INFO("eatlead: PresentationInterval {} -> {} (eatlead.fps={})", game_value,
              interval.u32, Settings().fps.Get());
}
REX_MIDASM_AT(EatleadPresentInterval, 0x8214ED68, before, r11);

// Present (0x820E3DC0): optional once-a-second readout of the pacing state.
REX_HOOK_RAW(sub_820E3DC0) {
  __imp__sub_820E3DC0(ctx, base);
  if (!g_settings.log_frame_stats.Get()) {
    return;
  }
  static auto last = std::chrono::steady_clock::now();
  const auto now = std::chrono::steady_clock::now();
  if (now - last < std::chrono::seconds(1)) {
    return;
  }
  last = now;
  const u32 device = Load32(base, kDevicePtr);
  const u32 interval = device ? Load32(base, device + kDevicePresentInterval) : 0;
  const rex::gpu::FrameStats stats = g_graphics ? g_graphics->GetFrameStats() : rex::gpu::FrameStats{};
  REXLOG_INFO("eatlead: stats ticks/frame {} scaled {} interval {} fps {:.0f} frame_ms {:.2f}",
              Load32(base, kTicksPerFrame), Load32(base, kScaledTicks), interval, stats.fps,
              stats.frame_time_ms);
}

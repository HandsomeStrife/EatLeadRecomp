// eatlead - synthetic presses on the active pad, for port features and headless tests.

#include "eatlead_pad_inject.h"

#include "generated/default/eatlead_funcs.h"

#include <atomic>
#include <chrono>
#include <vector>

#include <rex/kernel/thread_state.h>
#include <rex/logging/log_category.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/ppc/midasm.h>

namespace eatlead::pad_inject {

namespace {

PadInjectSettings g_settings;

using Clock = std::chrono::steady_clock;

constexpr u32 kActivePad = 0x82419364;   // i32, -1 when none
constexpr u32 kXInputButtons = 4;        // XINPUT_STATE: u32 packet, then u16 wButtons
constexpr u32 kXInputLeftTrigger = 6;    // then u8 bLeftTrigger, u8 bRightTrigger
// Script-only pseudo buttons for the triggers (fully pressed), above the 16 XINPUT button bits.
constexpr u32 kLeftTrigger = 1u << 16;
constexpr u32 kRightTrigger = 1u << 17;
// Sticks pushed fully in one direction: left stick up/down/left/right, then the right stick.
constexpr u32 kLeftStickUp = 1u << 18;
constexpr u32 kLeftStickDown = 1u << 19;
constexpr u32 kLeftStickLeft = 1u << 20;
constexpr u32 kLeftStickRight = 1u << 21;
constexpr u32 kRightStickUp = 1u << 22;
constexpr u32 kRightStickDown = 1u << 23;
constexpr u32 kRightStickLeft = 1u << 24;
constexpr u32 kRightStickRight = 1u << 25;
constexpr u32 kXInputThumbLX = 8;  // then i16 sThumbLX, sThumbLY, sThumbRX, sThumbRY

void PushStick(u8* state, u32 offset, i16 value) {
  state[offset] = static_cast<u8>(static_cast<u16>(value) >> 8);
  state[offset + 1] = static_cast<u8>(value);
}

std::atomic<u32> g_buttons{0};
std::atomic<int> g_polls{0};

// The debug script (game thread).
struct Step {
  double at_s;
  u32 buttons;
  int polls;
};
std::vector<Step> g_script;
size_t g_next = 0;
bool g_parsed = false;
Clock::time_point g_first_poll{};

u32 ButtonByName(std::string_view name) {
  struct Entry {
    std::string_view name;
    u32 bits;
  };
  static constexpr Entry kButtons[] = {
      {"up", 0x0001},    {"down", 0x0002}, {"left", 0x0004}, {"right", 0x0008},
      {"start", 0x0010}, {"back", 0x0020}, {"lb", 0x0100},   {"rb", 0x0200},
      {"a", 0x1000},     {"b", 0x2000},    {"x", 0x4000},    {"y", 0x8000},
      {"lt", kLeftTrigger}, {"rt", kRightTrigger},
      {"ls_up", kLeftStickUp},       {"ls_down", kLeftStickDown},
      {"ls_left", kLeftStickLeft},   {"ls_right", kLeftStickRight},
      {"rs_up", kRightStickUp},      {"rs_down", kRightStickDown},
      {"rs_left", kRightStickLeft},  {"rs_right", kRightStickRight},
  };
  for (const Entry& e : kButtons) {
    if (e.name == name) {
      return e.bits;
    }
  }
  return 0;
}

void ParseScript() {
  g_parsed = true;
  const std::string text = g_settings.pad_script.Get();
  size_t pos = 0;
  while (pos < text.size()) {
    size_t end = text.find(',', pos);
    if (end == std::string::npos) {
      end = text.size();
    }
    const std::string item = text.substr(pos, end - pos);
    pos = end + 1;
    // "secs:button" presses for 2 polls; "secs:button/polls" holds it that long.
    const size_t colon = item.find(':');
    const size_t slash = item.find('/');
    const std::string name =
        colon == std::string::npos ? std::string() : item.substr(colon + 1, slash - colon - 1);
    const u32 bits = ButtonByName(name);
    if (bits == 0) {
      REXLOG_WARN("eatlead_debug: pad_script: cannot read '{}'", item);
      continue;
    }
    const int polls = slash == std::string::npos ? 2 : std::stoi(item.substr(slash + 1));
    g_script.push_back({std::stod(item.substr(0, colon)), bits, polls});
  }
}

void RunScript() {
  if (!g_parsed) {
    ParseScript();
  }
  if (g_script.empty()) {
    return;
  }
  const Clock::time_point now = Clock::now();
  if (g_first_poll == Clock::time_point{}) {
    g_first_poll = now;
  }
  const double t = std::chrono::duration<double>(now - g_first_poll).count();
  if (g_next < g_script.size() && g_script[g_next].at_s <= t && g_polls.load() <= 0) {
    const Step& step = g_script[g_next++];
    REXLOG_INFO("eatlead_debug: pad_script t={:.1f}s press {:04X}", t, step.buttons);
    g_buttons = step.buttons;
    g_polls = step.polls;
  }
}

}  // namespace

PadInjectSettings& Settings() {
  return g_settings;
}

void PressButtons(u16 buttons, int polls) {
  g_buttons = buttons;
  g_polls = polls;
}

}  // namespace eatlead::pad_inject

using namespace eatlead::pad_inject;

// PollAllPads 0x820AE700, right after XInputGetState filled the state at r29 for user r30, so every
// reader of the pad (the cutscene skip one instruction later, the game's converter) sees the press.
// Pads are polled in every loop (gameplay, movies, menus).
REX_MIDASM_HOOK(EatleadPadInject, (u32 state, u32 user)) {
  RunScript();
  if (g_polls.load() <= 0) {
    return;
  }
  u8* base = rex::kernel::ThreadState::Get()->GetAddressSpace()->GetVirtualMembase();
  const i32 active =
      static_cast<i32>(__builtin_bswap32(*rex::memory::GuestPtr<const u32*>(base, kActivePad)));
  if (user != static_cast<u32>(active < 0 ? 0 : active)) {
    return;
  }
  u8* b = rex::memory::GuestPtr<u8*>(base, state + kXInputButtons);
  const u32 inject = g_buttons.load();
  const u16 buttons = static_cast<u16>((b[0] << 8 | b[1]) | (inject & 0xFFFF));
  b[0] = static_cast<u8>(buttons >> 8);
  b[1] = static_cast<u8>(buttons);
  if (inject & kLeftTrigger) {
    b[kXInputLeftTrigger - kXInputButtons] = 0xFF;
  }
  if (inject & kRightTrigger) {
    b[kXInputLeftTrigger - kXInputButtons + 1] = 0xFF;
  }
  u8* s = b - kXInputButtons;  // the XINPUT_STATE itself
  constexpr i16 kFull = 32767;
  if (inject & (kLeftStickUp | kLeftStickDown)) {
    PushStick(s, kXInputThumbLX + 2, (inject & kLeftStickUp) ? kFull : -kFull);
  }
  if (inject & (kLeftStickLeft | kLeftStickRight)) {
    PushStick(s, kXInputThumbLX, (inject & kLeftStickRight) ? kFull : -kFull);
  }
  if (inject & (kRightStickUp | kRightStickDown)) {
    PushStick(s, kXInputThumbLX + 6, (inject & kRightStickUp) ? kFull : -kFull);
  }
  if (inject & (kRightStickLeft | kRightStickRight)) {
    PushStick(s, kXInputThumbLX + 4, (inject & kRightStickRight) ? kFull : -kFull);
  }
  g_polls.fetch_sub(1);
}
REX_MIDASM_AT(EatleadPadInject, 0x820AE72C, before, r29, r30);

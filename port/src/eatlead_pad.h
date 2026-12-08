// eatlead - the game's XInputGetState wrapper (0x82268C50) as a chain of pad filters, so several
// features (autoplay, keyboard and mouse) can add to what the game reads from a pad without each
// hooking the function.

#pragma once

#include <cstdint>

namespace eatlead::pad {

// XINPUT_GAMEPAD in host byte order.
struct Gamepad {
  uint16_t buttons = 0;
  uint8_t left_trigger = 0;
  uint8_t right_trigger = 0;
  int16_t lx = 0, ly = 0, rx = 0, ry = 0;

  bool operator==(const Gamepad&) const = default;
};

// Called on the polling thread for every XInputGetState(user, ...). `pad` is what the game will
// read; `connected` is whether the user has a pad (a filter may connect one). Filters run in the
// order added and must be cheap.
using Filter = void (*)(uint32_t user, Gamepad& pad, bool& connected);

// Adds a filter, after the others or (first = true) before them. Call during start-up (OnInit /
// OnTitleLaunch), not while the game runs.
void AddFilter(Filter filter, bool first = false);

}  // namespace eatlead::pad

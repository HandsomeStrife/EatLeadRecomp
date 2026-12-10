// eatlead - what the game is doing right now, and synthetic pad presses, for the flow features
// (load waits, focus pause, resume). See notes/qol-flow.md, "Flow".

#pragma once

#include <string>

#include <rex/setting.h>
#include <rex/types.h>

namespace eatlead::game_state {

class GameStateSettings final : public rex::SettingOwner {
 public:
  GameStateSettings() : SettingOwner("eatlead_debug") {}

  REX_SETTING(bool, log_game_state, false,
              "Debug: log map loads, pause changes and synthetic presses", rex::kDebugOnly);
  REX_SETTING(bool, log_fov_every_call, false,
              "Debug: with log_game_state, log the main camera's FOV on every projection build",
              rex::kDebugOnly);
};

GameStateSettings& Settings();

// XINPUT_GAMEPAD button bits.
inline constexpr u16 kStart = 0x0010;
inline constexpr u16 kBack = 0x0020;
inline constexpr u16 kA = 0x1000;
inline constexpr u16 kB = 0x2000;
inline constexpr u16 kY = 0x8000;

// Guest main thread (game loop) only, except Paused and GameplayCameraActive (atomic, any thread).
bool Paused();             // the world tick is holding game time (pause menu, etc.)
bool WorldTicking();       // a world tick ran in the last 150 ms (not loading, not a modal loop)
bool GameplayCameraActive();  // the player camera script ran in the last 150 ms
bool MoviePlaying();       // PlayMovie's loop ran in the last 150 ms
// The running cinematic's manager, 0 when none. The pointer is checked (committed, readable) before
// it is read, because this runs during level unloads too.
u32 ActiveCineManager();
bool CutsceneActive(bool* retail_skippable);
bool Readable(u32 addr, u32 size);  // [addr, addr + size) is committed, readable guest memory
bool InGameplayMap();      // the last map loaded is not the front end
bool InFrontEndMap();      // the last map loaded is the front end (title and main menus)
std::string CurrentMap();  // "maps\<hash>.map", lower case, empty before the first
double SecondsSinceFirstFrame();
bool LogEnabled();         // eatlead_debug.log_game_state, for the flow features' debug lines

// Presses the buttons on the active pad for this many polls (any thread), via eatlead_pad_inject.
// The game sees one press.
void PressButtons(u16 buttons, int polls = 2);

// Called on the guest thread at every world tick, after the state above is updated.
using FrameCallback = void (*)();
void AddFrameCallback(FrameCallback callback);
// Called when the game opens a map file (lower case relative path), before it loads. Runs on the
// thread that opens the file, not the game thread.
using MapCallback = void (*)(const std::string& map);
void AddMapCallback(MapCallback callback);

}  // namespace eatlead::game_state

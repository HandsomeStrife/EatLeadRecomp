// eatlead - every cutscene skippable (eatlead.always_skippable_cutscenes).
// See notes/qol-flow.md, "Revised design".
//
// In-engine cutscenes: START opens the game's pause menu as before, and a "Y  Skip cutscene" prompt
// shows. Y closes the menu (we press B for the player) and then fires the game's own cinematic skip
// (CinematicSkip 0x8225F3A8), which fast-forwards the scene muted, so its script still runs.
// Cutscenes the game already marks skippable keep their retail START skip.
// Movies: PlayMovie's own skip (A or START after 1.5 s) is allowed for every movie.

#include "eatlead_cutscenes.h"

#include "generated/default/eatlead_funcs.h"

#include <atomic>
#include <chrono>
#include <memory>

#include <imgui.h>

#include <rex/kernel/thread_state.h>
#include <rex/logging/log_category.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/ppc/midasm.h>
#include <rex/ui/ui_system.h>

#include "eatlead_settings.h"

namespace eatlead::cutscenes {

namespace {

CutsceneSettings g_settings;

using Clock = std::chrono::steady_clock;

// Guest addresses, see notes/qol-flow.md.
constexpr u32 kCineManagers = 0x824FA3E8;     // u32[2], indexed by [kCineManagerIndex]
constexpr u32 kCineManagerIndex = 0x824FA3F0;
constexpr u32 kCineController = 0xF8;         // manager: the running cinematic, 0 when none
constexpr u32 kCineSkippable = 0xC4;          // manager: u8, the content allows the START skip
constexpr u32 kActivePad = 0x82419364;        // i32, -1 when none

// XINPUT_STATE in guest memory: u32 dwPacketNumber, then u16 wButtons.
constexpr u32 kXInputButtons = 4;
constexpr u16 kButtonB = 0x2000;
constexpr u16 kButtonY = 0x8000;
constexpr u16 kButtonsAny = 0xF3FF;

// Polls we hold B down for to close the pause menu. The menu acts on the press, the release follows.
constexpr int kCloseMenuPolls = 2;
// The world tick stops running while a modal menu has its own loop. Gaps longer than this count as
// paused.
constexpr auto kWorldTickGap = std::chrono::milliseconds(150);
constexpr auto kCloseMenuTimeout = std::chrono::seconds(2);
// CinematicSkip waits until 1.5 s into the cutscene, so a pending skip lives a little longer.
constexpr auto kSkipPendingTimeout = std::chrono::seconds(3);
constexpr auto kHintDuration = std::chrono::seconds(4);
constexpr auto kMoviePromptDelay = std::chrono::milliseconds(1500);
constexpr auto kMoviePromptLinger = std::chrono::milliseconds(250);

enum class SkipState { kIdle, kClosingMenu, kSkipPending };

enum class Prompt : int { kNone, kPauseThenY, kYInPause, kStartSkips, kMovieSkip };

// Guest main thread only.
SkipState g_state = SkipState::kIdle;
Clock::time_point g_state_since{};
bool g_paused = false;
bool g_was_in_cutscene = false;
u16 g_last_buttons = 0;
int g_close_menu_polls = 0;
Clock::time_point g_hint_until{};
Clock::time_point g_movie_started{};
bool g_movie_skippable = false;

// Shared with the UI thread.
std::atomic<int> g_prompt{static_cast<int>(Prompt::kNone)};
std::atomic<Clock::rep> g_prompt_until{0};
std::atomic<Clock::rep> g_last_world_tick{0};
std::atomic<Clock::rep> g_last_movie_frame{0};

struct HookCounts {
  std::atomic<u32> world_tick{0}, pad_poll{0}, skippable_gate{0}, skip_trigger{0},
      skip_started{0}, movie_start{0}, movie_frame{0};
} g_counts;
Clock::time_point g_counts_logged{};

bool Enabled() {
  return eatlead::Settings().always_skippable_cutscenes.Get();
}

u8* Membase() {
  return rex::kernel::ThreadState::Get()->GetAddressSpace()->GetVirtualMembase();
}

u32 Load32(u8* base, u32 addr) {
  return __builtin_bswap32(*rex::memory::GuestPtr<const u32*>(base, addr));
}

u8 Load8(u8* base, u32 addr) {
  return *rex::memory::GuestPtr<const u8*>(base, addr);
}

// The running cinematic's manager, 0 when no in-engine cutscene plays.
u32 ActiveCineManager(u8* base) {
  const u32 index = Load32(base, kCineManagerIndex);
  if (index > 1) {
    return 0;
  }
  const u32 manager = Load32(base, kCineManagers + index * 4);
  if (manager == 0 || Load32(base, manager + kCineController) == 0) {
    return 0;
  }
  return manager;
}

u32 ActivePad(u8* base) {
  const i32 pad = static_cast<i32>(Load32(base, kActivePad));
  return pad < 0 ? 0 : static_cast<u32>(pad);
}

bool Recent(const std::atomic<Clock::rep>& stamp, Clock::time_point now, Clock::duration window) {
  return now - Clock::time_point(Clock::duration(stamp.load())) < window;
}

void ShowPrompt(Prompt prompt, Clock::time_point until) {
  g_prompt = static_cast<int>(prompt);
  g_prompt_until = until.time_since_epoch().count();
}

void SetState(SkipState state, Clock::time_point now, const char* why) {
  g_state = state;
  g_state_since = now;
  REXLOG_INFO("eatlead: cutscenes: {} -> state {}", why, static_cast<int>(state));
}

void MaybeLogCounts(Clock::time_point now) {
  const i32 every = g_settings.debug_log_hooks_s.Get();
  if (every <= 0 || now - g_counts_logged < std::chrono::seconds(every)) {
    return;
  }
  g_counts_logged = now;
  REXLOG_INFO(
      "eatlead: cutscenes: hooks world_tick {} pad_poll {} skippable_gate {} skip_trigger {} "
      "skip_started {} movie_start {} movie_frame {}",
      g_counts.world_tick.load(), g_counts.pad_poll.load(), g_counts.skippable_gate.load(),
      g_counts.skip_trigger.load(), g_counts.skip_started.load(), g_counts.movie_start.load(),
      g_counts.movie_frame.load());
}

class SkipPrompt final : public rex::ui::DialogBase {
 public:
  bool Draw(ImGuiIO& io) override {
    const Clock::time_point until{Clock::duration(g_prompt_until.load())};
    const auto prompt = static_cast<Prompt>(g_prompt.load());
    if (prompt == Prompt::kNone || Clock::now() >= until) {
      return true;
    }
    const char* text = "";
    switch (prompt) {
      case Prompt::kPauseThenY:
        text = "START, then Y  Skip cutscene";
        break;
      case Prompt::kYInPause:
        text = "Y  Skip cutscene";
        break;
      case Prompt::kStartSkips:
        text = "START  Skip cutscene";
        break;
      case Prompt::kMovieSkip:
        text = "A / START  Skip";
        break;
      case Prompt::kNone:
        break;
    }
    const float margin = io.DisplaySize.y * 0.05f;
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - margin, io.DisplaySize.y - margin),
                            ImGuiCond_Always, ImVec2(1.0f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.55f);
    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove;
    if (ImGui::Begin("##eatlead_skip_prompt", nullptr, kFlags)) {
      ImGui::TextUnformatted(text);
    }
    ImGui::End();
    return true;
  }
};

}  // namespace

CutsceneSettings& Settings() {
  return g_settings;
}

void OnInit(rex::ui::IUISystem& ui) {
  ui.AddDialog(std::make_unique<SkipPrompt>());
}

}  // namespace eatlead::cutscenes

using namespace eatlead::cutscenes;

// World tick 0x8225E028: r11 is "paused" (level flag 0x20 or the pause stack) just before the tick
// decides whether game time advances. Runs every gameplay frame, also while the pause menu shows.
REX_MIDASM_HOOK(EatleadCutsceneWorldTick, (u32 paused)) {
  ++g_counts.world_tick;
  const Clock::time_point now = Clock::now();
  g_last_world_tick = now.time_since_epoch().count();
  g_paused = (paused & 0xFF) != 0;
  MaybeLogCounts(now);
  if (!Enabled()) {
    return;
  }
  u8* base = Membase();
  const bool in_cutscene = ActiveCineManager(base) != 0;
  if (g_state == SkipState::kClosingMenu) {
    if (!g_paused) {
      SetState(SkipState::kSkipPending, now, "pause menu closed");
    } else if (now - g_state_since > kCloseMenuTimeout) {
      SetState(SkipState::kIdle, now, "pause menu did not close, gave up");
    }
  } else if (g_state == SkipState::kSkipPending) {
    if (!in_cutscene) {
      SetState(SkipState::kIdle, now, "cutscene ended before the skip");
    } else if (now - g_state_since > kSkipPendingTimeout) {
      SetState(SkipState::kIdle, now, "skip did not start, gave up");
    }
  }
}
REX_MIDASM_AT(EatleadCutsceneWorldTick, 0x8225E068, before, r11);

// PollAllPads 0x820AE700, right after XInputGetState filled the state at r29 for user r30. Watches
// for Y in a paused cutscene and presses B to close the menu. Runs in every loop that reads pads,
// including modal menu loops.
REX_MIDASM_HOOK(EatleadCutscenePadPoll, (u32 state, u32 user)) {
  ++g_counts.pad_poll;
  if (!Enabled()) {
    return;
  }
  u8* base = Membase();
  if (user != ActivePad(base)) {
    return;
  }
  u8* buttons_ptr = rex::memory::GuestPtr<u8*>(base, state + kXInputButtons);
  u16 buttons = static_cast<u16>(buttons_ptr[0] << 8 | buttons_ptr[1]);
  const u16 pressed = buttons & ~g_last_buttons;
  g_last_buttons = buttons;

  const Clock::time_point now = Clock::now();
  if (Recent(g_last_movie_frame, now, kWorldTickGap)) {
    return;  // a movie is playing: PlayMovie handles its own skip
  }
  const u32 manager = ActiveCineManager(base);
  const bool in_cutscene = manager != 0;
  if (in_cutscene && !g_was_in_cutscene) {
    g_hint_until = now + kHintDuration;
  }
  g_was_in_cutscene = in_cutscene;
  if (!in_cutscene) {
    g_close_menu_polls = 0;  // never carry a B press into gameplay or the next cutscene
    return;
  }
  const bool retail_skippable = Load8(base, manager + kCineSkippable) != 0;
  const bool paused = g_paused || !Recent(g_last_world_tick, now, kWorldTickGap);

  if (g_close_menu_polls > 0) {
    --g_close_menu_polls;
    buttons |= kButtonB;
    buttons_ptr[0] = static_cast<u8>(buttons >> 8);
    buttons_ptr[1] = static_cast<u8>(buttons);
  } else if (paused && g_state == SkipState::kIdle && (pressed & kButtonY)) {
    g_close_menu_polls = kCloseMenuPolls;
    SetState(SkipState::kClosingMenu, now, "Y in the pause menu");
  }

  if (pressed & kButtonsAny) {
    g_hint_until = now + kHintDuration;
  }
  if (paused && g_state == SkipState::kIdle) {
    ShowPrompt(Prompt::kYInPause, now + kWorldTickGap);
  } else if (!paused && now < g_hint_until) {
    ShowPrompt(retail_skippable ? Prompt::kStartSkips : Prompt::kPauseThenY, g_hint_until);
  }
}
REX_MIDASM_AT(EatleadCutscenePadPoll, 0x820AE72C, before, r29, r30);

// CinematicSkip 0x8225F3A8, the per-cinematic "skippable" byte. Opened only for a skip we requested,
// so START keeps opening the pause menu.
REX_MIDASM_HOOK(EatleadCutsceneSkippableGate, (PPCRegister& skippable)) {
  ++g_counts.skippable_gate;
  if (Enabled() && g_state == SkipState::kSkipPending) {
    skippable.u64 = 1;
  }
}
REX_MIDASM_AT(EatleadCutsceneSkippableGate, 0x8225F434, before, r11);

// CinematicSkip: the skip input (START just pressed, or a dev-kit keyboard key).
REX_MIDASM_HOOK(EatleadCutsceneSkipTrigger, (PPCRegister& triggered)) {
  ++g_counts.skip_trigger;
  if (Enabled() && g_state == SkipState::kSkipPending) {
    triggered.u64 = 1;
  }
}
REX_MIDASM_AT(EatleadCutsceneSkipTrigger, 0x8225F4AC, before, r11);

// CinematicSkip: every gate passed (including the game's own 1.5 s minimum), the fast-forward starts.
REX_MIDASM_HOOK(EatleadCutsceneSkipStarted, (u32 controller)) {
  ++g_counts.skip_started;
  const Clock::time_point now = Clock::now();
  REXLOG_INFO("eatlead: cutscenes: skipping cinematic {:08X} ({})", controller,
              g_state == SkipState::kSkipPending ? "Y" : "retail START");
  if (g_state != SkipState::kIdle) {
    SetState(SkipState::kIdle, now, "skip started");
  }
  ShowPrompt(Prompt::kNone, now);
}
REX_MIDASM_AT(EatleadCutsceneSkipStarted, 0x8225F520, before, r31);

// PlayMovie 0x8225D958 after its pause check: r17 is the movie's "skippable" argument.
REX_MIDASM_HOOK(EatleadMovieStart, (PPCRegister& skippable)) {
  ++g_counts.movie_start;
  g_movie_started = Clock::now();
  const bool retail = (skippable.u32 & 0xFF) != 0;
  if (Enabled() && !retail) {
    skippable.u64 = 1;
  }
  g_movie_skippable = (skippable.u32 & 0xFF) != 0;
  REXLOG_INFO("eatlead: cutscenes: movie start, skippable {} (retail {})", g_movie_skippable,
              retail);
}
REX_MIDASM_AT(EatleadMovieStart, 0x8225D9AC, before, r17);

// PlayMovie's loop, at its skip check: shows the prompt once the skip is allowed.
REX_MIDASM_HOOK(EatleadMovieFrame, (u32 skippable)) {
  ++g_counts.movie_frame;
  const Clock::time_point now = Clock::now();
  g_last_movie_frame = now.time_since_epoch().count();
  MaybeLogCounts(now);
  if (Enabled() && (skippable & 0xFF) != 0 && now - g_movie_started >= kMoviePromptDelay) {
    ShowPrompt(Prompt::kMovieSkip, now + kMoviePromptLinger);
  }
}
REX_MIDASM_AT(EatleadMovieFrame, 0x8225DCA4, before, r17);

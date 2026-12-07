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

#include <rex/kernel/heap.h>
#include <rex/kernel/thread_state.h>
#include <rex/logging/log_category.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/ppc/midasm.h>
#include <rex/ui/ui_system.h>

#include "eatlead_cutscenes_logic.h"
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

// A movie frame within this window means PlayMovie's loop is running.
constexpr auto kMovieWindow = std::chrono::milliseconds(150);
constexpr auto kMoviePromptDelay = std::chrono::milliseconds(1500);
constexpr auto kMoviePromptLinger = std::chrono::milliseconds(250);

// Guest main thread only (the world tick, the pad poll and CinematicSkip all run on it).
SkipMachine g_machine;
Clock::time_point g_movie_started{};
bool g_movie_skippable = false;
bool g_logged_bad_index = false;

// Shared with the UI thread.
std::atomic<int> g_prompt{static_cast<int>(Prompt::kNone)};
std::atomic<Clock::rep> g_prompt_until{0};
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

// True when [addr, addr + size) is committed, readable guest memory.
bool Readable(u32 addr, u32 size) {
  auto* space = rex::kernel::ThreadState::Get()->GetAddressSpace();
  for (u32 page : {addr, addr + size - 1}) {
    rex::kernel::BaseHeap* heap = space->LookupHeap(page);
    u32 protect = 0;
    u32 state = 0;
    if (!heap || !heap->QueryProtect(page, &protect, &state) ||
        !(state & rex::kernel::kMemoryAllocationCommit) ||
        !(protect & rex::kernel::kMemoryProtectRead)) {
      return false;
    }
  }
  return true;
}

// The running cinematic's manager, 0 when no in-engine cutscene plays. The pointer is checked before
// it is read, because this runs on every frame, level unloads included.
u32 ActiveCineManager(u8* base) {
  const u32 index = Load32(base, kCineManagerIndex);
  if (index > 1) {
    if (!g_logged_bad_index) {
      g_logged_bad_index = true;
      REXLOG_WARN("eatlead: cutscenes: unexpected cine manager index {}", index);
    }
    return 0;
  }
  const u32 manager = Load32(base, kCineManagers + index * 4);
  if (manager == 0 || !Readable(manager, kCineController + 4) ||
      Load32(base, manager + kCineController) == 0) {
    return 0;
  }
  return manager;
}

int64_t NowMs(Clock::time_point now) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
}

void LogTransition() {
  if (const char* why = g_machine.TakeTransition()) {
    REXLOG_INFO("eatlead: cutscenes: {} -> state {}", why, static_cast<int>(g_machine.state()));
  }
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
    // Bottom-centre: the SDK's achievement toasts sit bottom-right, and pausing unlocks one.
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y - margin),
                            ImGuiCond_Always, ImVec2(0.5f, 1.0f));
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
  MaybeLogCounts(now);
  const bool enabled = Enabled();
  const bool in_cutscene = enabled && ActiveCineManager(Membase()) != 0;
  g_machine.OnWorldTick(NowMs(now), enabled, (paused & 0xFF) != 0, in_cutscene);
  LogTransition();
}
REX_MIDASM_AT(EatleadCutsceneWorldTick, 0x8225E068, before, r11);

// PollAllPads 0x820AE700, right after XInputGetState filled the state at r29 for user r30 (and after
// eatlead_pad_inject added any synthetic press, one instruction earlier). Watches
// for Y in a paused cutscene and presses B to close the menu. Runs in every loop that reads pads,
// including modal menu loops.
REX_MIDASM_HOOK(EatleadCutscenePadPoll, (u32 state, u32 user)) {
  ++g_counts.pad_poll;
  u8* base = Membase();
  if (user != ActivePad(base)) {
    return;
  }
  u8* buttons_ptr = rex::memory::GuestPtr<u8*>(base, state + kXInputButtons);
  const u16 buttons = static_cast<u16>(buttons_ptr[0] << 8 | buttons_ptr[1]);
  const Clock::time_point now = Clock::now();
  const bool enabled = Enabled();
  const bool movie = Recent(g_last_movie_frame, now, kMovieWindow);
  const u32 manager = enabled && !movie ? ActiveCineManager(base) : 0;
  const bool retail_skippable = manager != 0 && Load8(base, manager + kCineSkippable) != 0;
  const PollResult result =
      g_machine.OnPadPoll(NowMs(now), enabled, manager != 0, retail_skippable, movie, buttons);
  LogTransition();
  if (result.inject) {
    const u16 injected = buttons | result.inject;
    buttons_ptr[0] = static_cast<u8>(injected >> 8);
    buttons_ptr[1] = static_cast<u8>(injected);
  }
  if (result.show_prompt) {
    ShowPrompt(result.prompt, Clock::time_point(std::chrono::milliseconds(result.prompt_until_ms)));
  }
}
REX_MIDASM_AT(EatleadCutscenePadPoll, 0x820AE730, before, r29, r30);

// CinematicSkip 0x8225F3A8, the per-cinematic "skippable" byte. Opened only for a skip we requested,
// so START keeps opening the pause menu.
REX_MIDASM_HOOK(EatleadCutsceneSkippableGate, (PPCRegister& skippable)) {
  ++g_counts.skippable_gate;
  if (g_machine.ForceSkip(Enabled())) {
    skippable.u64 = 1;
  }
}
REX_MIDASM_AT(EatleadCutsceneSkippableGate, 0x8225F434, before, r11);

// CinematicSkip: the skip input (START just pressed, or a dev-kit keyboard key).
REX_MIDASM_HOOK(EatleadCutsceneSkipTrigger, (PPCRegister& triggered)) {
  ++g_counts.skip_trigger;
  if (g_machine.ForceSkip(Enabled())) {
    triggered.u64 = 1;
  }
}
REX_MIDASM_AT(EatleadCutsceneSkipTrigger, 0x8225F4AC, before, r11);

// CinematicSkip: every gate passed (including the game's own 1.5 s minimum), the fast-forward starts.
REX_MIDASM_HOOK(EatleadCutsceneSkipStarted, (u32 controller)) {
  ++g_counts.skip_started;
  const Clock::time_point now = Clock::now();
  REXLOG_INFO("eatlead: cutscenes: skipping cinematic {:08X} ({})", controller,
              g_machine.state() == SkipState::kSkipPending ? "Y" : "retail START");
  g_machine.OnSkipStarted(NowMs(now));
  LogTransition();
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

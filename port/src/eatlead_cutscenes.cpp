// eatlead - every cutscene skippable (eatlead.always_skippable_cutscenes).
// See notes/qol-flow.md, "Revised design".
//
// In-engine cutscenes: START opens the game's pause menu as before, and a "Y  Skip cutscene" prompt
// shows (on keyboard and mouse the bound keys, "Q  Skip cutscene", in the game's language). Y
// closes the menu (we press B for the player) and then fires the game's own cinematic skip
// (CinematicSkip 0x8225F3A8), which fast-forwards the scene muted, so its script still runs.
// Cutscenes the game already marks skippable keep their retail START skip.
// Movies: PlayMovie's own skip (A or START after 1.5 s) is allowed for every movie.
//
// Which cinematic counts as a cutscene (Classify), chains, auto-skip, QTEs and cutscenes where START
// opens no pause menu: eatlead_cutscenes_logic.h and notes/qol-flow.md, "Chains, auto-skip, QTEs".

#include "eatlead_cutscenes.h"

#include "generated/default/eatlead_funcs.h"

#include <atomic>
#include <charconv>
#include <chrono>
#include <format>
#include <memory>
#include <string>
#include <vector>

#include <imgui.h>

#include <rex/kernel/thread_state.h>
#include <rex/logging/log_category.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/midasm.h>
#include <rex/ui/ui_system.h>

#include "eatlead_cutscenes_logic.h"
#include "eatlead_dialog_ops.h"
#include "eatlead_game_state.h"
#include "eatlead_settings.h"
#include "eatlead_settings_menu.h"

namespace eatlead::cutscenes {

namespace {

CutsceneSettings g_settings;

using Clock = std::chrono::steady_clock;

// Guest addresses, see notes/qol-flow.md.
constexpr u32 kCineSkippable = 0xC4;          // manager: u8, the content allows the START skip
constexpr u32 kCineHandle = 0x30;             // manager: u64, the .cin file name as a number
constexpr u32 kLevelFlags = 0x168;            // level object: u32 flags (kLevel* in the logic)
constexpr u32 kActivePad = 0x82419364;        // i32, -1 when none

// XINPUT_STATE in guest memory: u32 dwPacketNumber, then u16 wButtons.
constexpr u32 kXInputButtons = 4;

// A chained or auto skip waits this many cinematic ticks (600 a second) instead of CinematicSkip's
// 900, so the cinematic's first frames run before the fast-forward.
constexpr i32 kChainMinimumTicks = 60;

// A movie frame within this window means PlayMovie's loop is running.
constexpr auto kMovieWindow = std::chrono::milliseconds(150);
constexpr auto kMoviePromptDelay = std::chrono::milliseconds(1500);
constexpr auto kMoviePromptLinger = std::chrono::milliseconds(250);

// Guest main thread only (the world tick, the pad poll and CinematicSkip all run on it).
SkipMachine g_machine;
u32 g_level = 0;              // the level object, from the world tick
std::atomic<bool> g_map_loaded{false};  // set on the file thread, taken on the game thread
u64 g_qte_prompt_handle = 0;  // the cinematic the boss-melee prompt was shown in
Scene g_logged_scene = Scene::kNone;
u64 g_logged_handle = 0;
Clock::time_point g_movie_started{};
bool g_movie_skippable = false;

// Shared with the UI thread.
std::atomic<int> g_prompt{static_cast<int>(Prompt::kNone)};
std::atomic<Clock::rep> g_prompt_until{0};
std::atomic<Clock::rep> g_last_movie_frame{0};

struct HookCounts {
  std::atomic<u32> world_tick{0}, pad_poll{0}, skippable_gate{0}, skip_trigger{0},
      skip_started{0}, movie_start{0}, movie_frame{0};
} g_counts;
Clock::time_point g_counts_logged{};

// Movies follow eatlead.always_skippable_cutscenes only: auto-skip is for in-engine cutscenes.
bool MoviesSkippable() {
  return eatlead::Settings().always_skippable_cutscenes.Get();
}

bool AutoSkip() {
  return eatlead::Settings().auto_skip_cutscenes.Get();
}

bool Enabled() {
  return eatlead::Settings().always_skippable_cutscenes.Get() || AutoSkip();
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

// The running cinematic's manager, 0 when no in-engine cutscene plays (checked read, shared with
// the flow features).
u32 ActiveCineManager(u8* /*base*/) {
  return game_state::ActiveCineManager();
}

u64 Load64(u8* base, u32 addr) {
  return static_cast<u64>(Load32(base, addr)) << 32 | Load32(base, addr + 4);
}

u64 CineHandle(u8* base, u32 manager) {
  return manager != 0 ? Load64(base, manager + kCineHandle) : 0;
}

// The one rule for "is this a skippable cutscene?" (Classify), from what the game shows now.
Scene SceneNow(u8* base, u32 manager, u32 level) {
  SceneInputs in;
  in.cinematic = manager != 0;
  in.handle = CineHandle(base, manager);
  in.qte_prompt = in.handle != 0 && in.handle == g_qte_prompt_handle;
  in.gameplay_camera = game_state::GameplayCameraActive();
  in.level_flags = level != 0 && game_state::Readable(level + kLevelFlags, 4)
                       ? Load32(base, level + kLevelFlags)
                       : 0;
  const Scene scene = Classify(in);
  if (scene != g_logged_scene || in.handle != g_logged_handle) {
    g_logged_scene = scene;
    g_logged_handle = in.handle;
    if (scene != Scene::kNone) {
      REXLOG_INFO("eatlead: cutscenes: cinematic {:016X} is a {} (level flags {:08X}{})", in.handle,
                  SceneName(scene), in.level_flags,
                  in.gameplay_camera ? ", gameplay camera running" : "");
    }
  }
  return scene;
}

// The boss-melee prompt dialog shown while a cinematic runs marks that cinematic a QTE, even one
// the list in the logic does not name.
bool OnDialogOp(dialog_ops::Kind kind, u32 op, PPCContext& ctx, u8* base) {
  if (kind != dialog_ops::Kind::kShow || op == 0 || !Enabled()) {
    return false;
  }
  const u32 manager = ActiveCineManager(base);
  if (manager == 0) {
    return false;
  }
  if (dialog_ops::PrintOp(ctx, base, op).find("DG_BossMelee") != std::string::npos) {
    const u64 handle = CineHandle(base, manager);
    if (handle != g_qte_prompt_handle) {
      g_qte_prompt_handle = handle;
      REXLOG_INFO("eatlead: cutscenes: boss-melee prompt shown, cinematic {:016X} is a QTE", handle);
    }
  }
  return false;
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

// The prompt's text as the player's buttons and language make it now: on a pad the pad buttons, on
// keyboard and mouse the bound keys (Escape, then Q by default).
std::string PromptTextNow(Prompt prompt) {
  const PromptKeys keys{settings_menu::PromptKey("a", "A"), settings_menu::PromptKey("start", "START"),
                        settings_menu::PromptKey("y", "Y")};
  return PromptText(prompt, settings_menu::Language(), keys);
}

std::string g_logged_text;  // guest thread: the prompt text logged last, empty when none was shown

void ShowPrompt(Prompt prompt, Clock::time_point until) {
  const auto now = Clock::now();
  if (now >= Clock::time_point(Clock::duration(g_prompt_until.load()))) {
    g_logged_text.clear();  // the last one ran out
  }
  g_prompt = static_cast<int>(prompt);
  g_prompt_until = until.time_since_epoch().count();
  // Logged here, on the game thread, since the dialog does not draw in headless runs. The dialog
  // builds the same text each frame, so a device switch while it shows changes it there too.
  const std::string text = prompt == Prompt::kNone ? std::string() : PromptTextNow(prompt);
  if (text != g_logged_text) {
    if (!text.empty()) {
      REXLOG_INFO("eatlead: cutscenes: prompt shows \"{}\"", text);
    }
    g_logged_text = text;
  }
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

std::string Dump(u8* base, u32 addr, u32 size) {
  std::string out;
  if (addr == 0 || !game_state::Readable(addr, size)) {
    return "-";
  }
  for (u32 i = 0; i < size; i += 4) {
    out += std::format("{:08X}{}", Load32(base, addr + i), (i % 32 == 28) ? " | " : " ");
  }
  return out;
}

struct CineDebugState {
  u32 flags = 0, current = 0, queued0 = 0, queued1 = 0, manager = 0, controller = 0;
  u8 c4 = 0;
  bool operator==(const CineDebugState&) const = default;
};
CineDebugState g_cine_debug;

void DebugLogCineState(u8* base, u32 level) {
  if (!g_settings.debug_log_cine_state.Get() || level == 0 || !game_state::Readable(level, 0x390)) {
    return;
  }
  CineDebugState s;
  s.flags = Load32(base, level + 0x168);
  s.current = Load32(base, level + 0x380);
  s.queued0 = Load32(base, level + 0x384);
  s.queued1 = Load32(base, level + 0x388);
  s.manager = game_state::ActiveCineManager();
  if (s.manager) {
    s.controller = Load32(base, s.manager + 0xF8);
    s.c4 = Load8(base, s.manager + kCineSkippable);
  }
  if (s == g_cine_debug) {
    return;
  }
  REXLOG_INFO(
      "eatlead: cutscenes: cine state level {:08X} flags {:08X} current {:08X} queued {:08X}:{:08X} "
      "manager {:08X} controller {:08X} c4 {}",
      level, s.flags, s.current, s.queued0, s.queued1, s.manager, s.controller, s.c4);
  if (s.current != g_cine_debug.current && s.current) {
    REXLOG_INFO("eatlead: cutscenes: cine current {:08X}: {}", s.current, Dump(base, s.current, 0x60));
  }
  if (s.manager != g_cine_debug.manager && s.manager) {
    REXLOG_INFO("eatlead: cutscenes: cine manager {:08X}: {}", s.manager, Dump(base, s.manager, 0x100));
  }
  if (s.controller != g_cine_debug.controller && s.controller) {
    REXLOG_INFO("eatlead: cutscenes: cine controller {:08X}: {}", s.controller,
                Dump(base, s.controller, 0x60));
  }
  g_cine_debug = s;
}

class SkipPrompt final : public rex::ui::DialogBase {
 public:
  bool Draw(ImGuiIO& io) override {
    const Clock::time_point until{Clock::duration(g_prompt_until.load())};
    const auto prompt = static_cast<Prompt>(g_prompt.load());
    if (prompt == Prompt::kNone || Clock::now() >= until) {
      return true;
    }
    const std::string text = PromptTextNow(prompt);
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
      ImGui::TextUnformatted(text.c_str());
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
  dialog_ops::AddListener(OnDialogOp);
  game_state::AddMapCallback([](const std::string&) { g_map_loaded = true; });
}

}  // namespace eatlead::cutscenes

using namespace eatlead::cutscenes;

// World tick 0x8225E028: r11 is "paused" (level flag 0x40 or the pause stack) just before the tick
// decides whether game time advances, r30 the level object. Runs every gameplay frame, also while
// the pause menu shows.
REX_MIDASM_HOOK(EatleadCutsceneWorldTick, (u32 paused, u32 level)) {
  ++g_counts.world_tick;
  u8* base = Membase();
  g_level = level;
  DebugLogCineState(base, level);
  const Clock::time_point now = Clock::now();
  MaybeLogCounts(now);
  const bool enabled = Enabled();
  const Scene scene = enabled ? SceneNow(base, ActiveCineManager(base), level) : Scene::kNone;
  g_machine.OnWorldTick(NowMs(now), enabled, (paused & 0xFF) != 0, scene);
  LogTransition();
}
REX_MIDASM_AT(EatleadCutsceneWorldTick, 0x8225E068, before, r11, r30);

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
  PollInputs in;
  in.enabled = Enabled();
  in.auto_skip = AutoSkip();
  in.movie_playing = Recent(g_last_movie_frame, now, kMovieWindow);
  in.player_control = eatlead::game_state::GameplayCameraActive();
  in.buttons = buttons;
  const u32 manager = in.enabled && !in.movie_playing ? ActiveCineManager(base) : 0;
  if (manager != 0) {
    in.scene = SceneNow(base, manager, g_level);
    in.handle = CineHandle(base, manager);
    in.retail_skippable = Load8(base, manager + kCineSkippable) != 0;
  }
  if (g_map_loaded.exchange(false)) {
    g_machine.OnMapLoad();
  }
  const PollResult result = g_machine.OnPadPoll(NowMs(now), in);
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

// CinematicSkip 0x8225F3A8, the per-cinematic "skippable" byte (r19 is the level). Opened only for a
// skip we requested, so START keeps opening the pause menu; shut in a QTE, even for the retail skip.
REX_MIDASM_HOOK(EatleadCutsceneSkippableGate, (PPCRegister& skippable, u32 level)) {
  ++g_counts.skippable_gate;
  const bool enabled = Enabled();
  u8* base = Membase();
  const Scene scene = enabled ? SceneNow(base, ActiveCineManager(base), level) : Scene::kNone;
  if (SkipMachine::BlockSkip(enabled, scene)) {
    skippable.u64 = 0;
  } else if (g_machine.ForceSkip(enabled, scene)) {
    skippable.u64 = 1;
  }
}
REX_MIDASM_AT(EatleadCutsceneSkippableGate, 0x8225F434, before, r11, r19);

// CinematicSkip: the skip input (START just pressed, or a dev-kit keyboard key).
REX_MIDASM_HOOK(EatleadCutsceneSkipTrigger, (PPCRegister& triggered, u32 level)) {
  ++g_counts.skip_trigger;
  const bool enabled = Enabled();
  u8* base = Membase();
  const Scene scene = enabled ? SceneNow(base, ActiveCineManager(base), level) : Scene::kNone;
  if (SkipMachine::BlockSkip(enabled, scene)) {
    triggered.u64 = 0;
  } else if (g_machine.ForceSkip(enabled, scene)) {
    triggered.u64 = 1;
  }
}
REX_MIDASM_AT(EatleadCutsceneSkipTrigger, 0x8225F4AC, before, r11, r19);

// CinematicSkip: the 1.5 s minimum, r11 the ticks the cinematic must have run (r10 those it has).
// Lowered to kChainMinimumTicks for a chained or auto skip.
REX_MIDASM_HOOK(EatleadCutsceneSkipMinimum, (PPCRegister& minimum, u32 level)) {
  const bool enabled = Enabled();
  u8* base = Membase();
  const Scene scene = enabled ? SceneNow(base, ActiveCineManager(base), level) : Scene::kNone;
  if (g_machine.WaiveMinimum(enabled, scene) && minimum.s32 > kChainMinimumTicks) {
    minimum.u64 = kChainMinimumTicks;
  }
}
REX_MIDASM_AT(EatleadCutsceneSkipMinimum, 0x8225F518, before, r11, r19);

// CinematicSkip: every gate passed (including the game's own 1.5 s minimum), the fast-forward starts.
REX_MIDASM_HOOK(EatleadCutsceneSkipStarted, (u32 controller)) {
  ++g_counts.skip_started;
  const Clock::time_point now = Clock::now();
  REXLOG_INFO("eatlead: cutscenes: skipping cinematic {:08X} {:016X} ({})", controller,
              CineHandle(Membase(), ActiveCineManager(Membase())), g_machine.SkipKind());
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
  if (MoviesSkippable() && !retail) {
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
  if (MoviesSkippable() && (skippable & 0xFF) != 0 && now - g_movie_started >= kMoviePromptDelay) {
    ShowPrompt(Prompt::kMovieSkip, now + kMoviePromptLinger);
  }
}
REX_MIDASM_AT(EatleadMovieFrame, 0x8225DCA4, before, r17);

// Level play-cinematic 0x822518D8, once the cinematic object is resolved: r27 is the 8-byte handle,
// r28 the level, r29 the cinematic. Debug only.
REX_MIDASM_HOOK(EatleadCutscenePlayCinematic, (u32 handle, u32 level, u32 cinematic)) {
  if (!g_settings.debug_log_cine_state.Get()) {
    return;
  }
  u8* base = Membase();
  REXLOG_INFO("eatlead: cutscenes: play cinematic handle {:08X}{:08X} level {:08X} flags {:08X} cin {}",
              Load32(base, handle), Load32(base, handle + 4), level, Load32(base, level + 0x168),
              Dump(base, cinematic, 0x40));
}
REX_MIDASM_AT(EatleadCutscenePlayCinematic, 0x822519E8, before, r27, r28, r29);

// debug_play_instead, "<from>=<a>[,<b>...]" (16 hex digits each, the .cin file names): the game's
// play of <from> plays <a> instead, and when <a> ends <b> is played straight after it, as a level
// script chains cutscenes. A "~" after an entry plays it with the descriptor's skip byte (+0x1C,
// level flag 0x4000) off: a cinematic the game's own skip cannot run in. Lets a headless run play
// any cinematic, and a chain, where level 1 plays its opening one. Guest thread only.
struct DebugPlayList {
  std::string spec;
  u64 from = 0;
  std::vector<u64> to;
  std::vector<bool> skip_byte_off;
  size_t next = 0;       // the next entry of `to` to play
  bool playing = false;  // one of ours runs; the next is played when it ends
  bool loading = false;  // the next was asked for and has not started yet
  u32 descriptor = 0;    // the descriptor the first play resolved
  u8 skip_byte = 1;      // its own skip byte
  bool replaying = false;
};
DebugPlayList g_debug_play;

DebugPlayList& DebugPlay() {
  const std::string spec = g_settings.debug_play_instead.Get();
  if (spec != g_debug_play.spec) {
    g_debug_play = DebugPlayList{spec};
    auto hex = [](std::string_view text, u64& value) {
      return text.size() == 16 &&
             std::from_chars(text.data(), text.data() + 16, value, 16).ec == std::errc{};
    };
    const size_t eq = spec.find('=');
    if (eq != std::string::npos && hex(std::string_view(spec).substr(0, eq), g_debug_play.from)) {
      for (size_t at = eq + 1; at < spec.size();) {
        const size_t comma = std::min(spec.find(',', at), spec.size());
        u64 value = 0;
        std::string_view entry = std::string_view(spec).substr(at, comma - at);
        const bool off = entry.ends_with('~');
        if (off) {
          entry.remove_suffix(1);
        }
        if (hex(entry, value)) {
          g_debug_play.to.push_back(value);
          g_debug_play.skip_byte_off.push_back(off);
        }
        at = comma + 1;
      }
    }
  }
  return g_debug_play;
}


// Level play-cinematic 0x822518D8, the cinematic's descriptor resolved (r29; its +0x8 is the 8-byte
// handle). debug_play_instead swaps the handle.
REX_MIDASM_HOOK(EatleadCutscenePlayInstead, (u32 descriptor)) {
  DebugPlayList& list = DebugPlay();
  if (list.to.empty() || descriptor == 0 || list.next >= list.to.size() || list.replaying) {
    return;
  }
  u8* base = Membase();
  const u64 handle = Load64(base, descriptor + 8);
  if (handle != list.from && (list.next == 0 || handle != list.to[list.next - 1])) {
    return;
  }
  const bool off = list.skip_byte_off[list.next];
  const u64 to = list.to[list.next++];
  u8* p = rex::memory::GuestPtr<u8*>(base, descriptor + 8);
  for (int i = 0; i < 8; ++i) {
    p[i] = static_cast<u8>(to >> (56 - 8 * i));
  }
  u8* skip_byte = rex::memory::GuestPtr<u8*>(base, descriptor + 0x1C);
  if (list.next == 1) {
    list.skip_byte = *skip_byte;
  }
  *skip_byte = off ? 0 : list.skip_byte;
  list.playing = true;
  list.descriptor = descriptor;
  REXLOG_INFO("eatlead: cutscenes: debug: playing {:016X} instead of {:016X}", to, handle);
}
REX_MIDASM_AT(EatleadCutscenePlayInstead, 0x822519CC, before, r29);

// The resolve in play-cinematic (r3 its result): the game lets go of a cinematic's descriptor once it
// has played, so the play list's replay hands it the first one again.
REX_MIDASM_HOOK(EatleadCutsceneReplayResolve, (PPCRegister& resolved)) {
  if (g_debug_play.replaying && resolved.u32 == 0 && g_debug_play.descriptor != 0) {
    resolved.u64 = g_debug_play.descriptor;
  }
}
REX_MIDASM_AT(EatleadCutsceneReplayResolve, 0x822519C4, before, r3);

// 0x8225F858, once a frame in the gameplay loop (r3 the level; it runs CinematicSkip). With a
// debug play list, plays its next entry as soon as the last one ended.
REX_HOOK_RAW(sub_8225F858) {
  DebugPlayList& list = DebugPlay();
  // Not inside CinematicSkip's fast-forward (it calls this too): a level script starts the next
  // cutscene in a normal frame after the last one ended.
  const u32 level = ctx.r3.u32;
  const bool skipping = level != 0 && (Load32(base, level + kLevelFlags) & kLevelSkipping) != 0;
  if (list.loading && ActiveCineManager(base) != 0) {
    list.loading = false;
    list.playing = true;
  }
  if (list.playing && list.next < list.to.size() && list.descriptor != 0 && !skipping &&
      ActiveCineManager(base) == 0) {
    list.playing = false;
    list.loading = true;
    // The cine manager keeps the last handle after its cinematic ends, and play-cinematic does not
    // replay the handle it holds, so the next one goes in the descriptor and the call.
    *rex::memory::GuestPtr<u8*>(base, list.descriptor + 0x1C) =
        list.skip_byte_off[list.next] ? 0 : list.skip_byte;
    const u64 next = list.to[list.next++];
    const PPCContext saved = ctx;
    const u32 sp = ctx.r1.u32;
    const u32 handle = (sp - 0x400) & ~0xFu;
    u8* p = rex::memory::GuestPtr<u8*>(base, handle);
    u8* d = rex::memory::GuestPtr<u8*>(base, list.descriptor + 8);
    for (int i = 0; i < 8; ++i) {
      p[i] = d[i] = static_cast<u8>(next >> (56 - 8 * i));
    }
    ctx.r1.u32 = sp - 0x800;
    ctx.r4.u32 = handle;
    REXLOG_INFO("eatlead: cutscenes: debug: playing {:016X} next, as a level script chains them",
                next);
    list.replaying = true;
    sub_822518D8(ctx, base);
    list.replaying = false;
    ctx = saved;
  }
  __imp__sub_8225F858(ctx, base);
}

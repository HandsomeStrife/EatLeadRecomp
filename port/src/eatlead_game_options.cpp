// eatlead - the game's own options as port settings. See eatlead_game_options.h and
// notes/options-merge.md.
//
// Guest addresses (notes/options-merge.md section 2):
// - The save-game singleton is [0x824FA3B0] + 0x1880. Its +0x08 lists the profile's group
//   definitions; group 0 is GS_Profile_Options, whose handle is at definition +0x08.
// - The current profile is ([sg + 0x54])[[sg + 0x34]]; its +0x230 lists the groups' value arrays,
//   and GS_Profile_Options' array is 10 big-endian floats.
// - Every read of a profile value goes through 0x821A3250(profile, &handle), handle = {group
//   handle, member handle}, the index being the member handle's low 16 bits. It returns the float
//   in f1.
// - Gamma: console op 14 calls 0x820B1330(f1): f32 [0x82411674] = v, u8 [0x8244DDF7] = 1; the
//   present path turns that into the D3D gamma ramp on the next frame.
// - The volumes: the script function AudioSetupFromProfile reads the four volumes through the
//   above and sets the audio buses (gcDoAudioBusOp 0x8220D450; op 3 is the bus volume setter
//   0x820EA9E8). A script function call is a gcDoFunction op (vtable 0x8200AF40, Execute
//   0x82212D60, function handle at +0x0C, up to four argument expressions at +0x10).

#include "eatlead_game_options.h"

#include "generated/default/eatlead_funcs.h"

#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <map>
#include <set>
#include <utility>

#include <rex/kernel/guest_memory.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>
#include <rex/settings_registry.h>

#include "eatlead_game_options_logic.h"
#include "eatlead_game_state.h"
#include "eatlead_kbm.h"
#include "eatlead_kbm_logic.h"
#include "eatlead_pad.h"
#include "eatlead_settings_menu.h"

namespace eatlead::game_options {

namespace {

GameOptionsSettings g_settings;

constexpr u32 kSaveGameRoot = 0x824FA3B0;
constexpr u32 kSaveGameOffset = 0x1880;
constexpr u32 kGroupDefinitions = 0x08;
constexpr u32 kGroupHandle = 0x08;
constexpr u32 kProfileIndex = 0x34;
constexpr u32 kProfiles = 0x54;
constexpr u32 kProfileGroups = 0x230;
constexpr u32 kGammaValue = 0x82411674;
constexpr u32 kGammaDirty = 0x8244DDF7;
constexpr u32 kFunctionHandle = 0x0C;
constexpr u32 kFunctionArgs = 0x10;
constexpr char kAudioSetup[] = "AudioSetupFromProfile";

// Same address rule as the generated code's REX_RAW_ADDR.
u8* GuestPtr(u8* base, u32 addr) {
  return base + addr + (REX_PHYSICAL_OFFSET_IN_CODE && addr >= 0xE0000000u ? 0x1000u : 0u);
}
u32 Load32(u8* base, u32 addr) {
  return __builtin_bswap32(*reinterpret_cast<volatile u32*>(GuestPtr(base, addr)));
}
f32 LoadF32(u8* base, u32 addr) {
  const u32 bits = Load32(base, addr);
  f32 value;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}
void StoreF32(u8* base, u32 addr, f32 value) {
  u32 bits;
  std::memcpy(&bits, &value, sizeof(bits));
  *reinterpret_cast<volatile u32*>(GuestPtr(base, addr)) = __builtin_bswap32(bits);
}

int64_t NowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

bool DebugLog() {
  return g_settings.debug_log.Get();
}

// The settings' values, as the game should see them (Sanitize: in range, never NaN).
double Value(Option option) {
  switch (option) {
    case Option::kInvert:
      return InvertToProfile(g_settings.invert_aim.Get());
    case Option::kAimSpeed:
      return Sanitize(option, g_settings.aim_speed.Get());
    case Option::kEffects:
      return Sanitize(option, g_settings.effects_volume.Get());
    case Option::kMusic:
      return Sanitize(option, g_settings.music_volume.Get());
    case Option::kVoice:
      return Sanitize(option, g_settings.voice_volume.Get());
    case Option::kInterface:
      return Sanitize(option, g_settings.interface_volume.Get());
    case Option::kGamma:
      return Sanitize(option, g_settings.gamma.Get());
    case Option::kCount:
      break;
  }
  return 0.0;
}

// The save-game singleton, 0 before the game made it.
u32 SaveGame(u8* base) {
  const u32 root = Load32(base, kSaveGameRoot);
  return root ? root + kSaveGameOffset : 0;
}

// GS_Profile_Options' group handle, 0 when the definitions are not there yet.
u32 OptionsGroupHandle(u8* base) {
  const u32 sg = SaveGame(base);
  if (!sg) return 0;
  const u32 definitions = Load32(base, sg + kGroupDefinitions);
  if (!definitions || (Load32(base, definitions - 4) & 0x3FFFFFFF) == 0) return 0;
  const u32 first = Load32(base, definitions);
  return first ? Load32(base, first + kGroupHandle) : 0;
}

// The current profile's GS_Profile_Options values (10 floats), 0 when there is none.
u32 ProfileOptions(u8* base) {
  const u32 sg = SaveGame(base);
  if (!sg) return 0;
  const u32 profiles = Load32(base, sg + kProfiles);
  if (!profiles) return 0;
  const u32 profile = Load32(base, profiles + 4 * Load32(base, sg + kProfileIndex));
  if (!profile) return 0;
  const u32 groups = Load32(base, profile + kProfileGroups);
  if (!groups || (Load32(base, groups - 4) & 0x3FFFFFFF) == 0) return 0;
  return Load32(base, groups);
}

std::array<float, kProfileOptionCount> ReadProfile(u8* base, u32 values) {
  std::array<float, kProfileOptionCount> out{};
  for (u32 i = 0; i < kProfileOptionCount; ++i) {
    out[i] = LoadF32(base, values + 4 * i);
  }
  return out;
}

// --- The one-time carry-over -------------------------------------------------------------------

// Save op 3 loads the profile at the first A on the main menu (op 13 checks the device first; a new
// player gets op 14, which creates it). The carry-over waits for the next world tick after the op
// returns, and for the profile to read back.
std::atomic<bool> g_profile_loaded{false};
std::atomic<bool> g_carry_pending{false};
std::atomic<bool> g_profile_dump{false};

void SetSetting(std::string_view name, const std::string& text) {
  auto set = REX_SETTINGS().SetText(rex::SettingLayer::kRuntime, name, text);
  if (!set) {
    REXLOG_WARN("eatlead_game: {} refused '{}': {}", name, text, set.error().GetDescription());
  }
}

void CarryOver(u8* base) {
  const u32 values = ProfileOptions(base);
  if (!values) {
    return;  // not yet: the next tick tries again
  }
  g_carry_pending = false;
  const auto profile = ReadProfile(base, values);
  const bool mouse_inverted = kbm::Settings().invert_y.Get();
  const Carried carried = game_options::CarryOver(profile, mouse_inverted);
  std::array<bool, static_cast<size_t>(Option::kCount)> set_by_player{};
  for (const OptionInfo& info : kOptions) {
    auto setting = REX_SETTINGS().Find(info.setting);
    set_by_player[static_cast<size_t>(info.option)] =
        setting && (*setting)->GetLayer() != rex::SettingLayer::kDefault;
  }
  const auto carry = CarryWhich(set_by_player);
  std::string kept;
  for (const OptionInfo& info : kOptions) {
    const size_t i = static_cast<size_t>(info.option);
    if (!carry[i]) {
      kept += (kept.empty() ? "" : ", ") + std::string(info.setting);
    } else if (info.option == Option::kInvert) {
      SetSetting(info.setting, carried.invert ? "true" : "false");
    } else {
      SetSetting(info.setting, std::to_string(carried.values[i]));
    }
  }
  SetSetting("eatlead_game.carried_over", "true");
  REXLOG_INFO(
      "eatlead_game: carried over from the profile: invert {} (profile {}, mouse {}), aim speed "
      "{:.2f}, effects {:.2f}, music {:.2f}, voice {:.2f}, interface {:.2f}, gamma {:.2f}; kept "
      "the player's own: {}",
      carried.invert, profile[0], mouse_inverted, profile[1], profile[2], profile[3], profile[4],
      profile[5], profile[9], kept.empty() ? "none" : kept);
  settings_menu::SaveSettings();
}

// --- Applying a change -------------------------------------------------------------------------

// The values last applied (NaN: never), game thread.
double g_applied_gamma = NAN;
std::array<double, 4> g_applied_volumes = {NAN, NAN, NAN, NAN};
bool g_applied_active = true;
bool g_gamma_check = false;  // debug: report what the game did with the last gamma apply

// The game's calls of AudioSetupFromProfile live in map data (the front end's, a level's), which
// is freed with the map, so the port calls it through its own copy of such a call: a gcDoFunction
// op in a block of its own, made from the first call the game runs. The function itself is looked
// up by its handle at every call, and Execute does nothing when the handle no longer names it.
constexpr u32 kFunctionVtable = 0x8200AF40;
constexpr u32 kFunctionOpSize = 0x1C;
constexpr u32 kScriptContext = 0x824FA3A8;  // the running script context; Execute reads it
constexpr u32 kBlockSize = 0x1000;
u32 g_block = 0;                        // our guest block: the op, then its argument array
std::atomic<u32> g_audio_setup_op{0};   // our op, once made
std::atomic<u32> g_audio_setup_handle{0};
std::atomic<bool> g_game_ran_setup{false};  // the game ran its own: it read our values then
std::mutex g_seen_mutex;
std::set<u32> g_seen_handles;  // function handles already printed

bool g_in_audio_setup = false;  // game thread: our own call is running
// Set by the world tick when a volume changed; the next script function call the game runs (with
// a script context, which the world tick itself has none of) runs ours first.
std::atomic<bool> g_volumes_pending{false};
std::array<double, 4> g_pending_volumes{};  // game thread
bool g_pending_active = true;
int64_t g_pending_since_ms = 0;

// Our copy of the game's call `op` (no arguments: the four argument slots are empty).
void MakeAudioSetupOp(u8* base, u32 op) {
  if (!g_block || g_audio_setup_op.load()) {
    return;
  }
  const u32 ours = g_block;
  const u32 args = g_block + 0x40;
  std::memset(GuestPtr(base, g_block), 0, 0x80);
  auto store = [base](u32 addr, u32 value) {
    *reinterpret_cast<volatile u32*>(GuestPtr(base, addr)) = __builtin_bswap32(value);
  };
  store(ours + 0x00, kFunctionVtable);
  store(ours + 0x04, Load32(base, op + 0x04));
  store(ours + kFunctionHandle, Load32(base, op + kFunctionHandle));
  store(ours + kFunctionArgs, args);
  // The constructor's own values: a list node pointing at itself, the low bit marking it unused.
  store(ours + 0x14, ours);
  store(ours + 0x18, ours | 1);
  store(args - 4, 4);  // the argument array's capacity, as the constructor's allocation has it
  g_audio_setup_op = ours;
  REXLOG_INFO("eatlead_game: AudioSetupFromProfile call copied from {:08X} to {:08X}", op, ours);
}

void ApplyGamma(u8* base, double gamma) {
  StoreF32(base, kGammaValue, static_cast<f32>(gamma));
  *GuestPtr(base, kGammaDirty) = 1;
}

// True when it ran.
bool RunAudioSetup(PPCContext& ctx, u8* base) {
  const u32 op = g_audio_setup_op.load();
  if (!op || Load32(base, kScriptContext) == 0) {
    return false;
  }
  const PPCContext saved = ctx;
  ctx.r3.u32 = op;
  g_in_audio_setup = true;
  sub_82212D60(ctx, base);
  g_in_audio_setup = false;
  ctx = saved;
  return true;
}

// Each world tick, game thread: apply what changed since the last tick.
void ApplyChanges(u8* base) {
  if (g_carry_pending.load() && g_profile_loaded.load()) {
    CarryOver(base);
  }
  if (g_profile_dump.load() && g_profile_loaded.load()) {
    // Debug, for the tests: what the save's profile holds (never written by the port).
    if (const u32 values = ProfileOptions(base)) {
      g_profile_dump = false;
      const auto p = ReadProfile(base, values);
      REXLOG_INFO("eatlead_game: profile holds invert {:.2f}, aim speed {:.2f}, effects {:.2f}, "
                  "music {:.2f}, voice {:.2f}, interface {:.2f}, gamma {:.2f}; gamma in use {:.2f}",
                  p[0], p[1], p[2], p[3], p[4], p[5], p[9], LoadF32(base, kGammaValue));
    }
  }
  const bool active = Active();
  const bool switched = active != g_applied_active;
  g_applied_active = active;

  // Gamma. With the game's own screen, back to the profile's value (once, at the switch).
  if (active) {
    const double gamma = Value(Option::kGamma);
    if (switched || Changed(gamma, g_applied_gamma)) {
      g_applied_gamma = gamma;
      ApplyGamma(base, gamma);
      g_gamma_check = DebugLog();
      if (DebugLog()) REXLOG_INFO("eatlead_game: gamma applied {:.2f}", gamma);
    } else if (g_gamma_check) {
      // A frame later: the present path rebuilt the ramp (and cleared the flag) from our value.
      g_gamma_check = false;
      REXLOG_INFO("eatlead_game: gamma now {:.2f}, ramp flag {}", LoadF32(base, kGammaValue),
                  *GuestPtr(base, kGammaDirty));
    }
  } else if (switched) {
    if (const u32 values = ProfileOptions(base)) {
      ApplyGamma(base, LoadF32(base, values + 4 * Info(Option::kGamma).profile_index));
    }
    g_applied_gamma = NAN;
  }

  // Volumes: the game's own setup, whose reads now return ours (or the profile's after a switch).
  const std::array<double, 4> volumes = {Value(Option::kEffects), Value(Option::kMusic),
                                         Value(Option::kVoice), Value(Option::kInterface)};
  if (g_game_ran_setup.exchange(false) && active) {
    g_applied_volumes = volumes;  // the game's own setup read these
  }
  bool volume_changed = switched;
  if (active) {
    for (size_t i = 0; i < volumes.size(); ++i) {
      volume_changed = volume_changed || Changed(volumes[i], g_applied_volumes[i]);
    }
  }
  if (volume_changed && g_audio_setup_op.load()) {
    g_applied_volumes = volumes;
    g_pending_volumes = volumes;
    g_pending_active = active;
    if (!g_volumes_pending.exchange(true)) {
      g_pending_since_ms = NowMs();
    }
  }
}

// From the gcDoFunction hook, before the game's call runs. Game thread.
void RunPendingAudioSetup(PPCContext& ctx, u8* base) {
  if (g_in_audio_setup || !g_volumes_pending.load() || !RunAudioSetup(ctx, base)) {
    return;
  }
  g_volumes_pending = false;
  const auto& v = g_pending_volumes;
  REXLOG_INFO("eatlead_game: volumes applied (effects {:.2f}, music {:.2f}, voice {:.2f}, "
              "interface {:.2f}{}) after {} ms",
              v[0], v[1], v[2], v[3], g_pending_active ? "" : ", the profile's",
              NowMs() - g_pending_since_ms);
}

// --- Controller Layout walk --------------------------------------------------------------------

std::mutex g_walk_mutex;
LayoutWalk g_walk;
std::atomic<bool> g_walk_running{false};
// The buttons of the player's that reach the game (LayoutWalk::Allowed): all but while the guard
// after the layout screen is on.
std::atomic<uint16_t> g_walk_allowed{0xFFFF};
std::atomic<uint16_t> g_player_pressed{0};  // new presses since the walk last took them
std::atomic<int64_t> g_player_pressed_ms{0};
std::atomic<uint16_t> g_player_buttons{0};
uint16_t g_previous_buttons = 0;  // polling thread

void LogWalk() {  // g_walk_mutex held
  if (const char* why = g_walk.TakeLog()) {
    REXLOG_INFO("eatlead_game: {}", why);
  }
  g_walk_running = g_walk.Running();
  g_walk_allowed = g_walk.Allowed();
}

// The player's presses since the last call, to the walk (before a dialog op too: the game can run
// the Hide op of a press in the frame it reads it). g_walk_mutex held.
void TakePlayerInput() {
  if (const uint16_t pressed = g_player_pressed.exchange(0)) {
    g_walk.OnPlayerInput(pressed, g_player_pressed_ms.load());
  }
}

void WalkFrame() {
  if (!g_walk_running.load()) {
    return;
  }
  uint16_t press = 0;
  {
    std::lock_guard lock(g_walk_mutex);
    TakePlayerInput();
    if (!game_state::Paused()) {
      g_walk.OnGameRunning();
    }
    press = g_walk.Tick(NowMs(), g_player_buttons.load() == 0);
    LogWalk();
  }
  if (press) {
    game_state::PressButtons(press);
  }
}

// The player's own presses (the walk's go in after the filters, so they never show here). While
// the guard is on, the rest of the pad is taken away from the game.
void PadFilter(uint32_t user, pad::Gamepad& pad, bool& connected) {
  if (user != 0) {
    return;
  }
  const uint16_t buttons = connected ? pad.buttons : 0;
  g_player_buttons.store(buttons);
  const uint16_t pressed = static_cast<uint16_t>(buttons & ~g_previous_buttons);
  if (g_walk_running.load() && pressed != 0) {
    g_player_pressed_ms = NowMs();
    g_player_pressed.fetch_or(pressed);
  }
  g_previous_buttons = buttons;
  const uint16_t allowed = g_walk_allowed.load();
  if (connected && allowed != 0xFFFF) {
    pad.buttons &= allowed;
    pad.left_trigger = pad.right_trigger = 0;
    pad.lx = pad.ly = pad.rx = pad.ry = 0;
  }
}

void OnFrame() {
  WalkFrame();
}

// A map starts loading (on the thread that opens it): the menus the guard watches are gone.
void OnMapOpened(const std::string& /*map*/) {
  if (!g_walk_running.load()) {
    return;
  }
  std::lock_guard lock(g_walk_mutex);
  g_walk.OnMapLoad();
  LogWalk();
}

}  // namespace

GameOptionsSettings& Settings() {
  return g_settings;
}

bool Active() {
  return !g_settings.use_game_options_screen.Get();
}

bool InvertPitch(u8* base) {
  if (Active()) {
    return g_settings.invert_aim.Get();
  }
  const u32 values = ProfileOptions(base);
  return values && InvertFromProfile(LoadF32(base, values));
}

std::string OpText(PPCContext& ctx, u8* base, u32 op) {
  const u32 printer = Load32(base, Load32(base, op) + 0x60);
  PPCFunc* fn = rex::ppc::ResolveFunction(printer);
  if (!fn) {
    return {};
  }
  const PPCContext saved = ctx;
  const u32 sp = ctx.r1.u32;
  const u32 buffer = (sp - 0x500) & ~0xFu;
  constexpr u32 kBufferSize = 0x300;
  std::memset(base + buffer, 0, kBufferSize);
  ctx.r1.u32 = sp - 0xA00;
  ctx.r3.u32 = op;
  ctx.r4.u32 = buffer;
  fn(ctx, base);
  const char* text = reinterpret_cast<const char*>(base + buffer);
  std::string out(text, strnlen(text, kBufferSize - 1));
  ctx = saved;
  return out;
}

DialogName ClassifyDialog(const std::string& op_text) {
  auto names = [&op_text](std::string_view name) {
    for (size_t at = op_text.find(name); at != std::string::npos; at = op_text.find(name, at + 1)) {
      const size_t end = at + name.size();
      const char next = end < op_text.size() ? op_text[end] : ' ';
      if (!(std::isalnum(static_cast<unsigned char>(next)) || next == '_')) {
        return true;
      }
    }
    return false;
  };
  // The layout screen shows through a proxy first.
  if (names("DG_ControllerLayout") || names("DG_ControllerLayout_Proxy")) {
    return DialogName::kControllerLayout;
  }
  if (names("DG_Options")) return DialogName::kOptions;
  if (kbm::ShowsTitleSplash(op_text)) return DialogName::kTitle;
  return DialogName::kOther;
}

bool ShouldReplaceOptions() {
  return Active();
}

void StartControllerLayout() {
  std::lock_guard lock(g_walk_mutex);
  g_walk.Start(NowMs(), game_state::Paused());
  LogWalk();
}

void AfterSaveOp(int number) {
  // Op 3 loads the profile; op 14 saves it, which a new player's first A does to create theirs
  // (it then holds the defaults). Either way the values in memory are the profile's.
  if ((number == 3 || number == 14) && !g_profile_loaded.exchange(true) && DebugLog()) {
    REXLOG_INFO("eatlead_game: profile loaded (save op {})", number);
  }
}

void OnTitleLaunch(rex::kernel::TitleRuntime& title) {
  g_applied_active = Active();
  if (!g_block) {
    auto block = title.GetGuestMemory().Allocate(kBlockSize, kBlockSize,
                                                 rex::kernel::GuestProtect::kReadWrite,
                                                 rex::kernel::GuestHeap::kSystem);
    if (block) {
      g_block = *block;
    } else {
      REXLOG_WARN("eatlead_game: no guest memory for the audio setup call ({}); volume changes "
                  "apply when the game next runs its own",
                  block.error().message);
    }
  }
  g_profile_loaded = false;
  g_profile_dump = DebugLog();
  g_carry_pending = !g_settings.carried_over.Get();
  if (g_carry_pending.load()) {
    REXLOG_INFO("eatlead_game: the game options will be carried over from the profile once it loads");
  }
  static bool added = false;  // once: the title can relaunch
  if (!added) {
    added = true;
    pad::AddFilter(PadFilter);
    game_state::AddFrameCallback(OnFrame);
    game_state::AddMapCallback(OnMapOpened);
  }
  REXLOG_INFO("eatlead_game: {}", Active() ? "the game options are PC Settings'"
                                           : "the game's own Options screen (use_game_options_screen)");
}

// Called by the dialog-op listener in eatlead_settings_menu.cpp for every show op, to follow the
// Controller Layout walk.
bool OnDialogShown(DialogName name) {
  if (!g_walk_running.load()) {
    return false;  // no walk, no let-through: nothing is left over from an earlier one (F4)
  }
  std::lock_guard lock(g_walk_mutex);
  TakePlayerInput();
  const bool let_through =
      g_walk.OnShow(name == DialogName::kOptions            ? LayoutWalk::Dialog::kOptions
                    : name == DialogName::kControllerLayout ? LayoutWalk::Dialog::kLayout
                    : name == DialogName::kTitle            ? LayoutWalk::Dialog::kTitle
                                                            : LayoutWalk::Dialog::kOther,
                    NowMs());
  LogWalk();
  return let_through;
}

void OnDialogHidden(PPCContext& ctx, u8* base, u32 op) {
  if (!g_walk_running.load()) {
    return;
  }
  const std::string text = op ? OpText(ctx, base, op) : std::string();
  std::lock_guard lock(g_walk_mutex);
  TakePlayerInput();
  const HideKind kind = ClassifyHide(text);
  if (g_walk.Guarding()) {
    REXLOG_INFO("eatlead_game: controller layout: hide op '{}' ({})", text,
                kind == HideKind::kInitiator ? "a dialog closing on a press" : "not a close");
  }
  g_walk.OnHide(kind);
  LogWalk();
}

}  // namespace eatlead::game_options

using namespace eatlead::game_options;

// The profile's one read function, 0x821A3250(profile, &handle) -> f1. GS_Profile_Options' values
// of ours come from the settings instead, unless the game's own screen is in use.
REX_HOOK_RAW(sub_821A3250) {
  const u32 handle = ctx.r4.u32;
  const u64 caller = ctx.lr;
  __imp__sub_821A3250(ctx, base);
  if (handle == 0) {
    return;
  }
  const u32 group = Load32(base, handle);
  if (group == 0 || group != OptionsGroupHandle(base)) {
    return;
  }
  const u32 index = Load32(base, handle + 4) & 0xFFFF;
  const auto option = OptionForIndex(index);
  if (!option) {
    return;
  }
  const double game_value = ctx.f1.f64;
  const bool active = Active();
  if (active) {
    ctx.f1.f64 = static_cast<f64>(static_cast<f32>(Value(*option)));
  }
  if (DebugLog()) {
    static std::mutex mutex;
    static std::map<std::pair<u32, u32>, double> logged;  // the last value per caller and index
    std::lock_guard lock(mutex);
    // When a caller's value of an index changes, and every read during our own audio setup.
    auto [it, fresh] = logged.try_emplace({static_cast<u32>(caller), index}, ctx.f1.f64);
    if (fresh || it->second != ctx.f1.f64 || g_in_audio_setup) {
      it->second = ctx.f1.f64;
      REXLOG_INFO("eatlead_game: read option {} from {:08X}: profile {:.2f} -> {} {:.2f}", index,
                  static_cast<u32>(caller), game_value, active ? "ours" : "the game's own",
                  ctx.f1.f64);
    }
  }
}

// The gamma setter (console op 14 and the game's own Options): ours instead, so whatever the game
// sets gamma from, it gets the player's choice.
REX_HOOK_RAW(sub_820B1330) {
  if (Active()) {
    const double game_value = ctx.f1.f64;
    ctx.f1.f64 = static_cast<f64>(static_cast<f32>(Value(Option::kGamma)));
    if (DebugLog()) {
      REXLOG_INFO("eatlead_game: the game sets gamma {:.2f} -> ours {:.2f}", game_value, ctx.f1.f64);
    }
  }
  __imp__sub_820B1330(ctx, base);
}

// gcDoFunction::Execute(op): finds the game's calls of AudioSetupFromProfile (by the function's
// own text, once per function), to copy one and to know when the game ran its own.
REX_HOOK_RAW(sub_82212D60) {
  const u32 op = ctx.r3.u32;
  const u32 function = op ? Load32(base, op + kFunctionHandle) : 0;
  u32 known = g_audio_setup_handle.load();
  if (known == 0 && function != 0) {
    bool fresh;
    {
      std::lock_guard lock(g_seen_mutex);
      fresh = g_seen_handles.size() < 4096 && g_seen_handles.insert(function).second;
    }
    if (fresh) {
      const std::string text = OpText(ctx, base, op);
      if (text.find(kAudioSetup) != std::string::npos) {
        g_audio_setup_handle = known = function;
        const u32 args = Load32(base, op + kFunctionArgs);
        REXLOG_INFO("eatlead_game: AudioSetupFromProfile found ({:08X}, map {}, arguments {:08X} "
                    "{:08X} {:08X} {:08X}) '{}'",
                    op, eatlead::game_state::CurrentMap(), args ? Load32(base, args) : 0,
                    args ? Load32(base, args + 4) : 0, args ? Load32(base, args + 8) : 0,
                    args ? Load32(base, args + 12) : 0, text);
      }
    }
  }
  const bool audio_setup = known != 0 && function == known && op != g_audio_setup_op.load();
  if (audio_setup) {
    MakeAudioSetupOp(base, op);
  }
  RunPendingAudioSetup(ctx, base);
  __imp__sub_82212D60(ctx, base);
  if (audio_setup) {
    g_game_ran_setup = true;
    if (DebugLog()) REXLOG_INFO("eatlead_game: the game ran its audio setup ({:08X})", op);
  }
}

// World tick (0x8225E028), game thread, every gameplay and front end frame, also while paused:
// applies the changes made in PC Settings.
REX_HOOK_RAW(sub_8225E028) {
  ApplyChanges(base);
  __imp__sub_8225E028(ctx, base);
}

// Native bus volume setter (gcDoAudioBusOp op 3), logged for the tests: dummy audio is silent.
REX_HOOK_RAW(sub_820EA9E8) {
  if (DebugLog() && g_in_audio_setup) {
    REXLOG_INFO("eatlead_game: bus {:08X} volume {:.3f}", ctx.r3.u32, ctx.f1.f64);
  }
  __imp__sub_820EA9E8(ctx, base);
}

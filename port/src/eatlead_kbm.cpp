// eatlead - keyboard and mouse mode. See notes/kbm.md.
//
// Keys reach the game as pad buttons and sticks, merged into user 0's state at the game's own
// XInputGetState wrapper, so menus, holds and repeats work as on a pad. The mouse aims either as
// an exact float right stick (written after the game builds its input elements) or by turning the
// camera directly. Decisions live in eatlead_kbm_logic.h.

#include "eatlead_kbm.h"

#include "generated/default/eatlead_funcs.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <rex/hid/binding.h>
#include <rex/hid/input_system.h>
#include <rex/input_keys.h>
#include <rex/kernel/guest_memory.h>
#include <rex/kernel/memory_view.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>

#include "eatlead_cursor.h"
#include "eatlead_cursor_logic.h"
#include "eatlead_game_options.h"
#include "eatlead_game_state.h"
#include "eatlead_glyph_sheet.h"
#include "eatlead_glyphs.h"
#include "eatlead_settings_menu.h"
#include "eatlead_kbm_logic.h"
#include "eatlead_pad.h"

namespace eatlead::kbm {

namespace {

KbmSettings g_settings;
rex::hid::IInputSystem* g_input = nullptr;
std::optional<rex::kernel::MemoryView> g_view;
rex::ui::IUISystem* g_ui = nullptr;

// Guest addresses, see notes/kbm.md sections 2 and 3.
constexpr u32 kElementTable = 0x824BACD0;  // pad 0's input elements, 0x18 bytes each
constexpr u32 kElementSize = 0x18;
constexpr u32 kElemRX = 1;
constexpr u32 kElemRY = 3;
constexpr u32 kElemRMagnitude = 27;
constexpr u32 kElemRAngle = 29;
constexpr u32 kCameraManager = 0x824FA410;  // [ ]+0x10 = main camera
constexpr u32 kCameraStateSize = 0x240;
// Camera state offsets. The camera script reads variables 26 / 27 (current heading / pitch,
// degrees) and writes variables 9 / 10 (wanted heading / pitch) every frame.
constexpr u32 kCamHeading = 0x100;
constexpr u32 kCamPitch = 0x104;
constexpr u32 kCamWantedHeading = 0x110;
constexpr u32 kCamWantedPitch = 0x114;
constexpr u32 kCameraVarEnum = 0x44;  // gcValCameraVariable: variable enum
constexpr u32 kCamVarHeading = 26;    // current heading, read by the camera script every gameplay frame

u8* GuestPtr(u8* base, u32 addr) {
  return base + addr + (REX_PHYSICAL_OFFSET_IN_CODE && addr >= 0xE0000000u ? 0x1000u : 0u);
}
u32 Load32(u8* base, u32 addr) {
  return __builtin_bswap32(*reinterpret_cast<volatile u32*>(GuestPtr(base, addr)));
}
void Store32(u8* base, u32 addr, u32 value) {
  *reinterpret_cast<volatile u32*>(GuestPtr(base, addr)) = __builtin_bswap32(value);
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
  Store32(base, addr, bits);
}

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

bool RawAim() {
  return g_settings.aim.Get() == "raw";
}

Mode CurrentMode() {
  const std::string mode = g_settings.mode.Get();
  if (mode == "kbm") {
    return Mode::kKbm;
  }
  if (mode == "pad") {
    return Mode::kPad;
  }
  return Mode::kAuto;
}

// ---------------------------------------------------------------------------------------------
// Bindings: one per pad input, so every game action that pad input performs follows the key.
// The setting names are eatlead_keys.<name>.

enum Binding : size_t {
  kBindA,
  kBindB,
  kBindX,
  kBindY,
  kBindLB,
  kBindRB,
  kBindLT,
  kBindRT,
  kBindL3,
  kBindR3,
  kBindStart,
  kBindBack,
  kBindDpadUp,
  kBindDpadDown,
  kBindDpadLeft,
  kBindDpadRight,
  kBindForward,
  kBindBackward,
  kBindLeft,
  kBindRight,
  kBindWalk,
  kBindCount,
};

// Pad bits of the button bindings, in Binding order up to kBindDpadRight. Triggers are 0.
constexpr std::array<u16, kBindDpadRight + 1> kBindingButtons = {
    kButtonA,   kButtonB,  kButtonX,       kButtonY,         kLeftShoulder,
    kRightShoulder, 0,      0,             kLeftThumb,       kRightThumb,
    kStart,     kBack,     kDpadUp,        kDpadDown,        kDpadLeft,
    kDpadRight,
};

constexpr rex::hid::BindingConfig kBindingConfigs[kBindCount] = {
    // Actions from the game's Controller Layout screen. Shift (sprint), Ctrl (crouch) and Alt
    // (walk) are eatlead_kbm.shift / ctrl / alt, since binding text cannot name a bare modifier.
    {.name = "a", .defaults = "Space,Return",
     .description = "Pad A: enter/exit cover, move around cover, menu accept"},
    {.name = "b", .defaults = "E",
     .description = "Pad B: change cover, move to adjacent cover, vault over cover"},
    {.name = "x", .defaults = "F,V,Mouse4",
     .description = "Pad X: interact, pick up / swap guns, melee (face the enemy)"},
    {.name = "y", .defaults = "Q", .description = "Pad Y: point to cover"},
    {.name = "lb", .defaults = "", .description = "Pad LB: sprint (also Shift, eatlead_kbm.shift)"},
    {.name = "rb", .defaults = "R", .description = "Pad RB: reload"},
    {.name = "lt", .defaults = "RMB", .description = "Pad LT: zoom (hold)"},
    {.name = "rt", .defaults = "LMB", .description = "Pad RT: fire"},
    {.name = "l3", .defaults = "C",
     .description = "Pad L3 (left stick click): crouch in cover (also Ctrl, eatlead_kbm.ctrl)"},
    {.name = "r3", .defaults = "Tab,MMB",
     .description = "Pad R3 (right stick click): aim/camera position"},
    {.name = "start", .defaults = "Escape", .description = "Pad START: pause"},
    {.name = "back", .defaults = "Backspace", .description = "Pad BACK: menu back"},
    {.name = "dpad_up", .defaults = "3,Up",
     .description = "Pad d-pad up: activate an upgrade (fire or ice), menu up"},
    {.name = "dpad_down", .defaults = "4,Down",
     .description = "Pad d-pad down: activate an upgrade (fire or ice), menu down"},
    {.name = "dpad_left", .defaults = "1,Left,WheelDown",
     .description = "Pad d-pad left: cycle weapon, menu left"},
    {.name = "dpad_right", .defaults = "2,Right,WheelUp",
     .description = "Pad d-pad right: cycle weapon, menu right"},
    {.name = "move_forward", .defaults = "W", .description = "Move forward (left stick up)"},
    {.name = "move_back", .defaults = "S", .description = "Move back (left stick down)"},
    {.name = "move_left", .defaults = "A", .description = "Move left (left stick left)"},
    {.name = "move_right", .defaults = "D", .description = "Move right (left stick right)"},
    {.name = "walk", .defaults = "Z",
     .description = "Walk while held (pushes the left stick only part way)"},
};

// Freed by Shutdown (App::OnShutdown), while the input system and the settings registry still exist:
// the set must not outlive the input system, and the registry ends its session after OnShutdown.
rex::hid::IBindingSet* g_bindings = nullptr;
rex::ScopeGuard* g_listener_guard = nullptr;
std::array<std::vector<rex::InputSource>, kBindCount> g_sources;  // game thread
u32 g_sources_generation = ~0u;

// Keys and mouse buttons pressed since the last frame, so a tap shorter than a frame still lands.
// Index = VirtualKey.
std::array<std::atomic<u64>, 4> g_latched{};

void Latch(u16 key) {
  if (key < 256) {
    g_latched[key >> 6].fetch_or(u64{1} << (key & 63), std::memory_order_relaxed);
  }
}

std::optional<rex::MouseButton> MouseButtonOf(rex::VirtualKey key) {
  switch (key) {
    case rex::VirtualKey::kLButton:
      return rex::MouseButton::kLeft;
    case rex::VirtualKey::kRButton:
      return rex::MouseButton::kRight;
    case rex::VirtualKey::kMButton:
      return rex::MouseButton::kMiddle;
    case rex::VirtualKey::kXButton1:
      return rex::MouseButton::kX1;
    case rex::VirtualKey::kXButton2:
      return rex::MouseButton::kX2;
    default:
      return std::nullopt;
  }
}

rex::VirtualKey KeyOfMouseButton(rex::MouseButton button) {
  switch (button) {
    case rex::MouseButton::kLeft:
      return rex::VirtualKey::kLButton;
    case rex::MouseButton::kRight:
      return rex::VirtualKey::kRButton;
    case rex::MouseButton::kMiddle:
      return rex::VirtualKey::kMButton;
    case rex::MouseButton::kX1:
      return rex::VirtualKey::kXButton1;
    case rex::MouseButton::kX2:
      return rex::VirtualKey::kXButton2;
    default:
      return rex::VirtualKey::kNone;
  }
}

// ---------------------------------------------------------------------------------------------
// Per-frame state, built at the start of InputTick and read by the pad and element hooks.

struct Frame {
  bool inject = false;      // keys are merged into user 0's pad
  bool kbm_active = false;  // the mouse aims and aim assist follows eatlead_kbm.aim_assist
  KbmFrame keys;
  f32 dx = 0.0f;
  f32 dy = 0.0f;
  u32 ticks = 0;
};

std::mutex g_frame_mutex;
Frame g_frame;
std::mutex g_switch_mutex;
DeviceSwitch g_switch;
TitleStart g_title_start;  // game thread
bool g_title_start_down = false;  // game thread: the A keys are pressing START this frame
FrontEndBack g_front_end_back;     // game thread
bool g_front_end_back_down = false;  // game thread: the START keys are pressing B this frame
int g_pad_present_logged = -1;    // game thread: the controller presence logged last, -1 none
std::atomic<bool> g_kbm_active{false};
GameplayCameraGate g_camera_gate;
int64_t g_last_gameplay_ms = INT64_MIN / 2;  // game thread
int64_t g_last_gate_log_ms = 0;

// Mouse wheel notches become button pulses: down for kPulseFrames, then up for kPulseFrames, so
// the game sees one press per notch.
constexpr int kPulseFrames = 2;
struct WheelPulse {
  int pending = 0;
  int phase = 0;  // >0 down frames left, <0 up frames left
  bool Step() {
    if (phase > 0) {
      if (--phase == 0) {
        phase = -kPulseFrames;
      }
      return true;
    }
    if (phase < 0) {
      ++phase;
      return false;
    }
    if (pending > 0) {
      --pending;
      phase = kPulseFrames - 1;
      return true;
    }
    return false;
  }
};
WheelPulse g_wheel_up;
WheelPulse g_wheel_down;

rex::PointerMode g_pointer_mode = rex::PointerMode::kFree;

// Debug state.
std::atomic<int> g_debug_nudge_heading{0};
std::atomic<int> g_debug_nudge_pitch{0};
int g_debug_trace_frames = 0;
std::atomic<u32> g_pad_polls[4] = {};
std::atomic<u32> g_assist_zeroed{0};
struct CameraVarStats {
  std::atomic<u32> gets{0};
  std::atomic<u32> sets{0};
  std::atomic<f32> last_get{0.0f};
  std::atomic<f32> last_set{0.0f};
};
std::array<CameraVarStats, 33> g_camera_vars;
int64_t g_last_debug_log_ms = 0;
// Raw aim diagnostics: what was written last frame, to see what the script did with it.
struct RawWrite {
  bool valid = false;
  f32 heading_before = 0.0f;
  f32 pitch_before = 0.0f;
  f32 heading = 0.0f;
  f32 pitch = 0.0f;
};
RawWrite g_last_raw_write;

// The last kHistoryFrames frames of raw aim, dumped to the log by F10 (debug_log), so the frames
// around a stuck camera can be read back exactly.
struct FrameRecord {
  int64_t ms = 0;
  u32 state = 0;
  f32 dx = 0.0f;
  f32 dy = 0.0f;
  f32 heading_before = 0.0f;
  f32 heading_after = 0.0f;
  f32 pitch_before = 0.0f;
  f32 pitch_after = 0.0f;
  bool kbm = false;
  bool locked = false;
  bool zoom = false;
};
constexpr size_t kHistoryFrames = 120;
std::array<FrameRecord, kHistoryFrames> g_history{};
size_t g_history_next = 0;
std::atomic<int> g_marker_requests{0};
int g_marker_count = 0;

void RecordFrame(const FrameRecord& record) {
  g_history[g_history_next] = record;
  g_history_next = (g_history_next + 1) % kHistoryFrames;
}

void DumpHistory() {
  ++g_marker_count;
  REXLOG_INFO("eatlead_kbm: ===== MARKER {} (F10): last {} frames, oldest first =====",
              g_marker_count, kHistoryFrames);
  for (size_t i = 0; i < kHistoryFrames; ++i) {
    const FrameRecord& r = g_history[(g_history_next + i) % kHistoryFrames];
    if (r.ms == 0) {
      continue;
    }
    REXLOG_INFO("eatlead_kbm: m{} {} st {:08X} kbm {} lock {} zoom {} d ({:.0f},{:.0f}) "
                "h {:.3f}->{:.3f} p {:.3f}->{:.3f}",
                g_marker_count, r.ms % 100000, r.state, r.kbm ? 1 : 0, r.locked ? 1 : 0,
                r.zoom ? 1 : 0, r.dx, r.dy, r.heading_before, r.heading_after, r.pitch_before,
                r.pitch_after);
  }
  REXLOG_INFO("eatlead_kbm: ===== END MARKER {} =====", g_marker_count);
}
int64_t g_last_undo_log_ms = 0;
bool ZoomHeld();
int64_t g_last_auto_nudge_ms = 0;
// Heading change per second against mouse x counts, for the sign and gain of the camera.
f64 g_turn_deg = 0.0;
f64 g_turn_counts = 0.0;
f64 g_pitch_deg = 0.0;
f64 g_pitch_counts = 0.0;
f32 g_last_heading = 0.0f;
f32 g_last_pitch = 0.0f;
bool g_have_last_heading = false;

bool UiAllowsInput() {
  return g_ui && g_ui->IsFocused() && !g_ui->IsExclusiveInputActive();
}

void NoteKbmInput() {
  std::lock_guard lock(g_switch_mutex);
  g_switch.OnKbmInput(NowMs());
}

class Listener final : public rex::ui::IUIEventListener {
 public:
  void OnUIEvent(const rex::ui::UIEvent&) override {}

  void OnInputEvent(rex::InputEvent& event) override {
    using Type = rex::InputEvent::Type;
    if (!UiAllowsInput()) {
      return;
    }
    switch (event.type) {
      case Type::kKeyDown:
        if (!event.repeat) {
          Latch(static_cast<u16>(event.key));
          if (event.key == rex::VirtualKey::kF10 && g_settings.debug_log.Get()) {
            g_marker_requests.fetch_add(1);
          }
          if (g_settings.debug_keys.Get()) {
            if (event.key == rex::VirtualKey::kF8) {
              g_debug_nudge_heading.fetch_add(1);
            } else if (event.key == rex::VirtualKey::kF9) {
              g_debug_nudge_pitch.fetch_add(1);
            }
          }
        }
        NoteKbmInput();
        break;
      case Type::kButtonDown:
        Latch(static_cast<u16>(KeyOfMouseButton(event.button)));
        NoteKbmInput();
        break;
      case Type::kWheel:
        NoteKbmInput();
        break;
      case Type::kMotion: {
        // Locked: relative deltas. Free: positions, so measure the jump ourselves. A few pixels
        // of travel are needed, so a desk bump does not take the game from the pad.
        f32 dx = event.dx;
        f32 dy = event.dy;
        if (dx == 0.0f && dy == 0.0f) {
          // The first position only sets the origin (the window can open under the pointer).
          dx = has_last_ ? event.x - last_x_ : 0.0f;
          dy = has_last_ ? event.y - last_y_ : 0.0f;
          last_x_ = event.x;
          last_y_ = event.y;
          has_last_ = true;
        }
        if (std::fabs(dx) + std::fabs(dy) >= 4.0f) {
          NoteKbmInput();
        }
        break;
      }
      default:
        break;
    }
  }

 private:
  f32 last_x_ = 0.0f;
  f32 last_y_ = 0.0f;
  bool has_last_ = false;
};

Listener g_listener;

void RefreshSources() {
  if (!g_bindings) {
    return;
  }
  const u32 generation = g_bindings->GetGeneration();
  if (generation == g_sources_generation) {
    return;
  }
  g_sources_generation = generation;
  for (size_t i = 0; i < kBindCount; ++i) {
    g_sources[i] = g_bindings->GetSources(i);
  }
  for (std::string& error : g_bindings->TakeParseErrors()) {
    REXLOG_WARN("eatlead_kbm: binding: {}", error);
  }
}

// The binding text cannot name a bare Shift, Ctrl or Alt, so eatlead_kbm.shift/ctrl/alt name the
// binding each one also triggers.
std::optional<size_t> BindingByName(const std::string& name) {
  for (size_t i = 0; i < kBindCount; ++i) {
    if (kBindingConfigs[i].name == name) {
      return i;
    }
  }
  return std::nullopt;
}

bool SourceDown(const rex::InputSource& source, const std::array<u64, 4>& latched,
                bool wheel_up, bool wheel_down, rex::KeyModifiers held) {
  switch (source.type) {
    case rex::InputSourceType::kMouseWheel:
      return source.sign > 0 ? wheel_up : wheel_down;
    case rex::InputSourceType::kKey: {
      if (!rex::HasFlags(held, source.modifiers)) {
        return false;
      }
      const u16 code = source.code;
      if (code < 256 && ((latched[code >> 6] >> (code & 63)) & 1)) {
        return true;
      }
      const auto key = static_cast<rex::VirtualKey>(code);
      if (const auto button = MouseButtonOf(key)) {
        return g_input->IsButtonDown(*button);
      }
      return g_input->IsKeyDown(key);
    }
    default:
      return false;  // pad inputs reach the game through the pad itself
  }
}

// Main camera's current state block, or 0 before the camera exists.
u32 CameraState(u8* base) {
  const u32 manager = Load32(base, kCameraManager);
  if (manager == 0) {
    return 0;
  }
  const u32 camera = manager + 0x10;
  const u32 index = Load32(base, camera + 0x20);
  if (index == 0 || index > 16) {
    return 0;
  }
  return camera + index * kCameraStateSize - 0x210;
}

void LogDebug(u8* base, const Frame& frame) {
  const int64_t now = NowMs();
  if (now - g_last_debug_log_ms < 1000) {
    return;
  }
  g_last_debug_log_ms = now;
  const u32 state = CameraState(base);
  REXLOG_INFO(
      "eatlead_kbm: kbm {} inject {} keys {:04X} lt {} rt {} move {} ({},{}) motion ({:.1f},{:.1f}) "
      "ticks {} polls {}/{}/{}/{} assist_zeroed {} cam {:08X} h {:.2f} p {:.2f} want {:.2f} {:.2f} "
      "turned {:.2f} deg for {:.0f} counts, pitch {:.2f} for {:.0f} counts, zoom {} pointer {}",
      frame.kbm_active, frame.inject, frame.keys.buttons, frame.keys.left_trigger,
      frame.keys.right_trigger, frame.keys.move, frame.keys.lx, frame.keys.ly, frame.dx, frame.dy,
      frame.ticks, g_pad_polls[0].exchange(0), g_pad_polls[1].exchange(0),
      g_pad_polls[2].exchange(0), g_pad_polls[3].exchange(0), g_assist_zeroed.exchange(0), state,
      state ? LoadF32(base, state + kCamHeading) : 0.0f,
      state ? LoadF32(base, state + kCamPitch) : 0.0f,
      state ? LoadF32(base, state + kCamWantedHeading) : 0.0f,
      state ? LoadF32(base, state + kCamWantedPitch) : 0.0f, g_turn_deg, g_turn_counts,
      g_pitch_deg, g_pitch_counts, ZoomHeld(),
      g_pointer_mode == rex::PointerMode::kLocked ? "locked" : "free");
  g_turn_deg = g_turn_counts = g_pitch_deg = g_pitch_counts = 0.0;
  std::string vars;
  for (size_t i = 0; i < g_camera_vars.size(); ++i) {
    CameraVarStats& stats = g_camera_vars[i];
    const u32 gets = stats.gets.exchange(0);
    const u32 sets = stats.sets.exchange(0);
    if (gets || sets) {
      vars += std::format(" [{}] get {} ({:.2f}) set {} ({:.2f})", i, gets, stats.last_get.load(),
                          sets, stats.last_set.load());
    }
  }
  if (!vars.empty()) {
    REXLOG_INFO("eatlead_kbm: camera vars/s{}", vars);
  }
}

// Debug: one-frame camera nudges (notes/kbm.md 4.3) and a per-frame trace after them.
void DebugCamera(u8* base) {
  const u32 state = CameraState(base);
  if (state == 0) {
    return;
  }
  // Auto nudge: once every 15 s of gameplay (the camera script is running), so the test needs
  // nobody at the keys.
  const int64_t now = NowMs();
  if (g_settings.debug_auto_nudge.Get() && g_camera_vars[26].gets.load() > 0 &&
      now - g_last_auto_nudge_ms >= 15000) {
    g_last_auto_nudge_ms = now;
    g_debug_nudge_heading.fetch_add(1);
  }
  auto nudge = [&](u32 current, u32 wanted, const char* what) {
    const f32 before = LoadF32(base, current);
    StoreF32(base, current, before + 5.0f);
    StoreF32(base, wanted, LoadF32(base, wanted) + 5.0f);
    REXLOG_INFO("eatlead_kbm: debug {} +5: {:.2f} -> {:.2f}", what, before,
                LoadF32(base, current));
    g_debug_trace_frames = 20;
  };
  if (g_debug_nudge_heading.exchange(0) > 0) {
    nudge(state + kCamHeading, state + kCamWantedHeading, "heading");
  }
  if (g_debug_nudge_pitch.exchange(0) > 0) {
    nudge(state + kCamPitch, state + kCamWantedPitch, "pitch");
  }
  if (g_debug_trace_frames > 0) {
    --g_debug_trace_frames;
    REXLOG_INFO("eatlead_kbm: trace h {:.3f} p {:.3f} want {:.3f} {:.3f}",
                LoadF32(base, state + kCamHeading), LoadF32(base, state + kCamPitch),
                LoadF32(base, state + kCamWantedHeading), LoadF32(base, state + kCamWantedPitch));
  }
}

// Raw aim (Tier B): mouse counts straight into the camera's heading and pitch, before the camera
// script runs. The script takes the current heading/pitch as its starting point (phase 0: a
// one-frame write there persists, notes/kbm.md 4.3), so recoil, cover rotation and the game's
// pitch clamp still apply on top.
u32 g_last_camera_state = 0;
TransitionCarry g_carry_heading;
TransitionCarry g_carry_pitch;
bool g_last_zoom = false;
int64_t g_last_carry_log_ms = 0;

// Debug (eatlead_kbm.debug_log): which way a vertical mouse move turns, at most four times a second.
void LogAim(const char* path, double dy, double vertical, bool invert) {
  static int64_t last_ms = 0;
  if (!g_settings.debug_log.Get() || dy == 0.0 || NowMs() - last_ms < 250) {
    return;
  }
  last_ms = NowMs();
  REXLOG_INFO("eatlead_kbm: {} dy {:+.0f} -> vertical {:+.4f} (inverted here: {})", path, dy,
              vertical, invert);
}

void ApplyRawAim(u8* base, const Frame& frame) {
  u32 state = CameraState(base);
  // Only into a committed, writable state block (the camera manager pointer can outlive a level).
  if (state && (!g_view ||
                !g_view->TryTranslateVirtual<u8*>(state + kCamHeading,
                                                  rex::kernel::kMemoryProtectWrite) ||
                !g_view->TryTranslateVirtual<u8*>(state + kCamWantedPitch + 3,
                                                  rex::kernel::kMemoryProtectWrite))) {
    state = 0;
  }
  const int64_t now = NowMs();
  // Zoom in/out push and pop a camera state and then blend: open a transition window on either.
  const bool zoom = ZoomHeld();
  if (zoom != g_last_zoom) {
    g_last_zoom = zoom;
    g_carry_heading.Start(now);
    g_carry_pitch.Start(now);
  }
  if (state != g_last_camera_state) {
    g_carry_heading.Start(now);
    g_carry_pitch.Start(now);
    g_carry_heading.Forget();  // last frame's write went to another state
    g_carry_pitch.Forget();
    // The camera keeps a stack of states (zoom, cover and so on push one). The write always goes
    // to the current one, the same one the camera variables address.
    if (g_settings.debug_log.Get()) {
      REXLOG_INFO("eatlead_kbm: camera state {:08X} -> {:08X}", g_last_camera_state, state);
    }
    g_last_camera_state = state;
    g_last_raw_write.valid = false;
  }
  if (state == 0) {
    return;
  }
  // Raw aim bypasses the game's Invert Aim Pitch, so it applies it itself (the one PC Settings row
  // eatlead_game.invert_aim, or the profile's with the game's own Options screen).
  const bool invert = game_options::InvertPitch(base);
  const Turn turn =
      MouseToTurn(frame.dx, frame.dy, g_settings.sensitivity.Get(), ZoomHeld(),
                  g_settings.zoom_sensitivity.Get(), invert);
  LogAim("raw aim", frame.dy, turn.pitch, invert);
  const f32 heading_now = LoadF32(base, state + kCamHeading);
  const f32 pitch_now = LoadF32(base, state + kCamPitch);
  // Log when the camera script threw last frame's turn away (the angle is back where it was
  // before the write), so a stuck direction shows up in the log with the numbers.
  if (g_last_raw_write.valid && g_settings.debug_log.Get()) {
    const RawWrite& w = g_last_raw_write;
    const bool heading_undone = w.heading != w.heading_before &&
                                std::fabs(heading_now - w.heading_before) < 0.001f;
    const bool pitch_undone =
        w.pitch != w.pitch_before && std::fabs(pitch_now - w.pitch_before) < 0.001f;
    if ((heading_undone || pitch_undone) && !g_carry_heading.Active(now) &&
        now - g_last_undo_log_ms >= 200) {
      g_last_undo_log_ms = now;
      REXLOG_INFO("eatlead_kbm: raw turn undone by the game: heading {:.2f} -> wrote {:.2f} -> "
                  "{:.2f}, pitch {:.2f} -> wrote {:.2f} -> {:.2f}",
                  w.heading_before, w.heading, heading_now, w.pitch_before, w.pitch, pitch_now);
    }
  }
  g_last_raw_write.valid = false;
  // During a camera transition, give back what the blend took from last frame's turn.
  const f64 carry_yaw = g_carry_heading.Carry(heading_now, now, true);
  const f64 carry_pitch = g_carry_pitch.Carry(pitch_now, now, false);
  if ((carry_yaw != 0.0 || carry_pitch != 0.0) && g_settings.debug_log.Get() &&
      now - g_last_carry_log_ms >= 100) {
    g_last_carry_log_ms = now;
    REXLOG_INFO("eatlead_kbm: transition carry heading {:+.3f} pitch {:+.3f}", carry_yaw,
                carry_pitch);
  }
  const f64 yaw = turn.yaw + carry_yaw;
  const f32 pitch = static_cast<f32>(ApplyPitchTurn(pitch_now, turn.pitch + carry_pitch));
  if (yaw == 0.0 && pitch == pitch_now) {
    g_carry_heading.Wrote(heading_now, 0.0);
    g_carry_pitch.Wrote(pitch_now, 0.0);
    return;
  }
  f64 heading = heading_now + yaw;
  heading -= 360.0 * std::floor((heading + 180.0) / 360.0);  // keep it in [-180, 180)
  const f32 pitch_delta = pitch - pitch_now;
  StoreF32(base, state + kCamHeading, static_cast<f32>(heading));
  StoreF32(base, state + kCamPitch, pitch);
  const f32 wanted_heading = LoadF32(base, state + kCamWantedHeading);
  StoreF32(base, state + kCamWantedHeading,
           wanted_heading + static_cast<f32>(heading - heading_now));
  StoreF32(base, state + kCamWantedPitch, LoadF32(base, state + kCamWantedPitch) + pitch_delta);
  g_last_raw_write = {true, heading_now, pitch_now, static_cast<f32>(heading), pitch};
  g_carry_heading.Wrote(static_cast<f32>(heading), yaw);
  g_carry_pitch.Wrote(pitch, pitch_delta);
}

// A real controller on any user. The SDK's idle pad (user 0 always looks connected) and its own
// keyboard pad are not pads here: GetPadInfo skips them.
bool PadPresent() {
  if (g_settings.debug_fake_pad.Get()) {
    return true;
  }
  for (u32 user = 0; user < 4; ++user) {
    if (g_input->GetPadInfo(user)) {
      return true;
    }
  }
  return false;
}

void BuildFrame(u8* base, u32 ticks) {
  Frame frame;
  frame.ticks = ticks;
  if (!g_input) {
    return;
  }
  const bool usable = UiAllowsInput();
  const rex::PointerDelta motion = g_input->TakeMotion();
  const i32 wheel = g_input->TakeWheel();
  std::array<u64, 4> latched{};
  for (size_t i = 0; i < latched.size(); ++i) {
    latched[i] = g_latched[i].exchange(0, std::memory_order_relaxed);
  }
  const Mode mode = CurrentMode();
  RefreshSources();

  if (usable && mode != Mode::kPad) {
    g_wheel_up.pending += wheel > 0 ? wheel : 0;
    g_wheel_down.pending += wheel < 0 ? -wheel : 0;
    const bool wheel_up = g_wheel_up.Step();
    const bool wheel_down = g_wheel_down.Step();
    const rex::KeyModifiers held = g_input->GetModifiers();
    std::array<bool, kBindCount> down{};
    for (size_t i = 0; i < kBindCount; ++i) {
      for (const rex::InputSource& source : g_sources[i]) {
        if (SourceDown(source, latched, wheel_up, wheel_down, held)) {
          down[i] = true;
          break;
        }
      }
    }
    const std::pair<rex::VirtualKey, std::string> modifier_binds[] = {
        {rex::VirtualKey::kShift, g_settings.shift.Get()},
        {rex::VirtualKey::kControl, g_settings.ctrl.Get()},
        {rex::VirtualKey::kMenu, g_settings.alt.Get()},
    };
    for (const auto& [key, name] : modifier_binds) {
      const auto binding = BindingByName(name);
      const u16 code = static_cast<u16>(key);
      if (binding && (g_input->IsKeyDown(key) || ((latched[code >> 6] >> (code & 63)) & 1))) {
        down[*binding] = true;
      }
    }
    for (size_t i = 0; i < kBindingButtons.size(); ++i) {
      if (down[i]) {
        frame.keys.buttons = static_cast<u16>(frame.keys.buttons | kBindingButtons[i]);
      }
    }
    // The title screen holds the game paused with DG_Splash up; the main menu that START opens
    // unpauses it (notes/kbm.md 6.1).
    const bool title_up = glyphs::SplashShown() && game_state::Paused();
    // In the front end's menus Escape (the START keys) is back, B; on levels it stays START.
    const u16 start_keys = frame.keys.buttons;
    frame.keys.buttons = g_front_end_back.Apply(
        start_keys, game_state::InFrontEndMap() && !title_up && !game_state::MoviePlaying());
    const bool front_end_back = (start_keys & kStart) && !(frame.keys.buttons & kStart);
    if (front_end_back && !g_front_end_back_down) {
      REXLOG_INFO("eatlead_kbm: front end: the START keys press B (back)");
    }
    g_front_end_back_down = front_end_back;
    const u16 keys = frame.keys.buttons;
    frame.keys.buttons = g_title_start.Apply(keys, title_up);
    const bool title_start = (keys & kButtonA) && !(frame.keys.buttons & kButtonA);
    if (title_start && !g_title_start_down) {
      REXLOG_INFO("eatlead_kbm: title screen: the A keys press START");
    }
    g_title_start_down = title_start;
    frame.keys.left_trigger = down[kBindLT];
    frame.keys.right_trigger = down[kBindRT];
    MoveStick(down[kBindForward], down[kBindBackward], down[kBindLeft], down[kBindRight],
              down[kBindWalk], g_settings.walk_scale.Get(), frame.keys);
    // Held keys count as use too, so a pad touched mid-strafe does not take over.
    if (frame.keys.buttons || frame.keys.left_trigger || frame.keys.right_trigger ||
        frame.keys.move) {
      NoteKbmInput();
    }
    frame.inject = true;
    frame.dx = motion.dx;
    frame.dy = motion.dy;
  } else {
    g_wheel_up = {};
    g_wheel_down = {};
    g_title_start = {};
    g_title_start_down = false;
    g_front_end_back = {};
    g_front_end_back_down = false;
  }
  const bool pad_present = PadPresent();
  if (static_cast<int>(pad_present) != g_pad_present_logged) {
    g_pad_present_logged = pad_present;
    REXLOG_INFO("eatlead_kbm: {}",
                pad_present ? "a controller is connected" : "no controller connected");
  }
  {
    std::lock_guard lock(g_switch_mutex);
    g_switch.OnPadPresence(pad_present, NowMs());
    g_switch.Settle(NowMs());
    frame.kbm_active = usable && g_switch.IsKbm(mode);
  }
  g_kbm_active.store(frame.kbm_active, std::memory_order_relaxed);

  // Locked only in gameplay (the gameplay camera ran in the last half second); menus, the pause
  // screen and movies get a free pointer, and their mouse motion never reaches raw aim.
  const bool recent_gameplay = NowMs() - g_last_gameplay_ms < 500;
  const rex::PointerMode pointer = frame.kbm_active && recent_gameplay ? rex::PointerMode::kLocked
                                                                       : rex::PointerMode::kFree;
  if (pointer != g_pointer_mode) {
    g_pointer_mode = pointer;
    g_input->SetPointerMode(pointer);
    // Leaving mouse look the SDK shows the pointer; it hides again if a key or the pad was last.
    cursor::Reassert();
    REXLOG_INFO("eatlead_kbm: {} (pointer {})", frame.kbm_active ? "keyboard+mouse" : "pad",
                pointer == rex::PointerMode::kLocked ? "locked" : "free");
  }

  cursor::Tick();

  const u32 record_state = CameraState(base);
  FrameRecord record;
  if (g_settings.debug_log.Get() && record_state != 0) {
    record.ms = NowMs();
    record.state = record_state;
    record.dx = frame.dx;
    record.dy = frame.dy;
    record.heading_before = LoadF32(base, record_state + kCamHeading);
    record.pitch_before = LoadF32(base, record_state + kCamPitch);
    record.kbm = frame.kbm_active;
    record.locked = g_pointer_mode == rex::PointerMode::kLocked;
    record.zoom = ZoomHeld();
  }
  const bool gameplay = g_camera_gate.TakeFrame();
  if (gameplay) {
    g_last_gameplay_ms = NowMs();
  }
  // Debug: when the gate opens and shuts (a shut gate holding for half a second, so single quiet
  // frames do not spam the log).
  static bool s_logged_gameplay = false;
  const bool gameplay_now = NowMs() - g_last_gameplay_ms < 500;
  if (gameplay_now != s_logged_gameplay && g_settings.debug_log.Get()) {
    s_logged_gameplay = gameplay_now;
    REXLOG_INFO("eatlead_kbm: gameplay camera {}", gameplay_now ? "running: raw aim on"
                                                                : "stopped: raw aim off");
  }
  // The PC Settings menu owns the mouse while it is open.
  if (ShouldWriteCamera(frame.kbm_active, RawAim(), gameplay && !settings_menu::IsOpen())) {
    ApplyRawAim(base, frame);
  } else if (frame.kbm_active && RawAim() && (frame.dx != 0.0f || frame.dy != 0.0f) &&
             g_settings.debug_log.Get() && NowMs() - g_last_gate_log_ms >= 1000) {
    g_last_gate_log_ms = NowMs();
    REXLOG_INFO("eatlead_kbm: raw aim held: no gameplay camera this frame (motion {:.0f},{:.0f} "
                "dropped)", frame.dx, frame.dy);
  }
  if (record.ms != 0) {
    record.heading_after = LoadF32(base, record_state + kCamHeading);
    record.pitch_after = LoadF32(base, record_state + kCamPitch);
    RecordFrame(record);
  }
  if (g_marker_requests.exchange(0) > 0) {
    DumpHistory();
  }
  if (g_settings.debug_keys.Get() || g_settings.debug_auto_nudge.Get()) {
    DebugCamera(base);
  }
  if (g_settings.debug_log.Get()) {
    if (const u32 state = CameraState(base)) {
      const f32 heading = LoadF32(base, state + kCamHeading);
      if (g_have_last_heading && frame.kbm_active) {
        f64 turn = heading - g_last_heading;
        turn -= 360.0 * std::round(turn / 360.0);
        g_turn_deg += turn;
        g_turn_counts += frame.dx;
        g_pitch_deg += LoadF32(base, state + kCamPitch) - g_last_pitch;
        g_pitch_counts += frame.dy;
      }
      g_last_heading = heading;
      g_last_pitch = LoadF32(base, state + kCamPitch);
      g_have_last_heading = true;
    }
  }
  if (g_settings.debug_log.Get()) {
    LogDebug(base, frame);
  }
  {
    std::lock_guard lock(g_frame_mutex);
    g_frame = frame;
  }
  glyphs::Tick();
}

Frame CurrentFrame() {
  std::lock_guard lock(g_frame_mutex);
  return g_frame;
}

std::atomic<bool> g_zoom_held{false};
Gamepad g_previous_pad;  // polling thread
cursor::PadUse g_pad_use;  // polling thread

// The pad filter (eatlead_pad.h) for every XInputGetState: user 0 gets the keys merged in, and the
// real pad's use takes the game back from keyboard and mouse.
void PadFilter(uint32_t user, Gamepad& pad, bool& connected) {
  if (user < 4) {
    g_pad_polls[user].fetch_add(1, std::memory_order_relaxed);
  }
  if (user != 0 || !connected) {
    return;
  }
  if (IsPadInUse(g_previous_pad, pad)) {
    {
      std::lock_guard lock(g_switch_mutex);
      g_switch.OnPadInput(NowMs());
    }
  }
  // The pointer: only a change on the pad, so one that reads "in use" at rest can't keep hiding it.
  if (g_pad_use.Update(pad.buttons, pad.left_trigger, pad.right_trigger, pad.lx, pad.ly, pad.rx, pad.ry)) {
    cursor::NotePad();
  }
  g_previous_pad = pad;
  const Frame frame = CurrentFrame();
  if (!frame.inject) {
    g_zoom_held.store(pad.left_trigger > 30, std::memory_order_relaxed);
    return;
  }
  pad = MergePad(pad, frame.keys);
  g_zoom_held.store(pad.left_trigger > 30, std::memory_order_relaxed);
}

// LT (zoom) on the pad or its key, as the game last saw it.
bool ZoomHeld() {
  return g_zoom_held.load(std::memory_order_relaxed);
}

// Stick aim (Tier A): pad 0's right-stick elements from the mouse, as floats so slow mouse
// movement is not lost to the pad's 8-bit steps.
void ApplyStickAim(u8* base) {
  const Frame frame = CurrentFrame();
  if (!frame.kbm_active) {
    return;
  }
  // Raw aim turns the camera itself, so the right stick is held at rest: a pad lying on the desk
  // must not drift the view, and the game's stick curve, acceleration and stick-driven aim assist
  // then have nothing to work on.
  // Stick aim goes through the game's camera script, which applies the game's Invert Aim Pitch (ours
  // through the read override), so it is not inverted here as well.
  const Stick stick =
      RawAim() || settings_menu::IsOpen() ? Stick{}
               : MouseToStick(frame.dx, frame.dy, g_settings.sensitivity.Get(),
                              g_settings.stick_turn_rate.Get(), frame.ticks, false);
  if (!RawAim()) {
    LogAim("stick aim", frame.dy, stick.y, false);
  }
  auto element = [](u32 index) { return kElementTable + index * kElementSize; };
  auto raw = [](f32 v) { return static_cast<u8>(std::lround(128.0f + v * 127.0f)); };
  StoreF32(base, element(kElemRX), stick.x);
  StoreF32(base, element(kElemRY), stick.y);
  *GuestPtr(base, element(kElemRX) + 4) = raw(stick.x);
  *GuestPtr(base, element(kElemRY) + 4) = raw(stick.y);
  StoreF32(base, element(kElemRMagnitude),
           std::min(1.0f, std::sqrt(stick.x * stick.x + stick.y * stick.y)));
  StoreF32(base, element(kElemRAngle), StickAngle(stick.x, stick.y));
}

// Debug: every pad-0 button element the game sees go down or up, with how long it was held, so
// a key can be checked against the element it reaches (notes/kbm.md 2.1).
constexpr const char* kButtonElementNames[] = {
    "L3", "R3", "dpad_up", "dpad_down", "dpad_left", "dpad_right", "LB", "LT", "RB", "RT",
    "A",  "B",  "X",       "Y",         "-",         "-",          "START", "BACK"};
std::array<bool, 22> g_element_down{};
std::array<int64_t, 22> g_element_down_ms{};

void LogElementEdges(u8* base) {
  for (u32 index = 4; index < 22; ++index) {
    const u32 element = kElementTable + index * kElementSize;
    const bool down = LoadF32(base, element) > 0.5f;
    if (down != g_element_down[index]) {
      g_element_down[index] = down;
      const int64_t now = NowMs();
      REXLOG_INFO("eatlead_kbm: element {} ({}) {}{}", index, kButtonElementNames[index - 4],
                  down ? "down" : "up",
                  down ? "" : std::format(" after {} ms", now - g_element_down_ms[index]));
      g_element_down_ms[index] = now;
    }
  }
}

// ---------------------------------------------------------------------------------------------
// Script constants (gcValEntityConstant). Each read op names its constant; the name comes from
// the game's own debug printer, once per op, and is cached by op address.

enum class ConstantKind : u8 { kOther, kAimAssist };
std::mutex g_constant_mutex;
// Keyed by op address, and valid only while the op's first 0x48 bytes (vtable and the reference to
// its constant, which the name comes from) are unchanged, so an op freed and reused by a level load
// is classified again.
constexpr u32 kOpKeyBytes = 0x48;
struct ConstantEntry {
  std::array<u8, kOpKeyBytes> bytes;
  ConstantKind kind;
};
std::unordered_map<u32, ConstantEntry> g_constant_kinds;

std::array<u8, kOpKeyBytes> OpBytes(u8* base, u32 op) {
  std::array<u8, kOpKeyBytes> bytes;
  std::memcpy(bytes.data(), GuestPtr(base, op), bytes.size());
  return bytes;
}

std::string PrintOp(PPCContext& ctx, u8* base, u32 op) {
  // Call the op's ToString (0x822157F0) on the guest stack: buffer 1 KB below the caller's
  // frame, callee frames below that.
  const PPCContext saved = ctx;
  const u32 sp = ctx.r1.u32;
  const u32 buffer = (sp - 0x500) & ~0xFu;
  constexpr u32 kBufferSize = 0x300;
  std::memset(GuestPtr(base, buffer), 0, kBufferSize);
  ctx.r1.u32 = sp - 0xA00;
  ctx.r3.u32 = op;
  ctx.r4.u32 = buffer;
  sub_822157F0(ctx, base);
  const char* text = reinterpret_cast<const char*>(GuestPtr(base, buffer));
  std::string name(text, strnlen(text, kBufferSize - 1));
  ctx = saved;
  return name;
}

ConstantKind ClassifyConstant(PPCContext& ctx, u8* base, u32 op) {
  {
    std::lock_guard lock(g_constant_mutex);
    if (const auto it = g_constant_kinds.find(op);
        it != g_constant_kinds.end() && it->second.bytes == OpBytes(base, op)) {
      return it->second.kind;
    }
  }
  const std::string name = PrintOp(ctx, base, op);
  const ConstantKind kind = IsAimAssistConstant(name) ? ConstantKind::kAimAssist
                                                      : ConstantKind::kOther;
  if (g_settings.debug_log.Get() || kind == ConstantKind::kAimAssist) {
    REXLOG_INFO("eatlead_kbm: constant op {:08X} '{}'{}", op, name,
                kind == ConstantKind::kAimAssist ? " (aim assist)" : "");
  }
  std::lock_guard lock(g_constant_mutex);
  g_constant_kinds.insert_or_assign(op, ConstantEntry{OpBytes(base, op), kind});
  return kind;
}

}  // namespace

KbmSettings& Settings() {
  return g_settings;
}

// ---------------------------------------------------------------------------------------------
// What the prompts show. Any thread: the binding set and the settings are thread safe.

bool PromptsWantKbm() {
  std::lock_guard lock(g_switch_mutex);
  g_switch.Settle(NowMs());
  return g_switch.IsKbm(CurrentMode());
}

namespace {

// The keys of a binding, first to last, plus a bare Shift / Ctrl / Alt pointed at it.
std::vector<rex::InputSource> SourcesOf(size_t binding) {
  std::vector<rex::InputSource> sources;
  if (g_bindings) {
    sources = g_bindings->GetSources(binding);
  }
  const std::pair<rex::VirtualKey, std::string> modifiers[] = {
      {rex::VirtualKey::kShift, g_settings.shift.Get()},
      {rex::VirtualKey::kControl, g_settings.ctrl.Get()},
      {rex::VirtualKey::kMenu, g_settings.alt.Get()},
  };
  for (const auto& [key, name] : modifiers) {
    if (name == kBindingConfigs[binding].name) {
      rex::InputSource source;
      source.type = rex::InputSourceType::kKey;
      source.code = static_cast<u16>(key);
      sources.push_back(source);
    }
  }
  return sources;
}

std::string SourceLabel(const rex::InputSource& source) {
  if (source.type == rex::InputSourceType::kMouseWheel) {
    return source.sign > 0 ? "WHEEL UP" : "WHEEL DOWN";
  }
  const auto key = static_cast<rex::VirtualKey>(source.code);
  switch (key) {
    case rex::VirtualKey::kLButton:
      return "LEFT CLICK";
    case rex::VirtualKey::kRButton:
      return "RIGHT CLICK";
    case rex::VirtualKey::kMButton:
      return "MIDDLE CLICK";
    default:
      break;
  }
  std::string label;
  if (rex::HasFlags(source.modifiers, rex::KeyModifiers::kShift)) label += "SHIFT+";
  if (rex::HasFlags(source.modifiers, rex::KeyModifiers::kCtrl)) label += "CTRL+";
  if (rex::HasFlags(source.modifiers, rex::KeyModifiers::kAlt)) label += "ALT+";
  return label + glyphs::KeyLabel(rex::VirtualKeyToString(key));
}

// One sprite's glyph from the first keyboard or mouse input of a binding.
glyphs::Glyph GlyphOf(size_t binding) {
  using Kind = glyphs::Glyph::Kind;
  for (const rex::InputSource& source : SourcesOf(binding)) {
    if (source.type == rex::InputSourceType::kMouseWheel) {
      return {Kind::kWheel, {}, 0, source.sign > 0 ? 1 : -1};
    }
    if (source.type != rex::InputSourceType::kKey) {
      continue;
    }
    switch (static_cast<rex::VirtualKey>(source.code)) {
      case rex::VirtualKey::kLButton:
        return {Kind::kMouse, {}, 0};
      case rex::VirtualKey::kRButton:
        return {Kind::kMouse, {}, 1};
      case rex::VirtualKey::kMButton:
        return {Kind::kMouse, {}, 2};
      default:
        return {Kind::kKey, {SourceLabel(source), "", "", ""}};
    }
  }
  return {};
}

std::string FirstLabel(size_t binding) {
  const glyphs::Glyph glyph = GlyphOf(binding);
  return glyph.kind == glyphs::Glyph::Kind::kKey ? glyph.labels[0] : std::string();
}

}  // namespace

glyphs::GlyphSet CurrentGlyphSet() {
  using glyphs::Sprite;
  using Kind = glyphs::Glyph::Kind;
  glyphs::GlyphSet set{};
  auto put = [&](Sprite sprite, glyphs::Glyph glyph) { set[static_cast<size_t>(sprite)] = glyph; };
  put(Sprite::kA, GlyphOf(kBindA));
  put(Sprite::kB, GlyphOf(kBindB));
  put(Sprite::kX, GlyphOf(kBindX));
  put(Sprite::kY, GlyphOf(kBindY));
  put(Sprite::kBack, GlyphOf(kBindBack));
  put(Sprite::kStart, GlyphOf(kBindStart));
  put(Sprite::kLB, GlyphOf(kBindLB));
  put(Sprite::kRB, GlyphOf(kBindRB));
  put(Sprite::kLT, GlyphOf(kBindLT));
  put(Sprite::kRT, GlyphOf(kBindRT));
  put(Sprite::kL3, GlyphOf(kBindL3));
  put(Sprite::kR3, GlyphOf(kBindR3));
  put(Sprite::kDpadUp, GlyphOf(kBindDpadUp));
  put(Sprite::kDpadDown, GlyphOf(kBindDpadDown));
  put(Sprite::kDpadLeft, GlyphOf(kBindDpadLeft));
  put(Sprite::kDpadRight, GlyphOf(kBindDpadRight));
  const std::string left = FirstLabel(kBindDpadLeft), right = FirstLabel(kBindDpadRight);
  if (!left.empty() && !right.empty()) {
    put(Sprite::kDpadLeftRight, {Kind::kTwoKeys, {left, right, "", ""}});
  }
  const std::string up = FirstLabel(kBindDpadUp), down = FirstLabel(kBindDpadDown);
  if (!up.empty() && !down.empty()) {
    put(Sprite::kDpadUpDown, {Kind::kTwoKeys, {up, down, "", ""}});
  }
  const std::string fwd = FirstLabel(kBindForward), back = FirstLabel(kBindBackward),
                    lft = FirstLabel(kBindLeft), rgt = FirstLabel(kBindRight);
  if (!fwd.empty() && !back.empty() && !lft.empty() && !rgt.empty()) {
    put(Sprite::kLStick, {Kind::kMoveKeys, {fwd, lft, back, rgt}});
  }
  put(Sprite::kRStick, {Kind::kMouseMove});
  return set;
}

std::vector<std::pair<std::string, std::string>> ControlsList() {
  // The rows of the game's Controller Layout screen, with what the player has bound to each.
  auto keys = [](std::initializer_list<size_t> bindings) {
    std::string text;
    for (size_t binding : bindings) {
      for (const rex::InputSource& source : SourcesOf(binding)) {
        if (source.type == rex::InputSourceType::kKey ||
            source.type == rex::InputSourceType::kMouseWheel) {
          text += (text.empty() ? "" : ", ") + SourceLabel(source);
        }
      }
    }
    return text.empty() ? std::string("-") : text;
  };
  const std::string move = FirstLabel(kBindForward) + " " + FirstLabel(kBindLeft) + " " +
                           FirstLabel(kBindBackward) + " " + FirstLabel(kBindRight);
  return {
      {"Move", move},
      {"Walk (hold)", keys({kBindWalk})},
      {"Sprint", keys({kBindLB})},
      {"Aim / camera", "MOUSE"},
      {"Fire", keys({kBindRT})},
      {"Zoom (hold)", keys({kBindLT})},
      {"Reload", keys({kBindRB})},
      {"Enter / exit cover, move around cover", keys({kBindA})},
      {"Change cover, vault over cover", keys({kBindB})},
      {"Point to cover", keys({kBindY})},
      {"Interact, pick up guns, melee", keys({kBindX})},
      {"Crouch in cover", keys({kBindL3})},
      {"Camera side", keys({kBindR3})},
      {"Cycle weapon", keys({kBindDpadLeft, kBindDpadRight})},
      {"Fire / ice upgrade", keys({kBindDpadUp, kBindDpadDown})},
      {"Pause", keys({kBindStart})},
  };
}

void Shutdown() {
  delete std::exchange(g_listener_guard, nullptr);
  if (g_bindings) {
    g_bindings->Unregister();
    delete std::exchange(g_bindings, nullptr);
  }
  g_input = nullptr;
}

void OnTitleLaunch(rex::kernel::TitleRuntime& title) {
  g_view.emplace(title.GetGuestMemory().GetView());
}

rex::Result<void> Init(rex::hid::IInputSystem& input, rex::ui::IUISystem& ui) {
  g_input = &input;
  g_ui = &ui;
  if (input.GetSettings().mnk_mode.Get() || input.GetSettings().mnk_mouse.Get()) {
    REXLOG_WARN(
        "eatlead_kbm: hid.mnk_mode / hid.mnk_mouse are on, so the SDK also feeds the keyboard and "
        "mouse to the pad. Turn them off; eatlead_kbm handles keyboard and mouse itself.");
  }
  pad::AddFilter(PadFilter);
  g_bindings = input.CreateBindingSet(kBindingConfigs, "eatlead_keys").release();
  REX_TRY_VOID(g_bindings->Register(REX_SETTINGS()));
  g_listener_guard = new rex::ScopeGuard(ui.AddEventListener(g_listener));
  REXLOG_INFO("eatlead_kbm: mode {}, aim {}, {} bindings", g_settings.mode.Get(),
              g_settings.aim.Get(), g_bindings->GetCount());
  return {};
}

}  // namespace eatlead::kbm

using namespace eatlead::kbm;

// InputTick(ticks, enable, r5), once per game frame before the pads are polled: sample the mouse
// and keys for this frame.
REX_HOOK_RAW(sub_821116B0) {
  BuildFrame(base, ctx.r3.u32);
  __imp__sub_821116B0(ctx, base);
}

// InputUpdate(ticks, enable, r5): after the elements are built, the mouse takes the right stick.
REX_HOOK_RAW(sub_820EEE20) {
  const bool enabled = (ctx.r4.u32 & 0xFF) != 0;
  __imp__sub_820EEE20(ctx, base);
  if (enabled) {
    ApplyStickAim(base);
    if (g_settings.debug_log.Get()) {
      LogElementEdges(base);
    }
  }
}

// gcValEntityConstant::GetFloat: aim-assist constants read 0 while the mouse aims.
REX_HOOK_RAW(sub_8224CC00) {
  const bool suppress =
      SuppressAimAssist(g_kbm_active.load(std::memory_order_relaxed), g_settings.aim_assist.Get());
  if (!suppress && !g_settings.debug_log.Get()) {
    __imp__sub_8224CC00(ctx, base);
    return;
  }
  const ConstantKind kind = ClassifyConstant(ctx, base, ctx.r3.u32);
  if (suppress && kind == ConstantKind::kAimAssist) {
    ctx.f1.f64 = 0.0;
    g_assist_zeroed.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  __imp__sub_8224CC00(ctx, base);
}

// gcValCameraVariable get / set: counted for the camera investigation (debug_log only).
REX_HOOK_RAW(sub_822597E0) {
  const u32 var = Load32(base, ctx.r3.u32 + kCameraVarEnum);
  // The camera source at this+8 (type at +8 of it): 0 and 1 are the main camera (0x822505B8).
  if (var == kCamVarHeading && Load32(base, ctx.r3.u32 + 8 + 8) <= 1) {
    g_camera_gate.OnHeadingRead();
  }
  __imp__sub_822597E0(ctx, base);
  if (g_settings.debug_log.Get() && var < g_camera_vars.size()) {
    g_camera_vars[var].gets.fetch_add(1, std::memory_order_relaxed);
    g_camera_vars[var].last_get.store(static_cast<f32>(ctx.f1.f64), std::memory_order_relaxed);
  }
}

REX_HOOK_RAW(sub_822599C8) {
  const u32 var = Load32(base, ctx.r3.u32 + kCameraVarEnum);
  const f64 value = ctx.f1.f64;
  __imp__sub_822599C8(ctx, base);
  if (g_settings.debug_log.Get() && var < g_camera_vars.size()) {
    g_camera_vars[var].sets.fetch_add(1, std::memory_order_relaxed);
    g_camera_vars[var].last_set.store(static_cast<f32>(value), std::memory_order_relaxed);
  }
}

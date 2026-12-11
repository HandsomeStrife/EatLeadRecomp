// eatlead launcher - the "Optimising shaders" screen over a held title launch

#include "precompile_screen.h"

#include <atomic>
#include <chrono>
#include <format>
#include <optional>
#include <string>
#include <thread>

#include <imgui.h>

#include <rex/app/title_app.h>
#include <rex/gpu/graphics_system.h>
#include <rex/hid/input_system.h>
#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>

#include "core/precompile_model.h"
#include "eatlead_cursor.h"
#include "eatlead_cursor_logic.h"
#include "latched_dialog.h"
#include "launcher_settings.h"

namespace eatlead::launcher {

namespace {

using Clock = std::chrono::steady_clock;

double MsSince(Clock::time_point start) {
  return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

PrecompileProgress ToModel(const rex::gpu::PipelinePrecompileProgress& p) {
  using SdkPhase = rex::gpu::PipelinePrecompileProgress::Phase;
  PrecompileProgress out;
  switch (p.phase) {
    case SdkPhase::kNotStarted: out.phase = PrecompileProgress::Phase::kNotStarted; break;
    case SdkPhase::kTranslating: out.phase = PrecompileProgress::Phase::kTranslating; break;
    case SdkPhase::kCreating: out.phase = PrecompileProgress::Phase::kCreating; break;
    case SdkPhase::kDone: out.phase = PrecompileProgress::Phase::kDone; break;
  }
  out.total = p.pipelines_total;
  out.done = p.pipelines_done;
  out.failed = p.pipelines_failed;
  out.elapsed_ms = p.elapsed_ms;
  out.held = p.title_held;
  return out;
}

std::string SettingText(std::string_view name) {
  auto found = REX_SETTINGS().Find(name);
  return found ? (*found)->GetText() : std::string();
}

std::string NowUtc() {
  return std::format("{:%Y-%m-%dT%H:%M:%SZ}",
                     std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
}

// Starts a held title now. The screen's Skip and the pad watcher both land here; the first wins.
void Skip(rex::gpu::IGraphicsSystem& gpu, std::atomic<bool>& skipped,
          const PrecompileProgress& progress, const char* source) {
  if (skipped.exchange(true)) return;
  REXLOG_INFO("precompile: skipped by the {} at {} of {} after {:.0f} ms", source, progress.done,
              progress.total, progress.elapsed_ms);
  gpu.ReleaseTitleHold();
}

// The cold/warm decision, made by the watcher once the SDK reports the storage kind (a moment after
// LaunchTitle) and read by the dialog every frame.
constexpr int kReasonUnknown = -1;

class PrecompileDialog final : public LatchedDialog {
 public:
  PrecompileDialog(rex::gpu::IGraphicsSystem& gpu, const std::atomic<int>& reason,
                   std::atomic<bool>& visible, Clock::time_point start, double debug_hold_ms)
      : gpu_(gpu), reason_(reason), shared_visible_(visible), start_(start),
        debug_hold_ms_(debug_hold_ms) {}

  // Never exclusive: the title is held while the screen shows, so there is no title input to
  // block, and a dialog that blocks input and closes while the title polls a pad deadlocks the SDK
  // (InputSystem::GetState waits on the UI thread with the input lock held; the UI thread's
  // ReleaseUIBlock waits for that lock). LatchedDialog asks for it; the wizard runs untitled.
  bool WantsExclusiveInput() const override { return false; }

  bool Draw(ImGuiIO& io) override {
    const PrecompileProgress progress = ToModel(gpu_.GetPipelinePrecompileProgress());
    seen_held_ = seen_held_ || progress.held;
    // Until the decision is made, the launch counts as warm: the screen waits for the 0.5 s rule.
    const int reason_value = reason_.load(std::memory_order_acquire);
    const ColdReason reason =
        reason_value == kReasonUnknown ? ColdReason::kWarm : static_cast<ColdReason>(reason_value);
    const ScreenView view = ApplyDebugScreenHold(
        EvaluateScreen(progress, reason != ColdReason::kWarm, MsSince(start_), seen_held_),
        MsSince(start_), debug_hold_ms_);
    if (view.closed || skipped_.load()) {
      shared_visible_ = false;
      return false;
    }
    shared_visible_ = view.visible;
    if (!view.visible) return true;
    if (!shown_logged_) {
      shown_logged_ = true;
      REXLOG_INFO("precompile: screen shown ({})",
                  reason != ColdReason::kWarm ? ColdReasonText(reason) : "creation is slow");
    }

    BeginLatchedFrame(io);
    BeginPanel(io, "##precompile");
    Heading("Optimising shaders for your graphics card");
    Wrapped(reason != ColdReason::kWarm ? ColdReasonText(reason)
                                        : "This is taking longer than usual.");
    Wrapped("Your graphics driver is preparing the game's shaders, so nothing pops in while you "
            "play. It only takes this long the first time, and after an update or a driver change.");
    ImGui::Spacing();
    ImGui::SetWindowFontScale(1.4f * UiScale());
    if (view.show_bar) {
      ImGui::ProgressBar(view.fraction, ImVec2(-1, 40 * UiScale()),
                         std::format("{:.0f}%", view.fraction * 100.0f).c_str());
    } else {
      ImGui::ProgressBar(-1.0f * static_cast<float>(ImGui::GetTime()), ImVec2(-1, 40 * UiScale()),
                         "Preparing...");
    }
    ImGui::SetWindowFontScale(BaseFontScale());
    if (view.show_bar) {
      ImGui::TextDisabled("%s%s%s", view.count.c_str(), view.time_left.empty() ? "" : "  ·  ",
                          view.time_left.c_str());
    }
    ImGui::Spacing();
    const bool button = Button("Skip (some objects may appear late)");
    ImGui::SetItemDefaultFocus();
    const bool key = EnterThisFrame() || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                     ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false);
    if (button || key) {
      Skip(gpu_, skipped_, progress, button ? "button" : "keyboard");
    }
    EndPanel();
    return true;
  }

 public:
  std::atomic<bool>& skipped() { return skipped_; }

 private:
  rex::gpu::IGraphicsSystem& gpu_;
  const std::atomic<int>& reason_;
  std::atomic<bool>& shared_visible_;
  const Clock::time_point start_;
  const double debug_hold_ms_;
  bool seen_held_ = false;
  bool shown_logged_ = false;
  std::atomic<bool> skipped_{false};
};

}  // namespace

struct PrecompileRuntime::State {
  std::atomic<int> reason{kReasonUnknown};
  std::atomic<bool> visible{false};
  std::optional<PrecompileDialog> dialog;
  rex::ScopeGuard listening;
  rex::ScopeGuard shown;
  std::jthread watcher;
};

PrecompileRuntime::PrecompileRuntime(rex::app::TitleApp& app) : state_(std::make_unique<State>()) {
  const Clock::time_point start = Clock::now();
  rex::gpu::IGraphicsSystem& gpu = app.GetGraphics();
  const fs::path cache_root = REX_PATHS().cache_root.Get();
  if (!gpu.HasDriver() || cache_root.empty() || SettingText("gpu.xenos.store_shaders") == "false") {
    REXLOG_INFO("precompile: no pipeline storage for this launch, nothing to show");
    return;
  }
  const fs::path shaders = cache_root / "shaders";
  const fs::path warm_file = shaders / "warm.toml";

  // Everything but the storage kind is known now; the SDK reports that once the list starts loading.
  const rex::gpu::HostGpuInfo host = gpu.GetHostGpuInfo();
  WarmStamp now;
  now.adapter = host.adapter_name;
  now.vendor_id = host.vendor_id;
  now.device_id = host.device_id;
  now.driver_version = host.driver_version;
  now.resolution_scale = std::format("{}x{}", gpu.GetSettings().resolution_scale_x.Get(),
                                     gpu.GetSettings().resolution_scale_y.Get());
  now.native_2x_msaa = SettingText("gpu.xenos.native_2x_msaa") != "false";
  now.exe_version = EATLEAD_VERSION;
  const PreparedSummary prepared = LoadPreparedSummary(shaders / "prepared.toml");
  now.list_hash = prepared.list_hash;

  std::optional<WarmStamp> warm;
  std::error_code ec;
  if (fs::exists(warm_file, ec)) {
    if (auto loaded = WarmStamp::Load(warm_file)) {
      warm = std::move(*loaded);
    } else {
      REXLOG_WARN("precompile: {}", loaded.error());
    }
  }

  const double debug_hold_ms = GetPrecompileDebugSettings().precompile_screen_hold_ms.Get();
  state_->dialog.emplace(gpu, state_->reason, state_->visible, start, debug_hold_ms);
  rex::ui::IUISystem& ui = app.GetUI();
  state_->listening = ui.AddEventListener(*state_->dialog);
  state_->shown = ui.AddDialog(*state_->dialog);

  // Off the UI thread: it decides cold or warm as soon as the storage kind is known, releases a
  // stuck hold even if nothing draws, and writes warm.toml when creation finishes, which after
  // Skip is during play.
  // Pads reach Skip only through here: the SDK doesn't feed them to ImGui. The input system is read
  // on this thread, never the UI thread, because a pad read may wait for the UI thread.
  rex::hid::IInputSystem& input = app.GetInput();
  state_->watcher = std::jthread([&gpu, &input, &reason = state_->reason,
                                  &visible = state_->visible,
                                  &skipped = state_->dialog->skipped(), start, now, warm,
                                  warm_file, usable = prepared.pipelines_usable,
                                  skip_after_ms = GetPrecompileDebugSettings()
                                                      .precompile_skip_after_ms.Get()](
                                     std::stop_token stop) mutable {
    bool released_stuck = false;
    bool debug_skipped = false;
    bool done = false;
    PadSkipDetector pad;
    eatlead::cursor::PadUse pad_use;  // the pointer: a newly pressed button
    while (!stop.stop_requested()) {
      const PrecompileProgress progress = ToModel(gpu.GetPipelinePrecompileProgress());
      if (reason.load(std::memory_order_relaxed) == kReasonUnknown) {
        const rex::gpu::ShaderStorageInfo storage = gpu.GetShaderStorageInfo();
        if (!storage.pipeline_storage_kind.empty()) {
          now.render_path = storage.pipeline_storage_kind;
          const ColdReason decided = CompareWarm(warm, now);
          reason.store(static_cast<int>(decided), std::memory_order_release);
          REXLOG_INFO("precompile: {} on {} (driver {}), {}, scale {}; storage version {:08X}, "
                      "{} bytes a record, shaders {:08X}",
                      decided == ColdReason::kWarm ? "warm" : ColdReasonText(decided),
                      now.adapter, now.driver_version.empty() ? "unknown" : now.driver_version,
                      now.render_path, now.resolution_scale, storage.pipeline_version,
                      storage.pipeline_record_size, storage.shader_version);
        } else if (!progress.held && progress.phase == PrecompileProgress::Phase::kNotStarted &&
                   MsSince(start) >= kHoldStartGraceMs) {
          REXLOG_INFO("precompile: the SDK opened no pipeline storage, nothing to show");
          return;
        }
      }
      if (skip_after_ms > 0 && !debug_skipped && progress.held && MsSince(start) >= skip_after_ms) {
        debug_skipped = true;
        Skip(gpu, skipped, progress, "debug timer");
      }
      const bool screen = visible.load();
      uint16_t buttons = 0;
      if (screen && !skipped.load()) {
        for (u32 user = 0; user < 4; ++user) {
          if (auto reading = input.GetState(user)) buttons |= reading->state.buttons;
        }
      }
      if (pad_use.Update(buttons, 0, 0, 0, 0, 0, 0)) eatlead::cursor::NotePad();
      if (pad.Update(screen, buttons)) {
        // The A that skipped is still down; a UI block's end consumes held buttons, so the title
        // doesn't start with it pressed.
        input.AcquireUIBlock();
        Skip(gpu, skipped, progress, "pad");
        input.ReleaseUIBlock();
      }
      if (!released_stuck && HoldLooksStuck(progress, MsSince(start))) {
        released_stuck = true;
        REXLOG_ERROR("precompile: the title was held but pipeline creation never started; "
                     "starting it");
        gpu.ReleaseTitleHold();
      }
      if (!done && progress.phase == PrecompileProgress::Phase::kDone) {
        done = true;
        REXLOG_INFO("precompile: {} pipelines created in {:.0f} ms, {} failed", progress.total,
                    progress.elapsed_ms, progress.failed);
        if (progress.failed > 0) {
          REXLOG_WARN("precompile: {} pipelines failed in the driver; their draws are skipped",
                      progress.failed);
        }
        if (now.render_path.empty()) {
          REXLOG_WARN("precompile: creation ended before the storage kind was known; no warm stamp");
        } else if (ShouldWriteWarm(progress, usable)) {
          now.pipelines = progress.total;
          now.failed = progress.failed;
          now.compile_ms = static_cast<uint32_t>(progress.elapsed_ms);
          now.at = NowUtc();
          if (auto saved = now.Save(warm_file); !saved) {
            REXLOG_WARN("precompile: can't write {}: {}", PathToUtf8(warm_file), saved.error());
          }
        } else {
          REXLOG_WARN("precompile: no stored pipeline was usable although {} were prepared; "
                      "the next start is treated as cold again",
                      usable);
        }
      }
      // Done, and no screen left to read pads for.
      if (done && !visible.load()) return;
      std::this_thread::sleep_for(std::chrono::milliseconds(
          reason.load(std::memory_order_relaxed) == kReasonUnknown ? 10 : (screen ? 30 : 100)));
    }
  });
}

void PrecompileRuntime::RequestStop() {
  if (state_->watcher.joinable()) state_->watcher.request_stop();
}

PrecompileRuntime::~PrecompileRuntime() {
  state_->watcher = {};
  state_->shown = {};
  state_->listening = {};
}

}  // namespace eatlead::launcher

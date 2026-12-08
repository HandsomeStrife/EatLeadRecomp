// eatlead launcher - the "Optimising shaders" screen's decisions, without the SDK or a UI
//
// notes/precompile-interface.md: at launch the SDK creates the stored pipeline list while
// gpu.xenos.precompile_hold_title keeps the title waiting. This decides whether the driver's
// compile is probably cold (warm.toml against now), whether the screen shows, what it says, when
// a stuck hold is released, and when warm.toml is written. Everything here is testable headless;
// ui/precompile_screen.cpp feeds it the SDK's progress.

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <string>

#include "file_io.h"

namespace eatlead::launcher {

/** The SDK's rex::gpu::PipelinePrecompileProgress, copied field for field. */
struct PrecompileProgress {
  enum class Phase { kNotStarted, kTranslating, kCreating, kDone };
  Phase phase = Phase::kNotStarted;
  uint32_t total = 0;
  uint32_t done = 0;
  uint32_t failed = 0;
  double elapsed_ms = 0.0;
  bool held = false;
};

/**
 * What the driver compiled last time, or what the launch has now. warm.toml in
 * <cache_root>/shaders holds the last one; only the runtime writes it.
 */
struct WarmStamp {
  std::string adapter;
  uint32_t vendor_id = 0;
  uint32_t device_id = 0;
  std::string driver_version;
  std::string render_path;       ///< The SDK's storage kind, such as rtv.d3d12.
  std::string resolution_scale;  ///< "2x2".
  bool native_2x_msaa = true;
  std::string exe_version;
  std::string list_hash;  ///< From prepared.toml, empty when preparation never ran.
  uint32_t pipelines = 0;
  uint32_t failed = 0;
  uint32_t compile_ms = 0;
  std::string at;

  static std::expected<WarmStamp, std::string> Load(const fs::path& file);
  std::expected<void, std::string> Save(const fs::path& file) const;
};

/** What the runtime reads from prepared.toml, written by cache preparation (the wizard side). */
struct PreparedSummary {
  std::string list_hash;          ///< Empty when preparation never ran.
  uint32_t pipelines_usable = 0;  ///< Stored pipelines whose shaders are all in the .xsh; 0 if unknown.
};
PreparedSummary LoadPreparedSummary(const fs::path& file);

enum class ColdReason {
  kWarm,             ///< Everything matches: show nothing unless creation is slow.
  kFirstLaunch,      ///< No usable warm.toml.
  kGameUpdated,      ///< Exe version or shipped list changed: new translation, new pipelines.
  kNewGraphicsCard,  ///< Vendor or device changed.
  kDriverUpdated,    ///< Driver version changed.
  kSettingsChanged,  ///< Render path, resolution scale or MSAA changed.
};

/** First mismatch wins, in the order of ColdReason. */
ColdReason CompareWarm(const std::optional<WarmStamp>& warm, const WarmStamp& now);
/** The screen's reason line; empty for kWarm. */
const char* ColdReasonText(ColdReason reason);

/** After this long the screen shows even on a warm cache: the driver's cache was wiped. */
constexpr double kSlowCreationMs = 500.0;
/** A hold still at kNotStarted after this long is released: nothing will ever finish it. */
constexpr double kStuckNotStartedMs = 5000.0;
/**
 * The SDK reports title_held only once its launch-gate thread waits, a moment after LaunchTitle.
 * Until a hold has been seen, "not held" means "not yet" for this long, then "no hold at all".
 */
constexpr double kHoldStartGraceMs = 2000.0;
/** No time-left estimate before this many pipelines are done. */
constexpr uint32_t kEtaMinDone = 20;

struct ScreenView {
  bool visible = false;  ///< Draw the screen this frame.
  bool closed = false;   ///< The hold is over (done, skipped or timed out): close for good.
  bool show_bar = false; ///< False while the SDK is still starting ("Preparing...").
  float fraction = 0.0f;
  std::string count;     ///< "1234 of 3613".
  std::string time_left; ///< "About 40 s left", empty while unknown.
};

/**
 * @param since_launch_ms Time since LaunchTitle returned, measured by the caller.
 * @param seen_held True once any earlier progress had held set (the caller remembers it).
 */
ScreenView EvaluateScreen(const PrecompileProgress& progress, bool cold, double since_launch_ms,
                          bool seen_held);

/**
 * Test hook (eatlead_debug.precompile_screen_hold_ms): keeps the screen drawn until hold_ms after
 * launch, whatever the SDK's hold does, so input can be checked on a fast machine. 0 changes nothing.
 */
ScreenView ApplyDebugScreenHold(ScreenView view, double since_launch_ms, double hold_ms);

/** The pad's A button (XINPUT_GAMEPAD_A, rex::hid::kPadA). */
constexpr uint16_t kPadButtonA = 0x1000;

/**
 * Pad Skip: the SDK doesn't feed pads to ImGui, so the watcher reads them through the input system
 * and asks this whether that is a Skip. Only a fresh A press while the screen shows counts: an A
 * already down when the screen appears (the press that left the install wizard, say) has to be
 * released first, and one press skips once.
 */
class PadSkipDetector {
 public:
  /**
   * @param screen_visible Whether the screen is drawn now.
   * @param buttons The buttons of every pad, ORed.
   * @return True for the poll that sees the press.
   */
  bool Update(bool screen_visible, uint16_t buttons);

 private:
  bool armed_ = false;
};

/** "About 40 s left" or "About 3 min left", rounded up to 5 s; empty below kEtaMinDone. */
std::string FormatTimeLeft(const PrecompileProgress& progress);

/** True when the title is held but the SDK never started the list: release it. */
bool HoldLooksStuck(const PrecompileProgress& progress, double since_launch_ms);

/**
 * True when this progress should become the new warm.toml: creation reached kDone, and either
 * something was compiled or there was nothing to compile. Total 0 while preparation says pipelines
 * were usable means the SDK couldn't use the storage, which proves nothing about the driver's
 * cache (notes/precompile-interface.md, W7).
 */
bool ShouldWriteWarm(const PrecompileProgress& progress, uint32_t prepared_usable);

}  // namespace eatlead::launcher

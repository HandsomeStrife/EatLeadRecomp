// eatlead launcher - the "Optimising shaders" screen's decisions

#include "precompile_model.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <sstream>

#define TOML_EXCEPTIONS 0
#include "toml.hpp"

namespace eatlead::launcher {

namespace {

constexpr int64_t kWarmVersion = 1;

}  // namespace

std::expected<WarmStamp, std::string> WarmStamp::Load(const fs::path& file) {
  auto text = ReadTextFile(file, 1 << 20);
  if (!text) return std::unexpected(text.error());
  toml::parse_result parsed = toml::parse(*text);
  if (!parsed) {
    return std::unexpected(std::format("{} is damaged: {}", PathToUtf8(file),
                                       parsed.error().description()));
  }
  const auto warm = parsed.table()["warm"];
  if (warm["version"].value_or(int64_t{0}) != kWarmVersion) {
    return std::unexpected(std::format("{} has an unknown version", PathToUtf8(file)));
  }
  WarmStamp stamp;
  stamp.adapter = warm["adapter"].value_or(std::string());
  stamp.vendor_id = static_cast<uint32_t>(warm["vendor_id"].value_or(int64_t{0}));
  stamp.device_id = static_cast<uint32_t>(warm["device_id"].value_or(int64_t{0}));
  stamp.driver_version = warm["driver_version"].value_or(std::string());
  stamp.render_path = warm["render_path"].value_or(std::string());
  stamp.resolution_scale = warm["resolution_scale"].value_or(std::string());
  stamp.native_2x_msaa = warm["native_2x_msaa"].value_or(true);
  stamp.exe_version = warm["exe_version"].value_or(std::string());
  stamp.list_hash = warm["list_hash"].value_or(std::string());
  stamp.pipelines = static_cast<uint32_t>(warm["pipelines"].value_or(int64_t{0}));
  stamp.failed = static_cast<uint32_t>(warm["failed"].value_or(int64_t{0}));
  stamp.compile_ms = static_cast<uint32_t>(warm["compile_ms"].value_or(int64_t{0}));
  stamp.at = warm["at"].value_or(std::string());
  return stamp;
}

std::expected<void, std::string> WarmStamp::Save(const fs::path& file) const {
  toml::table warm{
      {"version", kWarmVersion},
      {"adapter", adapter},
      {"vendor_id", static_cast<int64_t>(vendor_id)},
      {"device_id", static_cast<int64_t>(device_id)},
      {"driver_version", driver_version},
      {"render_path", render_path},
      {"resolution_scale", resolution_scale},
      {"native_2x_msaa", native_2x_msaa},
      {"exe_version", exe_version},
      {"list_hash", list_hash},
      {"pipelines", static_cast<int64_t>(pipelines)},
      {"failed", static_cast<int64_t>(failed)},
      {"compile_ms", static_cast<int64_t>(compile_ms)},
      {"at", at},
  };
  toml::table root{{"warm", warm}};
  std::ostringstream out;
  out << "# What the graphics driver compiled at the last launch. Delete it to see the\n"
      << "# \"Optimising shaders\" screen again.\n"
      << root << "\n";
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  return WriteFileAtomic(file, out.str());
}

PreparedSummary LoadPreparedSummary(const fs::path& file) {
  auto text = ReadTextFile(file, 1 << 20);
  if (!text) return {};
  toml::parse_result parsed = toml::parse(*text);
  if (!parsed) return {};
  const auto prepared = parsed.table()["prepared"];
  PreparedSummary summary;
  summary.list_hash = prepared["list_hash"].value_or(std::string());
  summary.pipelines_usable =
      static_cast<uint32_t>(std::max<int64_t>(0, prepared["pipelines_usable"].value_or(int64_t{0})));
  return summary;
}

ColdReason CompareWarm(const std::optional<WarmStamp>& warm, const WarmStamp& now) {
  if (!warm) return ColdReason::kFirstLaunch;
  if (warm->exe_version != now.exe_version || warm->list_hash != now.list_hash) {
    return ColdReason::kGameUpdated;
  }
  if (warm->vendor_id != now.vendor_id || warm->device_id != now.device_id) {
    return ColdReason::kNewGraphicsCard;
  }
  if (warm->driver_version != now.driver_version) return ColdReason::kDriverUpdated;
  if (warm->render_path != now.render_path || warm->resolution_scale != now.resolution_scale ||
      warm->native_2x_msaa != now.native_2x_msaa) {
    return ColdReason::kSettingsChanged;
  }
  return ColdReason::kWarm;
}

const char* ColdReasonText(ColdReason reason) {
  switch (reason) {
    case ColdReason::kWarm: return "";
    case ColdReason::kFirstLaunch: return "First launch";
    case ColdReason::kGameUpdated: return "Game updated";
    case ColdReason::kNewGraphicsCard: return "New graphics card";
    case ColdReason::kDriverUpdated: return "Graphics driver updated";
    case ColdReason::kSettingsChanged: return "Graphics settings changed";
  }
  return "";
}

std::string FormatTimeLeft(const PrecompileProgress& progress) {
  if (progress.phase != PrecompileProgress::Phase::kCreating || progress.done < kEtaMinDone ||
      progress.done >= progress.total) {
    return {};
  }
  const double left_ms =
      progress.elapsed_ms / progress.done * static_cast<double>(progress.total - progress.done);
  const int seconds = std::max(5, static_cast<int>(std::ceil(left_ms / 5000.0)) * 5);
  if (seconds < 120) return std::format("About {} s left", seconds);
  return std::format("About {} min left", (seconds + 59) / 60);
}

ScreenView EvaluateScreen(const PrecompileProgress& progress, bool cold, double since_launch_ms,
                          bool seen_held) {
  ScreenView view;
  // Once the title runs (done, Skip, the SDK's timeout, or never held) the screen has no purpose.
  if (progress.phase == PrecompileProgress::Phase::kDone) {
    view.closed = true;
    return view;
  }
  if (!progress.held) {
    // Before the SDK's gate thread waits, not held only means not yet.
    view.closed = seen_held || since_launch_ms >= kHoldStartGraceMs;
    return view;
  }
  // A warm cache finishes in well under a second: show nothing unless it turns out slow.
  view.visible = cold || since_launch_ms >= kSlowCreationMs;
  view.show_bar = progress.phase == PrecompileProgress::Phase::kCreating && progress.total > 0;
  if (view.show_bar) {
    view.fraction = std::clamp(static_cast<float>(progress.done) / progress.total, 0.0f, 1.0f);
    view.count = std::format("{} of {}", progress.done, progress.total);
    view.time_left = FormatTimeLeft(progress);
  }
  return view;
}

ScreenView ApplyDebugScreenHold(ScreenView view, double since_launch_ms, double hold_ms) {
  if (hold_ms > 0.0 && since_launch_ms < hold_ms) {
    view.visible = true;
    view.closed = false;
  }
  return view;
}

bool PadSkipDetector::Update(bool screen_visible, uint16_t buttons) {
  const bool a_down = (buttons & kPadButtonA) != 0;
  if (!screen_visible) {
    armed_ = false;
    return false;
  }
  if (!a_down) {
    armed_ = true;
    return false;
  }
  if (!armed_) return false;
  armed_ = false;
  return true;
}

bool HoldLooksStuck(const PrecompileProgress& progress, double since_launch_ms) {
  return progress.held && progress.phase == PrecompileProgress::Phase::kNotStarted &&
         since_launch_ms >= kStuckNotStartedMs;
}

bool ShouldWriteWarm(const PrecompileProgress& progress, uint32_t prepared_usable) {
  if (progress.phase != PrecompileProgress::Phase::kDone) return false;
  return progress.total > 0 || prepared_usable == 0;
}

}  // namespace eatlead::launcher

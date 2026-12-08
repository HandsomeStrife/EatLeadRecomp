// eatlead launcher tests - the "Optimising shaders" screen's decisions (core/precompile_model.h)

#include "test.h"

#include "core/file_io.h"
#include "core/precompile_model.h"

using namespace eatlead::launcher;
using Phase = PrecompileProgress::Phase;

namespace {

WarmStamp Stamp() {
  WarmStamp s;
  s.adapter = "NVIDIA GeForce RTX 4070 SUPER";
  s.vendor_id = 0x10DE;
  s.device_id = 0x2783;
  s.driver_version = "32.0.15.6614";
  s.render_path = "rtv.d3d12";
  s.resolution_scale = "2x2";
  s.native_2x_msaa = true;
  s.exe_version = "0.2.0";
  s.list_hash = "abc";
  return s;
}

PrecompileProgress Progress(Phase phase, uint32_t total, uint32_t done, double elapsed_ms,
                            bool held) {
  PrecompileProgress p;
  p.phase = phase;
  p.total = total;
  p.done = done;
  p.elapsed_ms = elapsed_ms;
  p.held = held;
  return p;
}

}  // namespace

TEST(precompile_warm_when_everything_matches) {
  CHECK(CompareWarm(Stamp(), Stamp()) == ColdReason::kWarm);
  // The adapter name and the last run's results don't decide anything.
  WarmStamp last = Stamp();
  last.adapter = "renamed";
  last.pipelines = 3613;
  last.compile_ms = 370;
  CHECK(CompareWarm(last, Stamp()) == ColdReason::kWarm);
}

TEST(precompile_each_change_has_its_reason) {
  CHECK(CompareWarm(std::nullopt, Stamp()) == ColdReason::kFirstLaunch);
  auto changed = [](auto change) {
    WarmStamp now = Stamp();
    change(now);
    return CompareWarm(Stamp(), now);
  };
  CHECK(changed([](WarmStamp& s) { s.exe_version = "0.2.1"; }) == ColdReason::kGameUpdated);
  CHECK(changed([](WarmStamp& s) { s.list_hash = "def"; }) == ColdReason::kGameUpdated);
  CHECK(changed([](WarmStamp& s) { s.list_hash.clear(); }) == ColdReason::kGameUpdated);
  CHECK(changed([](WarmStamp& s) { s.vendor_id = 0x1002; }) == ColdReason::kNewGraphicsCard);
  CHECK(changed([](WarmStamp& s) { s.device_id = 0x2782; }) == ColdReason::kNewGraphicsCard);
  CHECK(changed([](WarmStamp& s) { s.driver_version = "32.0.15.6615"; }) ==
        ColdReason::kDriverUpdated);
  CHECK(changed([](WarmStamp& s) { s.render_path = "rov.d3d12"; }) == ColdReason::kSettingsChanged);
  CHECK(changed([](WarmStamp& s) { s.resolution_scale = "3x3"; }) == ColdReason::kSettingsChanged);
  CHECK(changed([](WarmStamp& s) { s.native_2x_msaa = false; }) == ColdReason::kSettingsChanged);
  // The first mismatch in reason order wins.
  CHECK(changed([](WarmStamp& s) {
          s.exe_version = "0.3.0";
          s.vendor_id = 0x1002;
        }) == ColdReason::kGameUpdated);
  CHECK(changed([](WarmStamp& s) {
          s.driver_version = "1";
          s.resolution_scale = "1x1";
        }) == ColdReason::kDriverUpdated);
  CHECK(std::string(ColdReasonText(ColdReason::kWarm)).empty());
  CHECK_EQ(std::string(ColdReasonText(ColdReason::kDriverUpdated)), "Graphics driver updated");
}

TEST(precompile_warm_file_round_trips) {
  const fs::path dir = test::TempDir("precompile_warm");
  const fs::path file = dir / "shaders" / "warm.toml";  // The folder doesn't exist yet.
  WarmStamp s = Stamp();
  s.pipelines = 3613;
  s.failed = 2;
  s.compile_ms = 1152;
  s.at = "2026-12-08T10:00:00Z";
  CHECK(s.Save(file).has_value());
  auto loaded = WarmStamp::Load(file);
  CHECK(loaded.has_value());
  CHECK(CompareWarm(*loaded, s) == ColdReason::kWarm);
  CHECK_EQ(loaded->pipelines, 3613u);
  CHECK_EQ(loaded->failed, 2u);
  CHECK_EQ(loaded->compile_ms, 1152u);
  CHECK_EQ(loaded->adapter, s.adapter);
  CHECK_EQ(loaded->at, s.at);
}

TEST(precompile_damaged_or_foreign_warm_file_is_refused) {
  const fs::path dir = test::TempDir("precompile_warm_bad");
  CHECK(!WarmStamp::Load(dir / "missing.toml").has_value());
  CHECK(WriteFileAtomic(dir / "damaged.toml", "[warm\nversion = ").has_value());
  CHECK(!WarmStamp::Load(dir / "damaged.toml").has_value());
  CHECK(WriteFileAtomic(dir / "future.toml", "[warm]\nversion = 2\n").has_value());
  CHECK(!WarmStamp::Load(dir / "future.toml").has_value());
  CHECK(WriteFileAtomic(dir / "other.toml", "[prepared]\nversion = 1\n").has_value());
  CHECK(!WarmStamp::Load(dir / "other.toml").has_value());
}

TEST(precompile_reads_the_prepared_summary) {
  const fs::path dir = test::TempDir("precompile_prepared");
  CHECK(LoadPreparedSummary(dir / "prepared.toml").list_hash.empty());
  CHECK_EQ(LoadPreparedSummary(dir / "prepared.toml").pipelines_usable, 0u);
  CHECK(WriteFileAtomic(dir / "prepared.toml",
                        "[prepared]\nversion = 1\nlist_hash = \"f00d\"\npipelines_usable = 3613\n")
            .has_value());
  CHECK_EQ(LoadPreparedSummary(dir / "prepared.toml").list_hash, "f00d");
  CHECK_EQ(LoadPreparedSummary(dir / "prepared.toml").pipelines_usable, 3613u);
  CHECK(WriteFileAtomic(dir / "bad.toml", "[prepared\n").has_value());
  CHECK(LoadPreparedSummary(dir / "bad.toml").list_hash.empty());
  CHECK(WriteFileAtomic(dir / "negative.toml", "[prepared]\npipelines_usable = -4\n").has_value());
  CHECK_EQ(LoadPreparedSummary(dir / "negative.toml").pipelines_usable, 0u);
}

TEST(precompile_screen_closes_once_the_title_runs) {
  // Not held: the hold ended (done, Skip, the SDK's timeout) or never existed.
  CHECK(EvaluateScreen(Progress(Phase::kCreating, 100, 10, 900, false), true, 900, true).closed);
  CHECK(EvaluateScreen(Progress(Phase::kNotStarted, 0, 0, 0, false), true, 0, true).closed);
  CHECK(EvaluateScreen(Progress(Phase::kDone, 100, 100, 900, true), true, 900, true).closed);
  CHECK(!EvaluateScreen(Progress(Phase::kDone, 100, 100, 900, true), true, 900, true).visible);
}

TEST(precompile_screen_waits_for_the_sdk_to_start_holding) {
  // LaunchTitle has returned but the gate thread isn't waiting yet: held reads false.
  const ScreenView early = EvaluateScreen(Progress(Phase::kTranslating, 0, 0, 5, false), true, 10, false);
  CHECK(!early.closed);
  CHECK(!early.visible);
  // Without any hold (precompile_hold_title off) it closes after the grace period.
  CHECK(!EvaluateScreen(Progress(Phase::kCreating, 51, 10, 300, false), true, 1999, false).closed);
  CHECK(EvaluateScreen(Progress(Phase::kCreating, 51, 10, 300, false), true, 2000, false).closed);
  // Once a hold was seen, its end closes the screen at once (Skip, timeout).
  CHECK(EvaluateScreen(Progress(Phase::kCreating, 51, 10, 300, false), true, 10, true).closed);
}

TEST(precompile_screen_waits_half_a_second_on_a_warm_cache) {
  const ScreenView early = EvaluateScreen(Progress(Phase::kCreating, 3613, 900, 200, true), false, 499, true);
  CHECK(!early.visible);
  CHECK(!early.closed);
  CHECK(EvaluateScreen(Progress(Phase::kCreating, 3613, 900, 200, true), false, 500, true).visible);
  // Cold shows at once, even before the SDK has started.
  CHECK(EvaluateScreen(Progress(Phase::kNotStarted, 0, 0, 0, true), true, 0, true).visible);
  CHECK(EvaluateScreen(Progress(Phase::kCreating, 3613, 0, 1, true), true, 1, true).visible);
}

TEST(precompile_screen_shows_progress_while_creating) {
  const ScreenView starting = EvaluateScreen(Progress(Phase::kTranslating, 0, 0, 10, true), true, 50, true);
  CHECK(starting.visible);
  CHECK(!starting.show_bar);
  const ScreenView creating =
      EvaluateScreen(Progress(Phase::kCreating, 1000, 250, 5000, true), true, 5100, true);
  CHECK(creating.show_bar);
  CHECK(creating.fraction > 0.249f && creating.fraction < 0.251f);
  CHECK_EQ(creating.count, "250 of 1000");
  CHECK_EQ(creating.time_left, "About 15 s left");
}

TEST(precompile_time_left_is_rounded_and_waits_for_a_sample) {
  CHECK(FormatTimeLeft(Progress(Phase::kCreating, 1000, 19, 1000, true)).empty());
  CHECK_EQ(FormatTimeLeft(Progress(Phase::kCreating, 1000, 20, 1000, true)), "About 50 s left");
  CHECK_EQ(FormatTimeLeft(Progress(Phase::kCreating, 1000, 999, 100000, true)), "About 5 s left");
  CHECK_EQ(FormatTimeLeft(Progress(Phase::kCreating, 3613, 100, 10000, true)), "About 6 min left");
  CHECK(FormatTimeLeft(Progress(Phase::kCreating, 1000, 1000, 1000, true)).empty());
  CHECK(FormatTimeLeft(Progress(Phase::kTranslating, 1000, 500, 1000, true)).empty());
}

TEST(precompile_a_hold_that_never_starts_is_released) {
  CHECK(!HoldLooksStuck(Progress(Phase::kNotStarted, 0, 0, 0, true), 4999));
  CHECK(HoldLooksStuck(Progress(Phase::kNotStarted, 0, 0, 0, true), 5000));
  CHECK(!HoldLooksStuck(Progress(Phase::kNotStarted, 0, 0, 0, false), 60000));
  // Started and slow is not stuck: the SDK's own timeout covers it.
  CHECK(!HoldLooksStuck(Progress(Phase::kTranslating, 0, 0, 6000, true), 6000));
  CHECK(!HoldLooksStuck(Progress(Phase::kCreating, 3613, 10, 60000, true), 60000));
}

TEST(precompile_warm_is_written_when_creation_finished_for_real) {
  CHECK(ShouldWriteWarm(Progress(Phase::kDone, 3613, 3613, 370, true), 3613));
  CHECK(ShouldWriteWarm(Progress(Phase::kDone, 3613, 3613, 900, false), 3613));  // After Skip.
  // Discovered pipelines count even when preparation knew fewer.
  CHECK(ShouldWriteWarm(Progress(Phase::kDone, 51, 51, 90, true), 0));
  // Nothing to compile at all: warm, or every start would flash the screen (W7).
  CHECK(ShouldWriteWarm(Progress(Phase::kDone, 0, 0, 1, false), 0));
  // Prepared pipelines but none created: the SDK couldn't use the storage. Not warm.
  CHECK(!ShouldWriteWarm(Progress(Phase::kDone, 0, 0, 1, false), 3613));
  CHECK(!ShouldWriteWarm(Progress(Phase::kCreating, 3613, 3612, 900, true), 3613));
  CHECK(!ShouldWriteWarm(Progress(Phase::kNotStarted, 0, 0, 0, true), 0));
}

TEST(precompile_pad_a_skips_only_when_freshly_pressed_on_the_screen) {
  PadSkipDetector pad;
  // Hidden screen: nothing counts, not even a press.
  CHECK(!pad.Update(false, 0));
  CHECK(!pad.Update(false, kPadButtonA));
  // A held from before the screen appeared has to be released first.
  CHECK(!pad.Update(true, kPadButtonA));
  CHECK(!pad.Update(true, kPadButtonA));
  CHECK(!pad.Update(true, 0));
  CHECK(pad.Update(true, kPadButtonA));
  // One press is one Skip; holding it doesn't repeat.
  CHECK(!pad.Update(true, kPadButtonA));
  CHECK(!pad.Update(true, 0));
  CHECK(pad.Update(true, kPadButtonA | 0x0010));  // A with Start still counts.
  // Other buttons never skip.
  PadSkipDetector other;
  CHECK(!other.Update(true, 0));
  CHECK(!other.Update(true, 0x2000));  // B
  CHECK(!other.Update(true, 0x0010));  // Start
  // Hiding disarms: a press that began before the screen came back doesn't count.
  PadSkipDetector again;
  CHECK(!again.Update(true, 0));
  CHECK(!again.Update(false, 0));
  CHECK(!again.Update(true, kPadButtonA));
}

TEST(precompile_debug_screen_hold_keeps_the_screen_up) {
  ScreenView closed;
  closed.closed = true;
  const ScreenView kept = ApplyDebugScreenHold(closed, 1000, 6000);
  CHECK(kept.visible);
  CHECK(!kept.closed);
  CHECK(ApplyDebugScreenHold(closed, 6000, 6000).closed);
  CHECK(ApplyDebugScreenHold(closed, 10, 0).closed);  // Off.
  ScreenView hidden;
  CHECK(!ApplyDebugScreenHold(hidden, 10, 0).visible);
}

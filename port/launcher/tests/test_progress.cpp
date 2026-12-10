// eatlead launcher tests - progress that never looks frozen, and a time-left that never lies

#include <cmath>
#include <optional>
#include <set>

#include "core/progress_estimate.h"
#include "test.h"

using namespace eatlead::launcher;

TEST(progress_counts_files_as_well_as_bytes) {
  // 1 GB of big files, then 9,000 small ones of 30 KB: bytes alone barely move through those.
  const uint64_t big = 1ull << 30, small = 9000ull * 30 * 1024, files = 9001;
  const double bytes_only_gain = double(small) / double(big + small);
  const double before = WorkFraction(big, big + small, 1, files);
  const double after = WorkFraction(big + small, big + small, files, files);
  CHECK(after - before > 3 * bytes_only_gain);
  CHECK(std::abs(after - 1.0) < 1e-12);
  CHECK_EQ(WorkFraction(0, big, 0, files), 0.0);
  CHECK_EQ(WorkFraction(0, 0, 0, 0), 0.0);
  // Never past the end, even if the counters overshoot.
  CHECK_EQ(WorkFraction(2 * big, big, 2 * files, files), 1.0);
  // Bytes overshooting can't stand in for files not yet done.
  const double cost = double(files) * double(kPerFileCost);
  CHECK(std::abs(WorkFraction(2 * big, big, 0, files) - double(big) / (double(big) + cost)) < 1e-12);
}

TEST(progress_names_the_folder_in_plain_words) {
  CHECK_EQ(DescribeGameFolder("Sounds/ita/vo_0001.str"), std::string("sounds (Italian)"));
  CHECK_EQ(DescribeGameFolder("Sounds\\eng\\vo_0001.str"), std::string("sounds (English)"));
  CHECK_EQ(DescribeGameFolder("Cinematics/fre/intro.bik"), std::string("cutscenes (French)"));
  CHECK_EQ(DescribeGameFolder("Regions/ger/x.rgn"), std::string("levels (German)"));
  CHECK_EQ(DescribeGameFolder("Regions/big.rgn"), std::string("levels"));
  CHECK_EQ(DescribeGameFolder("Maps/spa/x.map"), std::string("maps (Spanish)"));
  CHECK_EQ(DescribeGameFolder("Sounds/xyz/a.str"), std::string("sounds"));
  CHECK(DescribeGameFolder("default.xex").empty());
}

TEST(time_left_says_nothing_before_enough_data) {
  TimeLeft eta;
  for (double t = 0.0; t < TimeLeft::kMinSeconds; t += 0.5) {
    eta.Sample(t, t * 0.01);
    CHECK(!eta.Seconds().has_value());
    CHECK(eta.Text().empty());
  }
  eta.Sample(TimeLeft::kMinSeconds, TimeLeft::kMinSeconds * 0.01);
  CHECK(eta.Seconds().has_value());
}

TEST(time_left_says_nothing_without_progress) {
  TimeLeft eta;
  for (double t = 0.0; t <= 20.0; t += 0.5) eta.Sample(t, 0.0);
  CHECK(!eta.Seconds().has_value());
}

TEST(time_left_matches_a_steady_rate) {
  // 1% a second: at 10 s, 90 s are left.
  TimeLeft eta;
  for (double t = 0.0; t <= 10.0; t += 0.5) eta.Sample(t, t * 0.01);
  CHECK(eta.Seconds() && std::abs(*eta.Seconds() - 90.0) < 1.0);
  CHECK_EQ(eta.Text(), std::string("About 2 minutes left"));
}

TEST(time_left_is_steady_under_noise) {
  // A rate that wobbles 30% either way from one half second to the next: the figure shown
  // counts down smoothly and its wording changes only as the minutes really pass.
  TimeLeft eta;
  double fraction = 0.0;
  std::set<std::string> texts;
  std::string last;
  int changes = 0;
  int rises = 0;
  std::optional<double> previous;
  for (int i = 0; i <= 2 * 300; ++i) {
    const double t = i * 0.5;
    eta.Sample(t, fraction);
    fraction += 0.5 * (1.0 / 600.0) * (i % 2 ? 1.3 : 0.7);  // About 10 minutes in all.
    if (t >= 10.0 && eta.Text() != last) {
      ++changes;
      last = eta.Text();
    }
    // The figure only counts down: wobble never pushes it back up.
    if (previous && eta.Seconds() && *eta.Seconds() > *previous) ++rises;
    previous = eta.Seconds();
  }
  // From about 9 minutes down to about 5: a handful of changes, not hundreds.
  CHECK(changes <= 8);
  CHECK_EQ(rises, 0);
}

TEST(time_left_follows_a_real_change_of_pace) {
  // Fast big files, then a slow stretch of small ones: the estimate must catch up, not stay
  // optimistic for ever.
  TimeLeft eta;
  double fraction = 0.0;
  double t = 0.0;
  for (; t <= 20.0; t += 0.5, fraction += 0.01) eta.Sample(t, fraction);  // 2%/s.
  const double fast = *eta.Seconds();
  for (; t <= 80.0; t += 0.5, fraction += 0.001) eta.Sample(t, fraction);  // Now 0.2%/s.
  CHECK(*eta.Seconds() > 3 * fast);
  const double expected = (1.0 - fraction) / 0.002;
  CHECK(std::abs(*eta.Seconds() - expected) < expected * 0.25);
}

TEST(time_left_holds_through_a_stall) {
  TimeLeft eta;
  double t = 0.0;
  for (; t <= 10.0; t += 0.5) eta.Sample(t, t * 0.01);
  const double before = *eta.Seconds();
  // Thirty seconds of nothing (a virus scan): the figure never drops to zero or vanishes, and the
  // longer it lasts the more time is left, never less.
  double last = before;
  for (; t <= 40.0; t += 0.5) {
    eta.Sample(t, 0.10);
    CHECK(eta.Seconds().has_value());
    CHECK(*eta.Seconds() >= before * 0.75 && *eta.Seconds() <= TimeLeft::kMaxSeconds);
    last = *eta.Seconds();
  }
  CHECK(last >= before);
}

TEST(time_left_is_clamped) {
  TimeLeft slow;
  for (double t = 0.0; t <= 60.0; t += 0.5) slow.Sample(t, t * 1e-7);
  CHECK(slow.Seconds() && *slow.Seconds() <= TimeLeft::kMaxSeconds);
  CHECK_EQ(slow.Text(), std::string("More than 2 hours left"));
  TimeLeft done;
  for (double t = 0.0; t <= 6.0; t += 0.5) done.Sample(t, t / 6.0);
  CHECK(done.Seconds() && *done.Seconds() >= 0.0);
  CHECK_EQ(done.Text(), std::string("Less than a minute left"));
}

TEST(progress_sizes_in_explorers_units) {
  // File Explorer counts 1,048,576 bytes to the MB: the ISO it lists as 7,651,848 KB is 7.3 GB.
  CHECK_EQ(FormatMegabytes(0), std::string("0 MB"));
  CHECK_EQ(FormatMegabytes((1u << 19) - 1), std::string("0 MB"));
  CHECK_EQ(FormatMegabytes(1u << 19), std::string("1 MB"));
  CHECK_EQ(FormatMegabytes(999ull << 20), std::string("999 MB"));
  CHECK_EQ(FormatMegabytes(7'651'848ull << 10), std::string("7,473 MB"));
  CHECK_EQ(FormatMegabytes(1'234'567ull << 20), std::string("1,234,567 MB"));
  CHECK_EQ(FormatGigabytes(7'651'848ull << 10), std::string("7.3 GB"));
  CHECK_EQ(FormatGigabytes(0), std::string("0.0 GB"));
  CHECK_EQ(FormatCount(0), std::string("0"));
  CHECK_EQ(FormatCount(999), std::string("999"));
  CHECK_EQ(FormatCount(11265), std::string("11,265"));
  CHECK_EQ(FormatCount(1234567), std::string("1,234,567"));
}

TEST(time_left_wording) {
  CHECK_EQ(FormatTimeLeft(0), std::string("Less than a minute left"));
  CHECK_EQ(FormatTimeLeft(49), std::string("Less than a minute left"));
  CHECK_EQ(FormatTimeLeft(60), std::string("About a minute left"));
  CHECK_EQ(FormatTimeLeft(100), std::string("About 2 minutes left"));
  CHECK_EQ(FormatTimeLeft(10 * 60), std::string("About 10 minutes left"));
  CHECK_EQ(FormatTimeLeft(59 * 60), std::string("About 59 minutes left"));
  CHECK_EQ(FormatTimeLeft(61 * 60), std::string("More than an hour left"));
  CHECK_EQ(FormatTimeLeft(1e9), std::string("More than 2 hours left"));
}

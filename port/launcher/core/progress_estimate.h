// eatlead launcher - honest progress for long jobs: how far along, and roughly how long is left
//
// The install's time goes on two things: bytes, and a fixed cost per file (create, close, rename,
// and whatever a virus scanner does on close). A bar that counts bytes alone stands still through
// the ~9,000 small sound files. WorkFraction counts both, and TimeLeft turns the measured rate into
// "about 3 minutes left" only once there's enough to go on, without jumping about.

#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>

namespace eatlead::launcher {

/** What one file costs on top of its bytes, in bytes. Measured: small files dominate on a hard disk. */
inline constexpr uint64_t kPerFileCost = 256u << 10;

/** How far along a job is, 0 to 1, counting each file as kPerFileCost bytes on top of its size. */
double WorkFraction(uint64_t bytes_done, uint64_t bytes_total, uint64_t files_done, uint64_t files_total);

/**
 * "sounds (Italian)" for "Sounds/ita/x.str": what the player sees the install working on. Empty
 * for a file at the top of the disc.
 */
std::string DescribeGameFolder(std::string_view path);

/**
 * Estimates the time left from (seconds, fraction) samples. Says nothing until kMinSeconds have
 * passed and some progress is made; then uses the rate over the last kWindowSeconds, and keeps
 * the shown figure unless a new one differs from it clearly, so the text doesn't flicker.
 */
class TimeLeft {
 public:
  static constexpr double kMinSeconds = 5.0;
  static constexpr double kWindowSeconds = 30.0;
  static constexpr double kMaxSeconds = 2.0 * 60 * 60;

  /** Feed the job's progress; elapsed counts from the job's start. */
  void Sample(double elapsed_seconds, double fraction);
  /** Seconds left as shown, or nothing while unknown. Clamped to [0, kMaxSeconds]. */
  std::optional<double> Seconds() const { return shown_; }
  /** "About 3 minutes left", or empty while unknown. */
  std::string Text() const;
  void Reset() { *this = TimeLeft(); }

 private:
  struct Point {
    double t;
    double fraction;
  };
  std::deque<Point> window_;
  std::optional<double> shown_;
  double shown_at_ = 0.0;  ///< When shown_ was last set, to count it down.
};

/** The wording for a number of seconds left: "Less than a minute left", "About 3 minutes left". */
std::string FormatTimeLeft(double seconds);

/** A TimeLeft on the steady clock, for a page to call every frame. Starts over for a new job. */
class TimeLeftClock {
 public:
  /**
   * The text to show at this fraction, empty while unknown. A different job key starts over: a
   * serial number, not an address, which a new job often reuses.
   */
  std::string Update(uint64_t job, double fraction);

 private:
  std::optional<uint64_t> job_;
  std::chrono::steady_clock::time_point start_;
  TimeLeft eta_;
};

/**
 * "1,234 MB": sizes on the progress pages, in whole megabytes as File Explorer counts them
 * (1,048,576 bytes), so the numbers match what the player sees there.
 */
std::string FormatMegabytes(uint64_t bytes);
/** "7.3 GB", in File Explorer's units (1,073,741,824 bytes), one decimal. */
std::string FormatGigabytes(uint64_t bytes);
/** "11,265". */
std::string FormatCount(uint64_t count);

}  // namespace eatlead::launcher

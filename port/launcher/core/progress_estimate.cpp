// eatlead launcher - honest progress for long jobs

#include "progress_estimate.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace eatlead::launcher {

double WorkFraction(uint64_t bytes_done, uint64_t bytes_total, uint64_t files_done, uint64_t files_total) {
  const double total = double(bytes_total) + double(files_total) * double(kPerFileCost);
  if (total <= 0.0) return 0.0;
  const double done = double(std::min(bytes_done, bytes_total)) +
                      double(std::min(files_done, files_total)) * double(kPerFileCost);
  return std::clamp(done / total, 0.0, 1.0);
}

namespace {

std::string Lower(std::string_view text) {
  std::string out(text);
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return out;
}

std::string_view Language(std::string_view code) {
  if (code == "eng") return "English";
  if (code == "fre") return "French";
  if (code == "ger") return "German";
  if (code == "ita") return "Italian";
  if (code == "spa") return "Spanish";
  return {};
}

}  // namespace

std::string DescribeGameFolder(std::string_view path) {
  const size_t slash = path.find_first_of("/\\");
  if (slash == std::string_view::npos) return {};
  const std::string top = Lower(path.substr(0, slash));
  std::string name = top == "cinematics" ? "cutscenes" : top == "regions" ? "levels" : top;
  std::string_view rest = path.substr(slash + 1);
  if (const size_t next = rest.find_first_of("/\\"); next != std::string_view::npos) {
    if (const std::string_view language = Language(Lower(rest.substr(0, next))); !language.empty()) {
      name += std::format(" ({})", language);
    }
  }
  return name;
}

void TimeLeft::Sample(double elapsed_seconds, double fraction) {
  if (!window_.empty() && elapsed_seconds - window_.back().t < 0.25) return;  // Enough points.
  window_.push_back({elapsed_seconds, fraction});
  while (window_.size() > 2 && elapsed_seconds - window_[1].t >= kWindowSeconds) window_.pop_front();
  if (elapsed_seconds < kMinSeconds || fraction >= 1.0) {
    if (fraction >= 1.0) shown_ = 0.0;
    return;
  }
  const Point& first = window_.front();
  const double span = elapsed_seconds - first.t;
  const double gained = fraction - first.fraction;
  // A stall (a virus scan, a sleeping disk) keeps the last figure rather than inventing a new one.
  if (span <= 0.0 || gained <= 0.0) return;
  const double estimate = std::clamp((1.0 - fraction) * span / gained, 0.0, kMaxSeconds);
  if (!shown_ || estimate >= kMaxSeconds) {
    shown_ = estimate;
    shown_at_ = elapsed_seconds;
    return;
  }
  // The shown figure counts down by itself between samples; a new estimate replaces it only when
  // it is clearly different (a fifth, or 20 s), so ordinary wobble never shows.
  const double counted = std::max(0.0, *shown_ - (elapsed_seconds - shown_at_));
  shown_ = std::abs(estimate - counted) > std::max(20.0, counted * 0.2) ? estimate : counted;
  shown_at_ = elapsed_seconds;
}

std::string TimeLeft::Text() const { return shown_ ? FormatTimeLeft(*shown_) : std::string(); }

std::string TimeLeftClock::Update(uint64_t job, double fraction) {
  const auto now = std::chrono::steady_clock::now();
  if (job != job_) {
    job_ = job;
    start_ = now;
    eta_.Reset();
  }
  eta_.Sample(std::chrono::duration<double>(now - start_).count(), fraction);
  return eta_.Text();
}

std::string FormatCount(uint64_t count) {
  std::string digits = std::to_string(count);
  for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) digits.insert(at, ",");
  return digits;
}

std::string FormatMegabytes(uint64_t bytes) { return FormatCount((bytes + (1u << 19)) >> 20) + " MB"; }

std::string FormatGigabytes(uint64_t bytes) { return std::format("{:.1f} GB", double(bytes) / double(1ull << 30)); }

std::string FormatTimeLeft(double seconds) {
  if (seconds < 50.0) return "Less than a minute left";
  if (seconds < 90.0) return "About a minute left";
  if (seconds >= TimeLeft::kMaxSeconds) return "More than 2 hours left";
  if (seconds >= 60.0 * 60.0) return "More than an hour left";
  return std::format("About {} minutes left", static_cast<int>(std::lround(seconds / 60.0)));
}

}  // namespace eatlead::launcher

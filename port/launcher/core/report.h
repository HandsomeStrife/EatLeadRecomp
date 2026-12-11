// eatlead launcher - "Report a problem": a zip of logs, settings and system info for testers to send

#pragma once

#include <expected>
#include <string>
#include <string_view>
#include <vector>

#include "file_io.h"
#include "paths.h"
#include "preflight.h"

namespace eatlead::launcher {

/**
 * Personal strings to remove from anything in a report: the user's home folder, user name and
 * computer name, each in the spellings Windows and Linux use. Longest first.
 */
std::vector<std::pair<std::string, std::string>> PersonalStrings();

/**
 * Replaces personal strings (ignoring ASCII case) with placeholders, and any remaining
 * "Users\<name>" or "/home/<name>" path segment with a placeholder too.
 */
std::string ScrubPersonal(std::string_view text,
                          const std::vector<std::pair<std::string, std::string>>& personal);

struct ReportContext {
  LauncherPaths paths;
  std::string version;
  std::string install_summary;  ///< One or two lines about the install and its health.
  /**
   * What the tester typed, written to what-happened.txt exactly as typed: never scrubbed, since
   * they chose every word of it (and scrubbing a short user name would mangle ordinary words).
   * Empty: no file.
   */
  std::string description;
  fs::path log_folder;  ///< Where this program's logs are; empty means paths.LogRoot().

  fs::path LogFolder() const { return log_folder.empty() ? paths.LogRoot() : log_folder; }
};

/** The name of the file holding the tester's description inside the zip. */
inline constexpr std::string_view kDescriptionFile = "what-happened.txt";

/** The folder reports are written to: the Desktop, or the home folder when there is none. */
fs::path ReportFolder();

/**
 * Where a report goes when the Desktop can't take it (missing, read-only, a OneDrive folder that is
 * offline, a full disk): "reports" next to the logs folder, which this program can always write.
 */
fs::path ReportFallbackFolder(const ReportContext& context);

/**
 * Writes EatLead-problem-report-<date>-<time>.zip into folder: system.txt, the newest logs,
 * eatlead.toml, install.toml and the updater's state, all scrubbed, and what-happened.txt as typed.
 * Returns the zip's path. Never throws: a failure (no folder, a full disk, out of memory) is an
 * error, and a half-written zip is removed.
 */
std::expected<fs::path, std::string> WriteProblemReport(const ReportContext& context,
                                                        const SystemInfo& system,
                                                        const fs::path& folder);

/**
 * WriteProblemReport into the first of folders that takes it. The error names every folder's
 * failure.
 */
std::expected<fs::path, std::string> WriteProblemReportToFirst(const ReportContext& context,
                                                               const SystemInfo& system,
                                                               const std::vector<fs::path>& folders);

}  // namespace eatlead::launcher

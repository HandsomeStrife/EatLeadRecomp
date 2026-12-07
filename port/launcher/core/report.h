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
  std::string user_note;        ///< Optional text the tester typed.
};

/** The folder reports are written to: the Desktop, or the home folder when there is none. */
fs::path ReportFolder();

/**
 * Writes EatLead-problem-report-<date>-<time>.zip into folder: system.txt, the newest logs,
 * eatlead.toml, install.toml and the updater's state, all scrubbed. Returns the zip's path.
 */
std::expected<fs::path, std::string> WriteProblemReport(const ReportContext& context,
                                                        const SystemInfo& system,
                                                        const fs::path& folder);

}  // namespace eatlead::launcher

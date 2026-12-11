// eatlead launcher - problem reports

#include "report.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <format>

#include "miniz.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#else
#include <pwd.h>
#include <unistd.h>
#endif

namespace eatlead::launcher {

namespace {

constexpr uint64_t kMaxLogBytes = 4u << 20;  // The end of each log, which holds the crash.
constexpr size_t kMaxLogs = 3;

std::string Lower(std::string_view text) { return ToLowerAscii(text); }

void AddPersonal(std::vector<std::pair<std::string, std::string>>& out, std::string value,
                 std::string placeholder) {
  if (value.size() < 2) return;  // Never scrub single letters.
  out.emplace_back(std::move(value), std::move(placeholder));
}

/** Replaces the name after a "Users\" or "/home/" segment, which catches other profiles too. */
std::string ScrubProfileSegments(std::string text) {
  for (std::string_view marker : {"users\\", "users/", "/home/"}) {
    std::string lower = Lower(text);
    size_t pos = 0;
    while ((pos = lower.find(marker, pos)) != std::string::npos) {
      const size_t start = pos + marker.size();
      size_t end = start;
      while (end < text.size() && text[end] != '\\' && text[end] != '/' && text[end] != '\n' &&
             text[end] != '\'' && text[end] != '"' && text[end] != ' ') {
        ++end;
      }
      const std::string_view name(text.data() + start, end - start);
      if (!name.empty() && name != "<user>" && !EqualsNoCase(name, "Public") &&
          !EqualsNoCase(name, "Default")) {
        text.replace(start, end - start, "<user>");
        lower = Lower(text);
      }
      pos = start;
    }
  }
  return text;
}

std::string ReadTail(const fs::path& path, uint64_t max_bytes) {
  FileReader reader;
  if (!reader.Open(path)) return {};
  const uint64_t start = reader.Size() > max_bytes ? reader.Size() - max_bytes : 0;
  std::string text(static_cast<size_t>(reader.Size() - start), '\0');
  if (!text.empty() && !reader.ReadAt(start, text.data(), text.size())) return {};
  if (start) text = "[... earlier part of the log left out ...]\n" + text;
  return text;
}

/** Creates an empty file, failing if anything already has that name. */
bool CreateNewFile(const fs::path& path) {
#ifdef _WIN32
  std::FILE* file = _wfopen(path.c_str(), L"wbx");
#else
  std::FILE* file = std::fopen(path.c_str(), "wbx");
#endif
  if (!file) return false;
  std::fclose(file);
  return true;
}

std::string Gib(uint64_t bytes) { return std::format("{:.1f} GB", bytes / double(1ull << 30)); }

}  // namespace

std::vector<std::pair<std::string, std::string>> PersonalStrings() {
  std::vector<std::pair<std::string, std::string>> out;
#ifdef _WIN32
  wchar_t buffer[1024];
  const auto narrow = [](const wchar_t* text) { return PathToUtf8(fs::path(text)); };
  if (GetEnvironmentVariableW(L"USERPROFILE", buffer, 1024)) {
    const std::string home = narrow(buffer);
    AddPersonal(out, home, "<home>");
    std::string forward = home;
    std::ranges::replace(forward, '\\', '/');
    AddPersonal(out, forward, "<home>");
  }
  if (GetEnvironmentVariableW(L"USERNAME", buffer, 1024)) AddPersonal(out, narrow(buffer), "<user>");
  if (GetEnvironmentVariableW(L"COMPUTERNAME", buffer, 1024)) AddPersonal(out, narrow(buffer), "<pc>");
  if (GetEnvironmentVariableW(L"USERDOMAIN", buffer, 1024)) AddPersonal(out, narrow(buffer), "<pc>");
#else
  if (const char* home = std::getenv("HOME")) AddPersonal(out, home, "<home>");
  if (const char* user = std::getenv("USER")) AddPersonal(out, user, "<user>");
  if (const passwd* pw = getpwuid(getuid())) AddPersonal(out, pw->pw_name, "<user>");
  char host[256] = {};
  if (gethostname(host, sizeof(host) - 1) == 0) AddPersonal(out, host, "<pc>");
#endif
  std::ranges::sort(out, [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
  return out;
}

std::string ScrubPersonal(std::string_view input,
                          const std::vector<std::pair<std::string, std::string>>& personal) {
  std::string text(input);
  for (const auto& [value, placeholder] : personal) {
    const std::string needle = Lower(value);
    std::string lower = Lower(text);
    size_t pos = 0;
    while ((pos = lower.find(needle, pos)) != std::string::npos) {
      text.replace(pos, value.size(), placeholder);
      lower.replace(pos, value.size(), placeholder);
      pos += placeholder.size();
    }
  }
  return ScrubProfileSegments(std::move(text));
}

fs::path ReportFolder() {
#ifdef _WIN32
  PWSTR raw = nullptr;
  fs::path desktop;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, KF_FLAG_DEFAULT, nullptr, &raw))) desktop = raw;
  CoTaskMemFree(raw);
  if (!desktop.empty()) return desktop;
  return fs::temp_directory_path();
#else
  const char* home = std::getenv("HOME");
  const fs::path base = home ? fs::path(home) : fs::temp_directory_path();
  std::error_code ec;
  if (fs::is_directory(base / "Desktop", ec)) return base / "Desktop";
  return base;
#endif
}

fs::path ReportFallbackFolder(const ReportContext& context) {
  fs::path logs = context.LogFolder();
  if (!logs.has_filename()) logs = logs.parent_path();  // "logs/"
  const fs::path parent = logs.parent_path();
  if (parent.empty()) {
    std::error_code ec;
    const fs::path temp = fs::temp_directory_path(ec);
    return (ec ? fs::path(".") : temp) / "EatLead-reports";
  }
  return parent / "reports";
}

namespace {

std::expected<fs::path, std::string> WriteReport(const ReportContext& context, const SystemInfo& system,
                                                 const fs::path& folder) {
  const auto personal = PersonalStrings();
  const auto scrub = [&](std::string_view text) { return ScrubPersonal(text, personal); };

  std::string summary;
  summary += std::format("EatLeadRecomp problem report\nVersion: {}\nCreated: {}\n\n", context.version,
                         std::format("{:%Y-%m-%d %H:%M:%S} UTC",
                                     std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())));
  summary += context.description.empty() ? "What happened: nothing typed\n\n"
                                          : std::format("What happened: see {}\n\n", kDescriptionFile);
  summary += std::format("System: {}\nProcessor: {}\nMemory: {}\n", system.os, system.cpu, Gib(system.memory));
  for (const GpuInfo& gpu : system.gpus) {
    summary += std::format("Graphics: {} (vendor {:04X}, driver {}, {} video memory{}{})\n", gpu.name,
                           gpu.vendor_id, gpu.DriverText(), Gib(gpu.video_memory),
                           gpu.d3d12 ? ", DirectX 12" : "", gpu.software ? ", software" : "");
  }
  for (const PreflightIssue& issue : Preflight(system)) summary += "Preflight: " + issue.headline + "\n";
  summary += "\nInstall: " + context.install_summary + "\n";
  summary += std::format("Portable: {}\n", context.paths.portable ? "yes" : "no");
  // A launcher install updates and keeps its data differently: say so, since reports will differ.
  summary += std::format("Recomp Launcher: {}\n", !context.paths.recomp_launcher ? "no"
                                                  : context.paths.launcher_data ? "yes, with its data folder"
                                                                                : "yes, usual folders");
  std::error_code ec;
  const fs::space_info space = fs::space(context.paths.local_root, ec);
  if (!ec) summary += "Free space (app data drive): " + Gib(space.available) + "\n";

  struct Entry {
    std::string name;
    std::string text;
  };
  std::vector<Entry> entries = {{"system.txt", scrub(summary)}};
  if (!context.description.empty()) entries.push_back({std::string(kDescriptionFile), context.description});
  const auto add_file = [&](const fs::path& path, const std::string& name) {
    if (!fs::is_regular_file(path, ec)) return;
    entries.push_back({name, scrub(ReadTail(path, kMaxLogBytes))});
  };
  add_file(context.paths.config_root / "eatlead.toml", "eatlead.toml");
  add_file(context.paths.InstallRecord(), "install.toml");
  add_file(context.paths.exe_dir / ".update" / "journal.toml", "updater-journal.toml");
  add_file(context.paths.exe_dir / ".update" / "check.toml", "updater-check.toml");
  // The newest logs.
  std::vector<fs::directory_entry> logs;
  for (auto it = fs::directory_iterator(context.LogFolder(), ec); !ec && it != fs::directory_iterator();
       it.increment(ec)) {
    if (it->is_regular_file(ec) && it->path().extension() == ".log") logs.push_back(*it);
  }
  std::ranges::sort(logs, [](const auto& a, const auto& b) {
    std::error_code e;
    return a.last_write_time(e) > b.last_write_time(e);
  });
  for (size_t i = 0; i < logs.size() && i < kMaxLogs; ++i) {
    add_file(logs[i].path(), "logs/" + PathToUtf8(logs[i].path().filename()));
  }

  const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
  const std::string stem = std::format("EatLead-problem-report-{:%Y%m%d-%H%M%S}", now);
  fs::create_directories(folder, ec);
  if (std::error_code dir_ec; !fs::is_directory(folder, dir_ec)) {
    return std::unexpected(std::format("Couldn't use the folder {}", PathToUtf8(folder)));
  }
  // Two reports in one second (a slow write and a second save, a double click) each get a name of
  // their own: the name is taken by creating the file, which fails if it exists, so two writers
  // can never pick the same one.
  fs::path zip_path;
  for (int n = 1; n <= 99 && zip_path.empty(); ++n) {
    const fs::path candidate = folder / (n == 1 ? stem + ".zip" : std::format("{}-{}.zip", stem, n));
    if (CreateNewFile(candidate)) {
      zip_path = candidate;
    } else if (std::error_code exists_ec; !fs::exists(candidate, exists_ec)) {
      return std::unexpected(std::format("Couldn't create {} in {}", PathToUtf8(candidate.filename()),
                                         PathToUtf8(folder)));
    }
  }
  if (zip_path.empty()) {
    return std::unexpected(std::format("Too many reports in {} this second", PathToUtf8(folder)));
  }
  mz_zip_archive zip{};
  const std::string zip_utf8 = PathToUtf8(zip_path);
  if (!mz_zip_writer_init_file(&zip, zip_utf8.c_str(), 0)) {
    fs::remove(zip_path, ec);
    return std::unexpected(std::format("Couldn't create {} in {}", PathToUtf8(zip_path.filename()),
                                       PathToUtf8(folder)));
  }
  bool ok = true;
  for (const Entry& entry : entries) {
    ok = ok && mz_zip_writer_add_mem(&zip, entry.name.c_str(), entry.text.data(), entry.text.size(),
                                     MZ_DEFAULT_COMPRESSION);
  }
  ok = mz_zip_writer_finalize_archive(&zip) && ok;
  mz_zip_writer_end(&zip);
  if (!ok) {
    fs::remove(zip_path, ec);
    return std::unexpected(std::format("Couldn't write the report in {} (is the disk full?)", PathToUtf8(folder)));
  }
  return zip_path;
}

}  // namespace

std::expected<fs::path, std::string> WriteProblemReport(const ReportContext& context,
                                                        const SystemInfo& system,
                                                        const fs::path& folder) {
  // A report is what a tester reaches for when something already went wrong: it must not be what
  // takes the game down. Anything thrown (out of memory, a filesystem call without an error code)
  // becomes an error.
  try {
    return WriteReport(context, system, folder);
  } catch (const std::exception& e) {
    return std::unexpected(std::format("Couldn't write the report in {}: {}", PathToUtf8(folder), e.what()));
  } catch (...) {
    return std::unexpected(std::format("Couldn't write the report in {}", PathToUtf8(folder)));
  }
}

std::expected<fs::path, std::string> WriteProblemReportToFirst(const ReportContext& context,
                                                               const SystemInfo& system,
                                                               const std::vector<fs::path>& folders) {
  std::string errors;
  for (const fs::path& folder : folders) {
    if (folder.empty()) continue;
    auto written = WriteProblemReport(context, system, folder);
    if (written) return written;
    errors += (errors.empty() ? "" : "; ") + written.error();
  }
  return std::unexpected(errors.empty() ? std::string("No folder to write the report in") : errors);
}

}  // namespace eatlead::launcher

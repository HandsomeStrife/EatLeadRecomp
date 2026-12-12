// eatlead launcher tests - running under Recomp Launcher (notes/recomp-launcher.md): the folders
// RECOMPLAUNCHER_DATA picks, the refusals that keep a bad one from scattering saves, the updater
// staying off, and nothing changing without the variables.

#include <cstdlib>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "core/paths.h"
#include "core/report.h"
#include "core/save_slots.h"
#include "core/title_icon.h"
#include "signing.h"
#include "updater/updater.h"

using namespace eatlead::launcher;

namespace {

std::vector<uint8_t> Bytes(const std::string& text) { return {text.begin(), text.end()}; }
std::string Text(const std::vector<uint8_t>& bytes) { return {bytes.begin(), bytes.end()}; }

RecompLauncherEnv Launcher(std::optional<fs::path> data) {
  RecompLauncherEnv env;
  env.present = true;
  env.data = std::move(data);
  return env;
}

/** Counts every fetch and download: the updater under the launcher must make none. */
class CountingTransport final : public Transport {
 public:
  std::expected<std::string, std::string> Fetch(const std::string& url, uint64_t max_size) override {
    ++calls;
    return inner->Fetch(url, max_size);
  }
  std::expected<void, std::string> Download(const std::string& url, const fs::path& file, uint64_t max_size,
                                            const std::function<bool(uint64_t)>& progress) override {
    ++calls;
    return inner->Download(url, file, max_size, progress);
  }
  std::unique_ptr<Transport> inner = MakeTransport();
  int calls = 0;
};

/** Runs one test from another working folder, putting the old one back afterwards. */
class CurrentFolder {
 public:
  explicit CurrentFolder(const fs::path& folder) : old_(fs::current_path()) { fs::current_path(folder); }
  ~CurrentFolder() { fs::current_path(old_); }

 private:
  fs::path old_;
};

#ifdef _WIN32
/** Sets or clears an environment variable for one test, putting it back afterwards. Wide, like the reader. */
class EnvVar {
 public:
  EnvVar(const wchar_t* name, const wchar_t* value) : name_(name) {
    const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
    if (size > 0) {
      std::wstring old(size, L'\0');
      old.resize(GetEnvironmentVariableW(name, old.data(), size));
      old_ = std::move(old);
    }
    SetEnvironmentVariableW(name, value);
  }
  ~EnvVar() { SetEnvironmentVariableW(name_, old_ ? old_->c_str() : nullptr); }

 private:
  const wchar_t* name_;
  std::optional<std::wstring> old_;
};
#else
/** Sets or clears an environment variable for one test, putting it back afterwards. */
class EnvVar {
 public:
  EnvVar(const char* name, const char* value) : name_(name) {
    if (const char* old = std::getenv(name)) old_ = old;
    if (value) {
      setenv(name, value, 1);
    } else {
      unsetenv(name);
    }
  }
  ~EnvVar() {
    if (old_) {
      setenv(name_, old_->c_str(), 1);
    } else {
      unsetenv(name_);
    }
  }

 private:
  const char* name_;
  std::optional<std::string> old_;
};
#endif

}  // namespace

TEST(recomp_launcher_without_the_variables_nothing_changes) {
  const fs::path exe = test::TempDir("rl_none") / "program";
  fs::create_directories(exe);
  const LauncherPaths paths = ResolvePaths(exe, RecompLauncherEnv{});
  CHECK(!paths.recomp_launcher && !paths.launcher_data && !paths.portable);
  CHECK(paths.data_error.empty() && paths.data_note.empty());
  CHECK(paths.config_root.filename() == kAppFolderName && paths.local_root.filename() == kAppFolderName);
  CHECK(paths.config_root != paths.local_root);
  CHECK(!TitleIconPath(paths).empty());
  // Portable mode, as before.
  test::WriteBytes(exe / kPortableMarker, Bytes("portable"));
  const LauncherPaths portable = ResolvePaths(exe, RecompLauncherEnv{});
  CHECK(portable.portable && portable.config_root == exe && portable.local_root == exe);
  CHECK(!portable.recomp_launcher && portable.data_error.empty());
}

TEST(recomp_launcher_data_holds_everything) {
  const fs::path root = test::TempDir("rl_data");
  const fs::path exe = root / "install";
  const fs::path data = root / "install" / "recompdata";
  fs::create_directories(data);
  // The launcher's folder wins over portable.txt next to the program.
  test::WriteBytes(exe / kPortableMarker, Bytes("portable"));
  const LauncherPaths paths = ResolvePaths(exe, Launcher(data));
  CHECK(paths.recomp_launcher && paths.launcher_data && !paths.portable);
  CHECK(paths.data_error.empty());
  CHECK(paths.config_root == data && paths.local_root == data);
  CHECK(paths.UserRoot() == data / "user");
  CHECK(paths.CacheRoot() == data / "cache");
  CHECK(paths.LogRoot() == data / "logs");
  CHECK(paths.ModsRoot() == data / "mods");
  CHECK(paths.InstallRecord() == data / "install.toml");
  // The wizard's copy goes with the data, not into the folder each update replaces.
  CHECK(paths.DefaultGameDir() == data / "game");
  // Save slots and achievements live under the user folders, so under the data folder too.
  const SlotLayout slots{paths.config_root};
  CHECK(slots.Root(1) == data / "user");
  CHECK(slots.Root(3).string().starts_with(data.string()));
  CHECK(slots.MetadataFile().string().starts_with(data.string()));
  // A report that can't go on the Desktop goes beside the logs.
  ReportContext context;
  context.paths = paths;
  CHECK(ReportFallbackFolder(context) == data / "reports");
  // No installer shortcuts to edit, and no title.ico anywhere.
  CHECK(TitleIconPath(paths).empty());
  // A trailing separator or "." makes no difference.
  CHECK(ResolvePaths(exe, Launcher(data / "")).config_root == data);
  CHECK(ResolvePaths(exe, Launcher(data / "." / "")).config_root == data);
  CHECK(ResolvePaths(exe, Launcher(data / ".." / "recompdata")).config_root == data);
}

TEST(recomp_launcher_without_a_data_folder_keeps_the_usual_folders) {
  const fs::path exe = test::TempDir("rl_nodata") / "program";
  fs::create_directories(exe);
  const LauncherPaths usual = ResolvePaths(exe, RecompLauncherEnv{});
  // No recomplauncher.json: the launcher sets RECOMPLAUNCHER only.
  LauncherPaths paths = ResolvePaths(exe, Launcher(std::nullopt));
  CHECK(paths.recomp_launcher && !paths.launcher_data && paths.data_error.empty());
  CHECK(paths.config_root == usual.config_root && paths.local_root == usual.local_root);
  CHECK(TitleIconPath(paths).empty());
  // Set but empty counts as not set, and says so in the log.
  paths = ResolvePaths(exe, Launcher(fs::path()));
  CHECK(paths.recomp_launcher && !paths.launcher_data && paths.data_error.empty() && !paths.data_note.empty());
  CHECK(paths.config_root == usual.config_root && paths.local_root == usual.local_root);
  // Even with RECOMPLAUNCHER unset, an empty RECOMPLAUNCHER_DATA is no data folder.
  RecompLauncherEnv only_data;
  only_data.data = fs::path();
  paths = ResolvePaths(exe, only_data);
  CHECK(!paths.recomp_launcher && !paths.launcher_data && paths.data_error.empty());
  CHECK(paths.config_root == usual.config_root);
}

TEST(recomp_launcher_data_without_recomplauncher_is_the_launcher_too) {
  // The real launcher sets both variables; a good data folder alone still means it, so our updater
  // stays off and no title.ico or shortcut edits land next to the launcher's folder.
  const fs::path root = test::TempDir("rl_only_data");
  const fs::path exe = root / "program";
  const fs::path data = root / "data";
  fs::create_directories(exe);
  fs::create_directories(data);
  RecompLauncherEnv only_data;
  only_data.data = data;
  const LauncherPaths paths = ResolvePaths(exe, only_data);
  CHECK(paths.data_error.empty() && paths.launcher_data && paths.config_root == data);
  CHECK(paths.recomp_launcher);
  CHECK(TitleIconPath(paths).empty());
  CHECK(paths.data_note.find("RECOMPLAUNCHER isn't set") != std::string::npos);
  // With both set, the note doesn't mention it.
  CHECK(ResolvePaths(exe, Launcher(data)).data_note.find("isn't set") == std::string::npos);
}

TEST(recomp_launcher_bad_data_folder_is_refused_not_scattered) {
  const fs::path root = test::TempDir("rl_bad");
  const fs::path exe = root / "program";
  fs::create_directories(exe);
  // Each refusal leaves both roots empty (nothing to write to) and says why.
  const auto refused = [&](const fs::path& data) {
    const LauncherPaths paths = ResolvePaths(exe, Launcher(data));
    return !paths.data_error.empty() && !paths.launcher_data && paths.config_root.empty() &&
           paths.local_root.empty() && paths.recomp_launcher;
  };
  // Relative: it would depend on the folder the game happened to start in.
  CHECK(refused("recompdata"));
  CHECK(refused(fs::path("..") / "recompdata"));
  CHECK(!fs::exists(fs::current_path() / "recompdata"));
  // Even when it names a real, writable folder from where the game happened to start. (Started from
  // the temp folder's parent: from another drive, no relative path reaches it.)
  const fs::path real = root / "real";
  fs::create_directories(real);
  {
    const CurrentFolder here(root);
    const fs::path from_here = "real";
    CHECK(fs::is_directory(from_here));
    CHECK(refused(from_here));
    CHECK(refused(fs::path(".") / "real"));
  }
  const auto error = [&](const fs::path& data) { return ResolvePaths(exe, Launcher(data)).data_error; };
  const auto says = [](const std::string& text, const char* part) { return text.find(part) != std::string::npos; };
  // Missing: never made here (a moved or unplugged folder would otherwise look like no saves).
  CHECK(refused(root / "missing"));
  CHECK(says(error(root / "missing"), "doesn't exist"));
  CHECK(!fs::exists(root / "missing"));
  CHECK(refused(root / "missing" / "deeper"));
  CHECK(!fs::exists(root / "missing"));
  // A file, not a folder.
  test::WriteBytes(root / "a-file", Bytes("x"));
  CHECK(refused(root / "a-file"));
  CHECK(says(error(root / "a-file"), "isn't a folder"));
  CHECK(says(error(root / "a-file" / ""), "isn't a folder"));
#ifdef _WIN32
  // A trailing space or dot: Windows finds "real" when it looks the folder up, then can't make a
  // file in "real ". The game must say it isn't a folder, not that it can't write there.
  CHECK(refused(fs::path(real.wstring() + L" ")));
  CHECK(says(error(fs::path(real.wstring() + L" ")), "isn't a folder"));
  CHECK(says(error(fs::path(real.wstring() + L" \\")), "isn't a folder"));
  CHECK(says(error(fs::path(real.wstring() + L".")), "isn't a folder"));
  // A real folder still works, and so does a "." on its own.
  CHECK(error(real).empty() && error(real / ".").empty());
#endif
  // Not writable. (Root can write anywhere, so this part proves nothing there.)
  const fs::path locked = root / "locked";
  fs::create_directories(locked);
  fs::permissions(locked, fs::perms::owner_read | fs::perms::owner_exec, fs::perm_options::replace);
  if (!CanWriteTo(locked)) {
    CHECK(refused(locked));
    CHECK(says(error(locked), "can't write to"));
  } else {
#ifdef _WIN32
    // fs::permissions only sets the read-only flag, which Windows ignores for folders.
    std::fprintf(stderr,
                 "  (Windows' read-only flag doesn't stop new files in a folder: the unwritable-folder case is "
                 "skipped)\n");
#else
    std::fprintf(stderr, "  (running as root: the unwritable-folder case is skipped)\n");
#endif
  }
  fs::permissions(locked, fs::perms::owner_all, fs::perm_options::replace);
  // Even without RECOMPLAUNCHER, a bad data folder is refused: the variable is the launcher's word.
  RecompLauncherEnv only_data;
  only_data.data = root / "missing";
  CHECK(!ResolvePaths(exe, only_data).data_error.empty());
  // portable.txt doesn't rescue a bad data folder either: that would split the saves.
  test::WriteBytes(exe / kPortableMarker, Bytes("portable"));
  CHECK(refused(root / "missing"));
}

#ifdef _WIN32
TEST(recomp_launcher_reads_the_environment_windows) {
  // The wide reader: unset, empty and "0" are off; anything else is the launcher.
  const fs::path data = test::TempDir("rl_env") / L"d\u00e4ta \u65e5\u672c";
  fs::create_directories(data);
  {
    EnvVar a(L"RECOMPLAUNCHER", nullptr);
    EnvVar b(L"RECOMPLAUNCHER_DATA", nullptr);
    const RecompLauncherEnv env = RecompLauncherEnv::FromProcess();
    CHECK(!env.present && !env.data);
  }
  {
    EnvVar a(L"RECOMPLAUNCHER", L"0");
    CHECK(!RecompLauncherEnv::FromProcess().present);
  }
  {
    EnvVar a(L"RECOMPLAUNCHER", L"");
    EnvVar b(L"RECOMPLAUNCHER_DATA", L"");
    const RecompLauncherEnv env = RecompLauncherEnv::FromProcess();
    CHECK(!env.present && env.data && env.data->empty());
  }
  {
    EnvVar a(L"RECOMPLAUNCHER", L"1");
    CHECK(RecompLauncherEnv::FromProcess().present);
  }
  {
    EnvVar a(L"RECOMPLAUNCHER", L"yes");
    CHECK(RecompLauncherEnv::FromProcess().present);
  }
  {
    EnvVar a(L"RECOMPLAUNCHER", L"00");
    CHECK(RecompLauncherEnv::FromProcess().present);
  }
  {
    // A non-ASCII folder comes through the variable whole. (Only the reading: see
    // notes/recomp-launcher.md for what isn't known to work with such a folder yet.)
    EnvVar a(L"RECOMPLAUNCHER", L"1");
    EnvVar b(L"RECOMPLAUNCHER_DATA", data.c_str());
    const RecompLauncherEnv env = RecompLauncherEnv::FromProcess();
    CHECK(env.present && env.data && *env.data == data);
    const LauncherPaths paths = ResolvePaths(data / "program");
    CHECK(paths.recomp_launcher && paths.launcher_data && paths.config_root == data);
  }
}
#else
TEST(recomp_launcher_reads_the_environment) {
  const fs::path data = test::TempDir("rl_env");
  {
    EnvVar a("RECOMPLAUNCHER", nullptr);
    EnvVar b("RECOMPLAUNCHER_DATA", nullptr);
    const RecompLauncherEnv env = RecompLauncherEnv::FromProcess();
    CHECK(!env.present && !env.data);
  }
  {
    EnvVar a("RECOMPLAUNCHER", "1");
    EnvVar b("RECOMPLAUNCHER_DATA", data.c_str());
    const RecompLauncherEnv env = RecompLauncherEnv::FromProcess();
    CHECK(env.present && env.data && *env.data == data);
    // The one-argument form reads the same variables.
    const LauncherPaths paths = ResolvePaths(data / "program");
    CHECK(paths.recomp_launcher && paths.launcher_data && paths.config_root == data);
  }
  {
    // Turning our updater off by mistake costs an update; leaving it on next to the launcher's
    // costs a broken folder. Any value but "0" or empty means the launcher.
    EnvVar a("RECOMPLAUNCHER", "yes");
    CHECK(RecompLauncherEnv::FromProcess().present);
  }
  {
    EnvVar a("RECOMPLAUNCHER", "0");
    CHECK(!RecompLauncherEnv::FromProcess().present);
  }
  {
    EnvVar a("RECOMPLAUNCHER", "");
    EnvVar b("RECOMPLAUNCHER_DATA", "");
    const RecompLauncherEnv env = RecompLauncherEnv::FromProcess();
    CHECK(!env.present && env.data && env.data->empty());
  }
}
#endif

TEST(recomp_launcher_updater_is_off) {
  const auto key = test::SigningKey::Make(41);
  const fs::path root = test::TempDir("rl_updater");
  const fs::path program = root / "program";
  const fs::path feed = root / "feed";
  test::WriteBytes(program / "eatlead.exe", Bytes("exe 0.1.0"));
  // Something a check would find, if one ran.
  test::WriteBytes(feed / "update.toml", Bytes("version = \"9.0.0\"\n"));
  test::WriteBytes(feed / "update.toml.minisig", Bytes("sig"));
  // A new version still proving itself, with a previous one kept: every startup path has work.
  const std::string journal =
      "version = 1\nstate = \"verifying\"\nfrom = \"0.0.9\"\nto = \"0.1.0\"\nboots = 1\n"
      "step = [ { kind = \"replace\", path = \"eatlead.exe\" } ]\n";
  test::WriteBytes(program / ".update" / "journal.toml", Bytes(journal));
  test::WriteBytes(program / ".update" / "backup" / "eatlead.exe", Bytes("exe 0.0.9"));
  test::WriteBytes(program / ".update" / "check.toml",
                   Bytes("checked_at = 1\navailable = true\nversion = \"9.0.0\"\nnotes = \"\"\n"));

  CountingTransport transport;
  UpdaterContext context;
  context.program_dir = program;
  context.key = *MinisignPublicKey::Parse(key.PublicKeyText());
  context.transport = &transport;
  context.current = *Version::Parse("0.1.0");

  // Our own updater sees all of it.
  CHECK(CanRollback(context));
  CHECK(LoadCachedCheck(context).has_value());
  CHECK(CheckIsDue(context, 1, 1'000'000));
  (void)CheckForUpdate(context, "file://" + PathToUtf8(feed) + "/", false);
  CHECK(transport.calls > 0);  // The counter works.
  transport.calls = 0;

  context.managed_elsewhere = true;
  const CheckResult check = CheckForUpdate(context, "file://" + PathToUtf8(feed) + "/", false);
  CHECK(check.status == CheckStatus::kError);
  CHECK(!CheckIsDue(context, 1, 1'000'000));
  CHECK(!LoadCachedCheck(context).has_value());
  CHECK(!CanRollback(context));
  CHECK(!Rollback(context).has_value());
  CHECK(FinishPending(context).state == StartupState::kNone);
  MarkHealthy(context, false);
  SaveCachedCheck(context, check, 2'000'000);
  CheckResult available;
  available.status = CheckStatus::kAvailable;
  available.base_url = "file://" + PathToUtf8(feed) + "/";
  available.manifest.emplace();
  available.manifest->version = *Version::Parse("9.0.0");
  available.manifest->package_url = "package.zip";
  CHECK(!DownloadAndStage(context, available, {}).has_value());
  CHECK(!ApplyStaged(context, *available.manifest).has_value());
  const std::atomic<bool> cancel{false};
  CHECK(DownloadAndApply(context, available, cancel, {}).outcome != UpdateOutcome::kApplied);

  CHECK_EQ(transport.calls, 0);
  // Nothing in .update was touched: no boot counted, no backup dropped, no check saved.
  CHECK(Text(test::ReadBytes(program / ".update" / "journal.toml")) == journal);
  CHECK(Text(test::ReadBytes(program / ".update" / "backup" / "eatlead.exe")) == "exe 0.0.9");
  CHECK(Text(test::ReadBytes(program / ".update" / "check.toml")).starts_with("checked_at = 1\n"));
  CHECK(Text(test::ReadBytes(program / "eatlead.exe")) == "exe 0.1.0");
  CHECK(!fs::exists(program / ".update" / "download") && !fs::exists(program / ".update" / "staged"));
}

// eatlead launcher tests - the updater against a local fake release feed

#include <map>

#include "signing.h"
#include "updater/minisign.h"
#include "updater/semver.h"
#include "updater/update_manifest.h"
#include "updater/updater.h"

using namespace eatlead::launcher;

namespace {

using Files = std::map<std::string, std::vector<uint8_t>>;

std::vector<uint8_t> Bytes(const std::string& text) { return {text.begin(), text.end()}; }
std::string Text(const std::vector<uint8_t>& bytes) { return {bytes.begin(), bytes.end()}; }

std::string FileUrl(const fs::path& dir) { return "file://" + PathToUtf8(dir) + "/"; }

/** Writes update.toml, its signature and the package zip into a feed folder. */
UpdateManifest PublishRelease(const fs::path& feed, const test::SigningKey& key, const std::string& version,
                              const Files& files, std::vector<std::string> remove = {},
                              const std::string& min_from = "0.0.0") {
  fs::create_directories(feed);
  Files packaged = files;
  packaged["portable.txt"] = Bytes("portable");  // The zip is also the portable download.
  const auto zip = test::BuildZip(packaged);
  const std::string zip_name = "EatLeadRecomp-" + version + "-win-x64.zip";
  test::WriteBytes(feed / zip_name, zip);
  UpdateManifest manifest;
  manifest.version = *Version::Parse(version);
  manifest.min_from = *Version::Parse(min_from);
  manifest.released = "2026-12-20";
  manifest.notes = "Fixed things.";
  manifest.package_url = zip_name;
  manifest.package_size = zip.size();
  manifest.package_sha256 = HashSha256(zip);
  for (const auto& [path, data] : files) manifest.files.push_back({path, data.size(), HashSha256(data)});
  manifest.remove = std::move(remove);
  const std::string text = manifest.Serialize();
  test::WriteBytes(feed / "update.toml", Bytes(text));
  test::WriteBytes(feed / "update.toml.minisig", Bytes(key.Sign(text)));
  return manifest;
}

struct Install {
  fs::path program;
  std::unique_ptr<Transport> transport = MakeTransport();
  UpdaterContext context;
};

Install MakeInstall(const std::string& name, const test::SigningKey& key, const std::string& version) {
  Install install;
  install.program = test::TempDir(name) / "program";
  test::WriteBytes(install.program / "eatlead.exe", Bytes("exe " + version));
  test::WriteBytes(install.program / "rexbase.dll", Bytes("same dll"));
  test::WriteBytes(install.program / "old.dll", Bytes("dropped in 0.2"));
  // The player's things, which no update may touch.
  test::WriteBytes(install.program / "game" / "default.xex", Bytes("game data"));
  test::WriteBytes(install.program / "user" / "save.dat", Bytes("save"));
  test::WriteBytes(install.program / "eatlead.toml", Bytes("[eatlead]\nfps = 60\n"));
  install.context.program_dir = install.program;
  install.context.key = *MinisignPublicKey::Parse(key.PublicKeyText());
  install.context.transport = install.transport.get();
  install.context.current = *Version::Parse(version);
  return install;
}

Files V2Files() {
  return {{"eatlead.exe", Bytes("exe 0.2.0")},
          {"rexbase.dll", Bytes("same dll")},
          {"new/helper.dll", Bytes("added in 0.2")}};
}

bool Unchanged(const Install& install) {
  return Text(test::ReadBytes(install.program / "game" / "default.xex")) == "game data" &&
         Text(test::ReadBytes(install.program / "user" / "save.dat")) == "save" &&
         Text(test::ReadBytes(install.program / "eatlead.toml")) == "[eatlead]\nfps = 60\n";
}

}  // namespace

TEST(semver_ordering) {
  const auto v = [](const char* text) { return *Version::Parse(text); };
  CHECK(v("1.0.0") > v("0.9.9"));
  CHECK(v("0.10.0") > v("0.9.0"));
  CHECK(v("1.0.0") > v("1.0.0-beta.2"));
  CHECK(v("1.0.0-beta.10") > v("1.0.0-beta.2"));
  CHECK(v("1.0.0-beta") < v("1.0.0-beta.1"));
  CHECK(v("1.0.0-alpha") < v("1.0.0-beta"));
  CHECK(v("1.0.0-1") < v("1.0.0-alpha"));
  CHECK(v("v1.2.3") == v("1.2.3+build.5"));
  CHECK_EQ(v("1.2.3-rc.1").ToString(), std::string("1.2.3-rc.1"));
  for (const char* bad : {"1.2", "1.2.3.4", "01.2.3", "1.2.3-", "a.b.c", "1.2.3-be$ta", ""}) {
    CHECK(!Version::Parse(bad));
  }
}

TEST(minisign_verifies_and_rejects_tampering) {
  const auto key = test::SigningKey::Make(7);
  const auto public_key = *MinisignPublicKey::Parse(key.PublicKeyText());
  const std::string message = "the release manifest";
  const std::string signature = key.Sign(message);
  const auto verify = [&](const std::string& msg, const std::string& sig, const MinisignPublicKey& pk) {
    return MinisignVerify(pk, std::span(reinterpret_cast<const uint8_t*>(msg.data()), msg.size()), sig);
  };
  auto ok = verify(message, signature, public_key);
  CHECK(ok.has_value());
  CHECK(ok && ok->trusted_comment.find("file:update.toml") != std::string::npos);
  CHECK(!verify(message + " ", signature, public_key));  // Altered file.
  CHECK(!verify(message, signature, *MinisignPublicKey::Parse(test::SigningKey::Make(8).PublicKeyText())));
  // Altered trusted comment.
  std::string comment = signature;
  comment.replace(comment.find("timestamp:0"), 11, "timestamp:9");
  CHECK(!verify(message, comment, public_key));
  // Flipped signature bit.
  std::string flipped = signature;
  const size_t line = flipped.find('\n') + 20;
  flipped[line] = flipped[line] == 'A' ? 'B' : 'A';
  CHECK(!verify(message, flipped, public_key));
  CHECK(!verify(message, "garbage", public_key));
  CHECK(!MinisignPublicKey::Parse("RWQ"));
}

TEST(minisign_matches_the_real_tool) {
  // Produced by minisign 2.0.0 (see tests/vectors/minisign/README.md).
  const fs::path dir = fs::path(EATLEAD_TEST_VECTORS) / "minisign";
  const auto key = MinisignPublicKey::Parse(Text(test::ReadBytes(dir / "test.pub")));
  CHECK(key.has_value());
  if (!key) return;
  const auto message = test::ReadBytes(dir / "message.txt");
  for (const char* sig : {"message.txt.minisig", "message.txt.legacy.minisig"}) {
    const auto result = MinisignVerify(*key, message, Text(test::ReadBytes(dir / sig)));
    CHECK(result.has_value());
  }
  auto tampered = message;
  tampered.push_back('!');
  CHECK(!MinisignVerify(*key, tampered, Text(test::ReadBytes(dir / "message.txt.minisig"))));
}

TEST(release_key_compiled_in_is_release_minisign_pub) {
  // The key every build trusts for updates is the committed release/minisign.pub, an Ed25519 key
  // (Parse refuses others), not the all-zero key a build without it falls back to.
  const fs::path file = EATLEAD_RELEASE_KEY_FILE;
  CHECK(fs::exists(file));
  const auto committed = MinisignPublicKey::Parse(Text(test::ReadBytes(file)));
  CHECK(committed.has_value());
  if (!committed) return;
  CHECK(ReleaseKey().key_id == committed->key_id && ReleaseKey().key == committed->key);
  CHECK(ReleaseKey().key != decltype(ReleaseKey().key){});
}

TEST(update_paths_are_confined) {
  for (const char* good : {"eatlead.exe", "rexbase.dll", "data/shaders/list.xpso", "fixes/a.bin"}) {
    CHECK(IsAllowedUpdatePath(good));
  }
  for (const char* bad : {"../evil.exe", "a/../../evil", "/etc/passwd", "C:/Windows/x.dll", "a\\b.dll",
                          "game/default.xex", "GAME/Maps/a.map", "game", "user/save.dat", "mods/x",
                          "cache/x", "logs/x", ".update/journal.toml", "eatlead.toml", "Install.toml",
                          "portable.txt", "", "a//b", "dir/", "con.", "x\x01y"}) {
    CHECK(!IsAllowedUpdatePath(bad));
  }
}

TEST(update_manifest_rejects_dangerous_entries_even_when_signed) {
  const std::string base =
      "[update]\nschema = 1\nversion = \"0.2.0\"\n"
      "[package]\nurl = \"p.zip\"\nsize = 1\nsha256 = \"" + std::string(64, 'a') + "\"\n";
  const std::string file = "[[file]]\npath = \"eatlead.exe\"\nsize = 1\nsha256 = \"" + std::string(64, 'b') + "\"\n";
  CHECK(UpdateManifest::Parse(base + file).has_value());
  CHECK(!UpdateManifest::Parse(base));  // No files.
  CHECK(!UpdateManifest::Parse(base + "[[file]]\npath = \"game/default.xex\"\nsize = 1\nsha256 = \"" +
                               std::string(64, 'b') + "\"\n"));
  CHECK(!UpdateManifest::Parse(base + file + "[remove]\npaths = [\"user/save.dat\"]\n"));
  std::string elsewhere = base + file;
  elsewhere.replace(elsewhere.find("p.zip"), 5, "https://evil.example/p.zip");
  CHECK(!UpdateManifest::Parse(elsewhere));
  std::string traversal = base + file;
  traversal.replace(traversal.find("p.zip"), 5, "../p.zip");
  CHECK(!UpdateManifest::Parse(traversal));
}

TEST(update_check_download_apply_and_rollback) {
  const auto key = test::SigningKey::Make(1);
  Install install = MakeInstall("update_flow", key, "0.1.0");
  const fs::path feed = install.program.parent_path() / "feed";
  PublishRelease(feed, key, "0.2.0", V2Files(), {"old.dll"});

  // Check.
  CheckResult check = CheckForUpdate(install.context, FileUrl(feed), false);
  CHECK(check.status == CheckStatus::kAvailable);
  CHECK(check.manifest && check.manifest->version.ToString() == "0.2.0");

  // Download and stage.
  uint64_t last_progress = 0;
  auto staged = DownloadAndStage(install.context, check, [&](uint64_t done, uint64_t) {
    last_progress = done;
    return true;
  });
  CHECK(staged.has_value());
  CHECK(last_progress == check.manifest->package_size);
  CHECK(Text(test::ReadBytes(install.program / "eatlead.exe")) == "exe 0.1.0");  // Nothing swapped yet.

  // Apply.
  auto applied = ApplyStaged(install.context, *check.manifest);
  CHECK(applied.has_value());
  CHECK(Text(test::ReadBytes(install.program / "eatlead.exe")) == "exe 0.2.0");
  CHECK(Text(test::ReadBytes(install.program / "new" / "helper.dll")) == "added in 0.2");
  CHECK(!fs::exists(install.program / "old.dll"));
  CHECK(!fs::exists(install.program / "portable.txt"));  // Packaged, but not part of the update.
  CHECK(Unchanged(install));

  // The new version starts: first boot, then healthy.
  install.context.current = *Version::Parse("0.2.0");
  CHECK(FinishPending(install.context).state == StartupState::kFinishedSwap);
  MarkHealthy(install.context);
  CHECK(FinishPending(install.context).state == StartupState::kNone);
  std::string previous;
  CHECK(CanRollback(install.context, &previous) && previous == "0.1.0");

  // Already up to date now.
  CHECK(CheckForUpdate(install.context, FileUrl(feed), false).status == CheckStatus::kUpToDate);

  // Roll back.
  CHECK(Rollback(install.context).has_value());
  CHECK(Text(test::ReadBytes(install.program / "eatlead.exe")) == "exe 0.1.0");
  CHECK(Text(test::ReadBytes(install.program / "old.dll")) == "dropped in 0.2");
  CHECK(!fs::exists(install.program / "new" / "helper.dll"));
  CHECK(Unchanged(install));
  CHECK(!CanRollback(install.context));
}

TEST(update_refuses_tampered_releases) {
  const auto key = test::SigningKey::Make(2);
  Install install = MakeInstall("update_tamper", key, "0.1.0");
  const fs::path feed = install.program.parent_path() / "feed";
  PublishRelease(feed, key, "0.2.0", V2Files());

  // A manifest edited after signing.
  const std::string original = Text(test::ReadBytes(feed / "update.toml"));
  std::string edited = original;
  edited.replace(edited.find("0.2.0"), 5, "0.9.0");
  test::WriteBytes(feed / "update.toml", Bytes(edited));
  CHECK(CheckForUpdate(install.context, FileUrl(feed), false).status == CheckStatus::kError);
  test::WriteBytes(feed / "update.toml", Bytes(original));

  // Signed by someone else.
  const auto other = test::SigningKey::Make(3);
  test::WriteBytes(feed / "update.toml.minisig", Bytes(other.Sign(original)));
  const CheckResult wrong_key = CheckForUpdate(install.context, FileUrl(feed), false);
  CHECK(wrong_key.status == CheckStatus::kError);
  CHECK(wrong_key.error.find("different key") != std::string::npos);
  test::WriteBytes(feed / "update.toml.minisig", Bytes(key.Sign(original)));

  // The zip swapped for another one after signing.
  CheckResult check = CheckForUpdate(install.context, FileUrl(feed), false);
  CHECK(check.status == CheckStatus::kAvailable);
  const fs::path zip = feed / check.manifest->package_url;
  auto evil = V2Files();
  evil["eatlead.exe"] = Bytes("malware!!");
  test::WriteBytes(zip, test::BuildZip(evil));
  CHECK(!DownloadAndStage(install.context, check, {}).has_value());
  CHECK(Text(test::ReadBytes(install.program / "eatlead.exe")) == "exe 0.1.0");

  // No release key compiled in: nothing is trusted.
  UpdaterContext keyless = install.context;
  keyless.key = {};
  const CheckResult no_key = CheckForUpdate(keyless, FileUrl(feed), false);
  CHECK(no_key.status == CheckStatus::kError);
  CHECK(no_key.error.find("no release key") != std::string::npos);
}

TEST(update_refuses_a_package_whose_files_differ_from_the_manifest) {
  const auto key = test::SigningKey::Make(4);
  Install install = MakeInstall("update_files", key, "0.1.0");
  const fs::path feed = install.program.parent_path() / "feed";
  UpdateManifest manifest = PublishRelease(feed, key, "0.2.0", V2Files());
  // Re-sign a manifest whose package hash matches, but one file's hash doesn't.
  manifest.files[0].sha256[0] ^= 1;
  const std::string text = manifest.Serialize();
  test::WriteBytes(feed / "update.toml", Bytes(text));
  test::WriteBytes(feed / "update.toml.minisig", Bytes(key.Sign(text)));
  CheckResult check = CheckForUpdate(install.context, FileUrl(feed), false);
  CHECK(check.status == CheckStatus::kAvailable);
  auto staged = DownloadAndStage(install.context, check, {});
  CHECK(!staged.has_value());
  CHECK(!staged.has_value() && staged.error().find("checksum") != std::string::npos);
}

TEST(update_versions_channels_and_min_from) {
  const auto key = test::SigningKey::Make(5);
  Install install = MakeInstall("update_versions", key, "0.2.0");
  const fs::path feed = install.program.parent_path() / "feed";
  // An older signed manifest replayed: not offered.
  PublishRelease(feed, key, "0.1.0", V2Files());
  CHECK(CheckForUpdate(install.context, FileUrl(feed), false).status == CheckStatus::kUpToDate);
  // A beta: only when prereleases are allowed.
  PublishRelease(feed, key, "0.3.0-beta.1", V2Files());
  CHECK(CheckForUpdate(install.context, FileUrl(feed), false).status == CheckStatus::kUpToDate);
  CHECK(CheckForUpdate(install.context, FileUrl(feed), true).status == CheckStatus::kAvailable);
  // A release that needs a newer starting point.
  PublishRelease(feed, key, "1.0.0", V2Files(), {}, "0.5.0");
  CHECK(CheckForUpdate(install.context, FileUrl(feed), false).status == CheckStatus::kTooOld);
  // A missing feed is an error, not a crash.
  CHECK(CheckForUpdate(install.context, FileUrl(feed / "nope"), false).status == CheckStatus::kError);
}

TEST(update_failure_mid_swap_puts_everything_back) {
  const auto key = test::SigningKey::Make(6);
  Install install = MakeInstall("update_midswap", key, "0.1.0");
  const fs::path feed = install.program.parent_path() / "feed";
  PublishRelease(feed, key, "0.2.0", V2Files(), {"old.dll"});
  CheckResult check = CheckForUpdate(install.context, FileUrl(feed), false);
  CHECK(DownloadAndStage(install.context, check, {}).has_value());
  // Make the second file impossible to replace, after eatlead.exe has already been swapped (files
  // apply in manifest order): another program holds the old one.
  const fs::path held = install.program / "new" / "helper.dll";
  test::WriteBytes(held, Bytes("helper 0.1"));
  std::expected<void, std::string> applied;
  {
    test::PinnedFile pin(held);
    CHECK(pin.Pinned());
    applied = ApplyStaged(install.context, *check.manifest);
  }
  CHECK(!applied.has_value());
  CHECK(Text(test::ReadBytes(held)) == "helper 0.1");
  CHECK(Text(test::ReadBytes(install.program / "eatlead.exe")) == "exe 0.1.0");
  CHECK(Text(test::ReadBytes(install.program / "old.dll")) == "dropped in 0.2");
  CHECK(Unchanged(install));
  CHECK(FinishPending(install.context).state == StartupState::kNone);
}

TEST(update_crash_mid_swap_is_undone_at_the_next_start) {
  const auto key = test::SigningKey::Make(9);
  Install install = MakeInstall("update_crash", key, "0.1.0");
  const fs::path feed = install.program.parent_path() / "feed";
  PublishRelease(feed, key, "0.2.0", V2Files(), {"old.dll"});
  CheckResult check = CheckForUpdate(install.context, FileUrl(feed), false);
  CHECK(DownloadAndStage(install.context, check, {}).has_value());
  CHECK(ApplyStaged(install.context, *check.manifest).has_value());
  // Rewind the journal to "swapping", as if the power went out before the swap was recorded done.
  const fs::path journal = install.context.JournalPath();
  std::string text = Text(test::ReadBytes(journal));
  text.replace(text.find("state = 'swapped'"), 17, "state = 'swapping'");
  test::WriteBytes(journal, Bytes(text));
  const StartupReport report = FinishPending(install.context);
  CHECK(report.state == StartupState::kRecovered);
  CHECK(Text(test::ReadBytes(install.program / "eatlead.exe")) == "exe 0.1.0");
  CHECK(Text(test::ReadBytes(install.program / "old.dll")) == "dropped in 0.2");
  CHECK(!fs::exists(install.program / "new" / "helper.dll"));
  CHECK(Unchanged(install));
}

TEST(update_new_version_that_keeps_crashing_offers_rollback) {
  const auto key = test::SigningKey::Make(10);
  Install install = MakeInstall("update_bootloop", key, "0.1.0");
  const fs::path feed = install.program.parent_path() / "feed";
  PublishRelease(feed, key, "0.2.0", V2Files());
  CheckResult check = CheckForUpdate(install.context, FileUrl(feed), false);
  CHECK(DownloadAndStage(install.context, check, {}).has_value());
  CHECK(ApplyStaged(install.context, *check.manifest).has_value());
  install.context.current = *Version::Parse("0.2.0");
  CHECK(FinishPending(install.context).state == StartupState::kFinishedSwap);  // Boot 1 dies...
  CHECK(FinishPending(install.context).state == StartupState::kVerifying);     // Boot 2 dies...
  CHECK(FinishPending(install.context).state == StartupState::kSuggestRollback);
  CHECK(CanRollback(install.context));
  CHECK(Rollback(install.context).has_value());
  CHECK(Text(test::ReadBytes(install.program / "eatlead.exe")) == "exe 0.1.0");
}

TEST(update_without_keeping_a_backup) {
  const auto key = test::SigningKey::Make(11);
  Install install = MakeInstall("update_nobackup", key, "0.1.0");
  const fs::path feed = install.program.parent_path() / "feed";
  PublishRelease(feed, key, "0.2.0", V2Files());
  CheckResult check = CheckForUpdate(install.context, FileUrl(feed), false);
  CHECK(DownloadAndStage(install.context, check, {}).has_value());
  CHECK(ApplyStaged(install.context, *check.manifest).has_value());
  install.context.current = *Version::Parse("0.2.0");
  FinishPending(install.context);
  MarkHealthy(install.context, false);
  CHECK(!CanRollback(install.context));
  CHECK(!fs::exists(install.context.StateDir() / "backup"));
}

TEST(update_journal_naming_protected_paths_is_ignored) {
  const auto key = test::SigningKey::Make(12);
  Install install = MakeInstall("update_badjournal", key, "0.1.0");
  // A journal claiming an interrupted swap of the game data: recovery must not act on it.
  test::WriteBytes(install.context.JournalPath(),
                   Bytes("state = 'swapping'\nfrom = '0.1.0'\nto = '0.2.0'\nboots = 0\n"
                         "[[step]]\npath = 'game/default.xex'\nkind = 'add'\n"));
  CHECK(FinishPending(install.context).state == StartupState::kNone);
  CHECK(Unchanged(install));
  CHECK(!CanRollback(install.context));
}

TEST(update_refuses_a_modified_package_even_if_its_files_match) {
  const auto key = test::SigningKey::Make(13);
  Install install = MakeInstall("update_repack", key, "0.1.0");
  const fs::path feed = install.program.parent_path() / "feed";
  PublishRelease(feed, key, "0.2.0", V2Files());
  CheckResult check = CheckForUpdate(install.context, FileUrl(feed), false);
  // Same files, plus something extra: the package is not the one that was signed.
  auto repacked = V2Files();
  repacked["extra.dll"] = Bytes("smuggled");
  test::WriteBytes(feed / check.manifest->package_url, test::BuildZip(repacked));
  auto staged = DownloadAndStage(install.context, check, {});
  CHECK(!staged.has_value());
  CHECK(!staged.has_value() && staged.error().find("signed checksum") != std::string::npos);
}

TEST(update_refuses_a_package_missing_a_listed_file) {
  const auto key = test::SigningKey::Make(14);
  Install install = MakeInstall("update_missing", key, "0.1.0");
  const fs::path feed = install.program.parent_path() / "feed";
  UpdateManifest manifest = PublishRelease(feed, key, "0.2.0", V2Files());
  // A signed manifest that lists one more file than the (correctly hashed) zip holds.
  manifest.files.push_back({"missing.dll", 3, HashSha256(Bytes("abc"))});
  const std::string text = manifest.Serialize();
  test::WriteBytes(feed / "update.toml", Bytes(text));
  test::WriteBytes(feed / "update.toml.minisig", Bytes(key.Sign(text)));
  CheckResult check = CheckForUpdate(install.context, FileUrl(feed), false);
  auto staged = DownloadAndStage(install.context, check, {});
  CHECK(!staged.has_value());
  CHECK(!staged.has_value() && staged.error().find("missing") != std::string::npos);
}

// Updater review fixes (notes/review-updater.md) ---------------------------------------------------

namespace {

struct PowerCut {};

/** Install 0.1.0, stage 0.2.0 (replace the exe, add a DLL, keep one, remove one). */
Install StagedUpdate(const std::string& name, const test::SigningKey& key, CheckResult* check) {
  Install install = MakeInstall(name, key, "0.1.0");
  const fs::path feed = install.program.parent_path() / "feed";
  PublishRelease(feed, key, "0.2.0", V2Files(), {"old.dll"});
  *check = CheckForUpdate(install.context, FileUrl(feed), false);
  CHECK(check->status == CheckStatus::kAvailable);
  CHECK(DownloadAndStage(install.context, *check, {}).has_value());
  return install;
}

bool IsVersion1(const Install& install) {
  return Text(test::ReadBytes(install.program / "eatlead.exe")) == "exe 0.1.0" &&
         Text(test::ReadBytes(install.program / "rexbase.dll")) == "same dll" &&
         Text(test::ReadBytes(install.program / "old.dll")) == "dropped in 0.2" &&
         !fs::exists(install.program / "new" / "helper.dll");
}

}  // namespace

TEST(updater_v1_power_cut_after_any_move_recovers_the_old_version) {
  const auto key = test::SigningKey::Make(20);
  // Every individual move of the swap, in the order ApplyStaged makes them.
  const std::vector<std::pair<std::string, std::string>> cuts = {
      {"backup", "eatlead.exe"}, {"place", "eatlead.exe"}, {"place", "new/helper.dll"}, {"remove", "old.dll"}};
  int index = 0;
  for (const auto& [what, path] : cuts) {
    CheckResult check;
    Install install = StagedUpdate("v1_cut" + std::to_string(index++), key, &check);
    install.context.after_move = [&, what = what, path = path](std::string_view done, const std::string& file) {
      if (done == what && file == path) throw PowerCut{};
    };
    bool cut = false;
    try {
      (void)ApplyStaged(install.context, *check.manifest);
    } catch (const PowerCut&) {
      cut = true;
    }
    CHECK(cut);
    // The next start (still the old exe, or what's on disk) recovers.
    install.context.after_move = {};
    const StartupReport report = FinishPending(install.context);
    CHECK(report.state == StartupState::kRecovered);
    CHECK(IsVersion1(install));
    CHECK(Unchanged(install));
    // Recovering again is harmless.
    CHECK(FinishPending(install.context).state == StartupState::kNone);
    CHECK(IsVersion1(install));
    if (!IsVersion1(install)) std::fprintf(stderr, "  after cut at %s %s\n", what.c_str(), path.c_str());
  }
}

TEST(updater_v1_a_failed_rollback_step_never_loses_the_file) {
  // Undo of a replace whose backup is missing (the cut came before the first move) leaves the
  // file alone instead of discarding it.
  const auto key = test::SigningKey::Make(21);
  CheckResult check;
  Install install = StagedUpdate("v1_nobackup", key, &check);
  // Simulate "journaled, nothing moved yet": cut at the very first move, then put the file back
  // as if that move had never happened.
  install.context.after_move = [](std::string_view done, const std::string& file) {
    if (done == "backup" && file == "eatlead.exe") throw PowerCut{};
  };
  try {
    (void)ApplyStaged(install.context, *check.manifest);
  } catch (const PowerCut&) {
  }
  fs::rename(install.program / ".update" / "backup" / "eatlead.exe", install.program / "eatlead.exe");
  install.context.after_move = {};
  CHECK(FinishPending(install.context).state == StartupState::kRecovered);
  CHECK(IsVersion1(install));
}

TEST(updater_v2_a_same_size_package_with_other_bytes_is_refused) {
  const auto key = test::SigningKey::Make(22);
  Install install = MakeInstall("v2", key, "0.1.0");
  const fs::path feed = install.program.parent_path() / "feed";
  PublishRelease(feed, key, "0.2.0", V2Files());
  CheckResult check = CheckForUpdate(install.context, FileUrl(feed), false);
  // Same size, same files inside, different bytes: the first entry's modification time.
  const fs::path zip = feed / check.manifest->package_url;
  auto bytes = test::ReadBytes(zip);
  CHECK(bytes.size() > 30 && bytes[0] == 'P' && bytes[1] == 'K' && bytes[2] == 3 && bytes[3] == 4);
  bytes[10] ^= 0x01;
  test::WriteBytes(zip, bytes);
  auto staged = DownloadAndStage(install.context, check, {});
  CHECK(!staged.has_value());
  CHECK(!staged.has_value() && staged.error().find("signed checksum") != std::string::npos);
}

TEST(updater_v3_no_cached_offer_when_checks_are_off) {
  CachedCheck found;
  found.available = true;
  found.version = "0.4.0";
  CHECK(ShouldOfferCachedUpdate(found, true, ""));
  CHECK(!ShouldOfferCachedUpdate(found, false, ""));  // The player turned update checks off.
  CHECK(!ShouldOfferCachedUpdate(found, true, "0.4.0"));
  CHECK(!ShouldOfferCachedUpdate(std::nullopt, true, ""));
  found.available = false;
  CHECK(!ShouldOfferCachedUpdate(found, true, ""));
}

TEST(updater_v4_cancelling_never_swaps) {
  const auto key = test::SigningKey::Make(23);
  Install install = MakeInstall("v4", key, "0.1.0");
  const fs::path feed = install.program.parent_path() / "feed";
  PublishRelease(feed, key, "0.2.0", V2Files(), {"old.dll"});
  CheckResult check = CheckForUpdate(install.context, FileUrl(feed), false);
  // Cancelled while downloading (the window closed).
  std::atomic<bool> cancel{false};
  UpdateRun run = DownloadAndApply(install.context, check, cancel, [&](uint64_t, uint64_t) { cancel = true; });
  CHECK(run.outcome == UpdateOutcome::kCancelled);
  CHECK(IsVersion1(install));
  CHECK(!fs::exists(install.context.JournalPath()));
  // Not cancelled: applied.
  std::atomic<bool> go{false};
  run = DownloadAndApply(install.context, check, go, {});
  CHECK(run.outcome == UpdateOutcome::kApplied);
  CHECK(Text(test::ReadBytes(install.program / "eatlead.exe")) == "exe 0.2.0");
}

TEST(updater_v5_staged_files_are_rehashed_before_the_swap) {
  const auto key = test::SigningKey::Make(24);
  CheckResult check;
  Install install = StagedUpdate("v5", key, &check);
  // Same size, different bytes, after staging checked it.
  const fs::path staged = install.program / ".update" / "staged" / "0.2.0" / "eatlead.exe";
  test::WriteBytes(staged, Bytes("exe 6.6.6"));
  auto applied = ApplyStaged(install.context, *check.manifest);
  CHECK(!applied.has_value());
  CHECK(IsVersion1(install));
}

TEST(updater_v6_no_checks_without_a_valid_version) {
  const auto key = test::SigningKey::Make(25);
  Install install = MakeInstall("v6", key, "0.1.0");
  const fs::path feed = install.program.parent_path() / "feed";
  PublishRelease(feed, key, "0.2.0", V2Files());
  install.context.current = Version{};  // What an unparsable EATLEAD_VERSION used to become.
  const CheckResult check = CheckForUpdate(install.context, FileUrl(feed), false);
  CHECK(check.status == CheckStatus::kError);
  CHECK(check.error.find("valid version") != std::string::npos);
}

TEST(updater_v7_short_names_and_devices_are_refused) {
  for (const char* bad : {"GAME~1/default.xex", "PROGRA~1/x.dll", "con", "nul.dll", "data/aux.txt", "LPT1"}) {
    CHECK(!IsAllowedUpdatePath(bad));
  }
  CHECK(IsAllowedUpdatePath("eatlead.exe"));
  CHECK(IsAllowedUpdatePath("data/shaders~list.bin"));  // A tilde not followed by a digit is fine.
}

TEST(updater_q1_no_swap_while_an_old_backup_remains) {
  const auto key = test::SigningKey::Make(26);
  CheckResult check;
  Install install = StagedUpdate("q1", key, &check);
  // A stale backup from an earlier update that can't be removed: another program holds it open.
  const fs::path stale = install.program / ".update" / "backup" / "locked";
  test::WriteBytes(stale / "eatlead.exe", Bytes("exe 0.0.9"));
  test::WriteBytes(install.program / ".update" / "backup" / "eatlead.exe", Bytes("exe 0.0.9"));
  std::expected<void, std::string> applied;
  {
    test::PinnedFile pin(stale / "eatlead.exe");
    CHECK(pin.Pinned());
    applied = ApplyStaged(install.context, *check.manifest);
  }
  CHECK(!applied.has_value());
  CHECK(!applied.has_value() && applied.error().find("backup") != std::string::npos);
  CHECK(IsVersion1(install));
  // Nothing was journaled, so a recovery has nothing to "restore".
  CHECK(FinishPending(install.context).state == StartupState::kNone);
  CHECK(IsVersion1(install));
}

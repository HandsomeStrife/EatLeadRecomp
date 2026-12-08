// eatlead launcher tests - preparing shaders: shaders.state stamps, the pipeline list merge, the
// .xsh rebuild, the cache lock, the job and the wizard page (notes/precompile-interface.md §13).
// The "shaders" are pseudo-random bytes from the fake game: no game data anywhere.

#include <algorithm>
#include <chrono>
#include <optional>
#include <set>
#include <thread>

#include "core/game_source.h"
#include "core/hash.h"
#include "core/shader_cache.h"
#include "core/shader_prep_job.h"
#include "core/shader_state.h"
#include "core/wizard_model.h"
#include "fixtures.h"

#define TOML_EXCEPTIONS 0
#include "toml.hpp"
#include "wizard_util.h"

using namespace eatlead::launcher;
using Clock = std::chrono::steady_clock;

namespace {

constexpr uint32_t kDxrt = 0x54525844;
constexpr uint32_t kDxro = 0x4F525844;
constexpr uint32_t kD3D12Version = 0x20261127;

void Le64(std::vector<uint8_t>& out, size_t at, uint64_t v) {
  for (int i = 0; i < 8; ++i) out[at + i] = uint8_t(v >> (8 * i));
}

/** A stored D3D12 pipeline: its description names these shaders; seed varies the render state. */
PipelineRecord Pipeline(uint64_t vs, uint64_t ps, uint32_t seed, size_t record_bytes = 72) {
  std::vector<uint8_t> bytes(record_bytes);
  const std::vector<uint8_t> state = test::Pattern(record_bytes - 40, seed);
  std::copy(state.begin(), state.end(), bytes.begin() + 40);
  Le64(bytes, 8, vs);
  Le64(bytes, 16, seed);  // vertex shader modification
  Le64(bytes, 24, ps);
  Le64(bytes, 32, 0);
  Le64(bytes, 0, HashXxh3_64(std::span(bytes).subspan(8)));
  return {bytes};
}

std::vector<uint8_t> List(const std::vector<PipelineRecord>& records, uint32_t api = kDxrt,
                          uint32_t version = kD3D12Version) {
  PipelineList list;
  list.magic_api = api;
  list.version = version;
  list.records = records;
  return SerializePipelineList(list);
}

std::vector<PipelineRecord> ReadList(const fs::path& file) {
  return ParsePipelineList(test::ReadBytes(file)).records;
}

bool SameRecords(const std::vector<PipelineRecord>& a, const std::vector<PipelineRecord>& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (a[i].bytes != b[i].bytes) return false;
  }
  return true;
}

/** Shaders cut from the fake game's Maps/A.map (Pattern(10000, 2)), as a recipe tool would. */
struct FakeShaders {
  std::vector<uint8_t> map = test::Pattern(10000, 2);
  ShaderRecipe ps;  // byte-for-byte in the file
  ShaderRecipe vs;  // the file's bytes with two dwords patched (vertex fetch)

  FakeShaders() {
    ps.type = 1;
    ps.dword_count = 40;
    ps.path = "Maps/A.map";
    ps.byte_offset = 400;
    ps.ucode_hash = HashXxh3_64(std::span(map).subspan(400, 160));
    vs.type = 0;
    vs.dword_count = 30;
    vs.path = "Maps/A.map";
    vs.byte_offset = 1000;
    vs.xor_deltas = {{3, 0x11223344}, {4, 0x0000FF00}};
    std::vector<uint8_t> patched(map.begin() + 1000, map.begin() + 1120);
    for (const auto& [dword, value] : vs.xor_deltas) {
      uint32_t word;
      std::memcpy(&word, patched.data() + dword * 4, 4);
      word ^= value;
      std::memcpy(patched.data() + dword * 4, &word, 4);
    }
    vs.ucode_hash = HashXxh3_64(patched);
  }
};

/** The game folder, the program's shipped lists and a cache, for the job. */
struct PrepWorld {
  fs::path root;
  fs::path game;
  ShaderCachePaths paths;
  FakeShaders shaders;
  std::vector<PipelineRecord> shipped;  // rtv: 3 pipelines, 2 of them buildable from the recipes

  ShaderPrepPlan Plan() const {
    ShaderPrepPlan plan;
    plan.paths = paths;
    plan.kind = InstallKind::kFolder;
    plan.game_path = game;
    plan.game_manifest = "test-r1";
    plan.backend = ShaderBackend::kD3D12;
    plan.exe_version = "1.2.3";
    return plan;
  }
};

PrepWorld MakePrepWorld(const std::string& name) {
  PrepWorld w;
  w.root = test::TempDir("shaders_" + name);
  w.game = w.root / "game";
  for (const auto& [path, data] : test::FakeGame()) test::WriteBytes(w.game / path, data);
  w.paths = ShaderCachePathsFor(w.root / "program", w.root / "cache");
  test::WriteBytes(w.paths.shipped / kRecipesName, SerializeRecipes({w.shaders.ps, w.shaders.vs}));
  w.shipped = {Pipeline(w.shaders.vs.ucode_hash, w.shaders.ps.ucode_hash, 1),
               Pipeline(w.shaders.vs.ucode_hash, 0, 2),  // depth only
               Pipeline(0x1234, w.shaders.ps.ucode_hash, 3)};  // its VS has no recipe
  test::WriteBytes(w.paths.shipped / "445007EB.rtv.d3d12.xpso", List(w.shipped));
  return w;
}

ShaderPrepReport RunJob(ShaderPrepJob& job) {
  job.Start();
  const auto deadline = Clock::now() + std::chrono::seconds(20);
  while (!job.Finished() && Clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  return job.Report();
}

/** A one-shot gate a worker can wait on. */
struct Gate {
  std::atomic<bool> open{false};
  void Wait() const {
    while (!open) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
};

}  // namespace

// prepared.toml ----------------------------------------------------------------------------------

namespace {

/**
 * The runtime's reader, as on feature/precompile-runtime (a975549, core/precompile_model.cpp,
 * LoadPreparedSummary), copied line for line: this side's file must read right with it. Replace with
 * the real function once both are on one branch.
 */
struct RuntimePreparedSummary {
  std::string list_hash;
  uint32_t pipelines_usable = 0;
};
RuntimePreparedSummary RuntimeLoadPreparedSummary(const fs::path& file) {
  auto text = ReadTextFile(file, 1 << 20);
  if (!text) return {};
  toml::parse_result parsed = toml::parse(*text);
  if (!parsed) return {};
  const auto prepared = parsed.table()["prepared"];
  RuntimePreparedSummary summary;
  summary.list_hash = prepared["list_hash"].value_or(std::string());
  summary.pipelines_usable =
      static_cast<uint32_t>(std::max<int64_t>(0, prepared["pipelines_usable"].value_or(int64_t{0})));
  return summary;
}

PreparedStamp SomePrepared() {
  PreparedStamp prepared;
  prepared.exe_version = "1.2.3";
  prepared.backend = "d3d12";
  prepared.storage_version = kD3D12Version;
  prepared.list_hash = "0123456789abcdef";
  prepared.game_manifest = "test-r1";
  prepared.shaders_rebuilt = 412;
  prepared.shaders_dropped = 3;
  prepared.pipelines_usable = 3613;
  prepared.pipelines_usable_by_path = {{"rtv", 3613}, {"rov", 3500}};
  prepared.at = "2026-12-08T10:00:00Z";
  return prepared;
}

}  // namespace

TEST(shader_prepared_round_trips) {
  const fs::path file = test::TempDir("shader_prepared") / "prepared.toml";
  const PreparedStamp prepared = SomePrepared();
  CHECK(CommitFile(nullptr, file, prepared.ToToml()).has_value());
  const std::optional<PreparedStamp> loaded = PreparedStamp::Load(file);
  CHECK(loaded.has_value());
  if (!loaded) return;
  CHECK(PreparedIsCurrent(loaded, prepared));
  CHECK_EQ(loaded->shaders_rebuilt, uint64_t{412});
  CHECK_EQ(loaded->shaders_dropped, uint64_t{3});
  CHECK_EQ(loaded->pipelines_usable, uint64_t{3613});
  CHECK(loaded->pipelines_usable_by_path == prepared.pipelines_usable_by_path);
}

TEST(shader_prepared_is_what_the_runtime_reads) {
  // The contract (notes/precompile-interface.md, "Changes from the runtime implementation" 1):
  // <cache_root>/shaders/prepared.toml, a [prepared] table with version = 1, a string list_hash and an
  // integer pipelines_usable. warm.toml next to it is the runtime's alone.
  const ShaderCachePaths paths = ShaderCachePathsFor("/program", "/cache");
  CHECK(paths.Prepared() == fs::path("/cache") / "shaders" / "prepared.toml");
  const fs::path file = test::TempDir("shader_contract") / "prepared.toml";
  CHECK(CommitFile(nullptr, file, SomePrepared().ToToml()).has_value());
  const RuntimePreparedSummary read = RuntimeLoadPreparedSummary(file);
  CHECK_EQ(read.list_hash, std::string("0123456789abcdef"));
  CHECK_EQ(read.pipelines_usable, uint32_t{3613});
  const std::string text = [&] {
    auto bytes = test::ReadBytes(file);
    return std::string(bytes.begin(), bytes.end());
  }();
  CHECK(text.find("[prepared]") != std::string::npos);
  CHECK(text.find("[warm]") == std::string::npos);
  toml::parse_result parsed = toml::parse(text);
  CHECK(parsed && parsed.table()["prepared"]["version"].value_or(int64_t{0}) == 1);
}

TEST(shader_prepared_missing_damaged_or_other_version_is_stale) {
  const fs::path dir = test::TempDir("shader_prepared_bad");
  CHECK(!PreparedStamp::Load(dir / "none"));
  test::WriteBytes(dir / "bad", {'[', '[', 'x'});
  CHECK(!PreparedStamp::Load(dir / "bad"));
  const std::string other = "[prepared]\nversion = 2\nexe_version = \"1.2.3\"\n";
  test::WriteBytes(dir / "v2", {other.begin(), other.end()});
  CHECK(!PreparedStamp::Load(dir / "v2"));
  // The old single-file layout from before the contract changed doesn't count either.
  const std::string old = "version = 1\n[prepared]\nexe_version = \"1.2.3\"\n";
  test::WriteBytes(dir / "old", {old.begin(), old.end()});
  CHECK(!PreparedStamp::Load(dir / "old"));
  CHECK(!PreparedIsCurrent(std::nullopt, PreparedStamp{}));
}

TEST(shader_prepared_goes_stale_on_each_input) {
  const PreparedStamp now = SomePrepared();
  CHECK(PreparedIsCurrent(now, now));
  PreparedStamp counts = now;  // Counts and time aren't inputs.
  counts.shaders_rebuilt = 9;
  counts.pipelines_usable = 1;
  counts.at = "later";
  CHECK(PreparedIsCurrent(counts, now));
  const auto stale = [&](auto change) {
    PreparedStamp last = now;
    change(last);
    return !PreparedIsCurrent(last, now);
  };
  CHECK(stale([](PreparedStamp& p) { p.exe_version = "1.2.4"; }));
  CHECK(stale([](PreparedStamp& p) { p.backend = "vulkan"; }));
  CHECK(stale([](PreparedStamp& p) { p.storage_version = 1; }));
  CHECK(stale([](PreparedStamp& p) { p.list_hash = "bbb"; }));
  CHECK(stale([](PreparedStamp& p) { p.game_manifest = "other"; }));
}

// Pipeline lists -----------------------------------------------------------------------------------

TEST(shader_list_parse_matches_the_sdk_layout) {
  // Header: 'XEPS', the API, then the version big-endian (as the SDK's be_u32).
  const std::vector<uint8_t> bytes = List({Pipeline(1, 2, 1)});
  CHECK(bytes.size() == 12 + 72);
  CHECK(bytes[0] == 'X' && bytes[1] == 'E' && bytes[2] == 'P' && bytes[3] == 'S');
  CHECK(bytes[4] == 'D' && bytes[5] == 'X' && bytes[6] == 'R' && bytes[7] == 'T');
  CHECK(bytes[8] == 0x20 && bytes[9] == 0x26 && bytes[10] == 0x11 && bytes[11] == 0x27);
  const PipelineList list = ParsePipelineList(bytes);
  CHECK(list.header_ok && list.version == kD3D12Version && list.records.size() == 1);
  CHECK_EQ(std::string(list.format->path), std::string("rtv"));
  CHECK(list.records[0].VertexShader() == 1 && list.records[0].PixelShader() == 2);
}

TEST(shader_list_parse_cuts_at_the_first_bad_record) {
  std::vector<uint8_t> bytes = List({Pipeline(1, 2, 1), Pipeline(1, 2, 2), Pipeline(1, 2, 3), Pipeline(1, 2, 4)});
  bytes[12 + 72 * 2 + 50] ^= 1;
  CHECK_EQ(ParsePipelineList(bytes).records.size(), size_t{2});
  bytes.resize(bytes.size() - 5);  // and a torn last record
  CHECK_EQ(ParsePipelineList(bytes).records.size(), size_t{2});
}

TEST(shader_list_merge_is_a_union_without_duplicates) {
  const fs::path dir = test::TempDir("merge_union");
  const fs::path player = dir / "445007EB.rtv.d3d12.xpso";
  const PipelineRecord mine = Pipeline(7, 8, 70), both = Pipeline(1, 2, 10), shipped_only = Pipeline(3, 4, 30);
  test::WriteBytes(player, List({mine, both}));
  ListMergeResult result = MergePipelineList(List({both, shipped_only, shipped_only}), player);
  CHECK(!result.refused && result.error.empty() && result.written && !result.set_aside);
  CHECK_EQ(result.added, uint64_t{1});
  // The player's own records first, then what was new.
  CHECK(SameRecords(ReadList(player), {mine, both, shipped_only}));
  // Again: nothing new, so the file isn't rewritten.
  const auto before = fs::last_write_time(player);
  result = MergePipelineList(List({both, shipped_only}), player);
  CHECK(!result.written && result.added == 0 && result.records == 3);
  CHECK(fs::last_write_time(player) == before);
  CHECK(!fs::exists(dir / "445007EB.rtv.d3d12.xpso.old"));
}

TEST(shader_list_merge_with_no_player_file_copies_the_shipped_list) {
  const fs::path player = test::TempDir("merge_fresh") / "shareable" / "445007EB.rov.d3d12.xpso";
  const ListMergeResult result = MergePipelineList(List({Pipeline(1, 2, 1)}, kDxro), player);
  CHECK(result.written && result.path == "rov");
  CHECK_EQ(ReadList(player).size(), size_t{1});
}

TEST(shader_list_merge_drops_a_cut_off_tail_of_the_player_file) {
  const fs::path player = test::TempDir("merge_cut") / "445007EB.rtv.d3d12.xpso";
  std::vector<uint8_t> bytes = List({Pipeline(1, 2, 1), Pipeline(1, 2, 2)});
  bytes[12 + 72 + 60] ^= 1;
  test::WriteBytes(player, bytes);
  const ListMergeResult result = MergePipelineList(List({Pipeline(1, 2, 1)}), player);
  CHECK(result.written);
  CHECK(SameRecords(ReadList(player), {Pipeline(1, 2, 1)}));
  CHECK_EQ(test::ReadBytes(player).size(), size_t{12 + 72});
}

TEST(shader_list_merge_sets_an_old_format_player_file_aside) {
  const fs::path dir = test::TempDir("merge_old");
  const fs::path player = dir / "445007EB.rtv.d3d12.xpso";
  const std::vector<uint8_t> old = List({Pipeline(7, 8, 70)}, kDxrt, 0x20210425);
  test::WriteBytes(player, old);
  const ListMergeResult result = MergePipelineList(List({Pipeline(1, 2, 1)}), player);
  CHECK(result.set_aside && result.written);
  CHECK(test::ReadBytes(dir / "445007EB.rtv.d3d12.xpso.old") == old);  // kept, never just dropped
  CHECK(SameRecords(ReadList(player), {Pipeline(1, 2, 1)}));
  // A second set-aside replaces the older .old.
  const std::vector<uint8_t> older = List({Pipeline(9, 9, 90)}, kDxrt, 1);
  test::WriteBytes(player, older);
  CHECK(MergePipelineList(List({Pipeline(1, 2, 1)}), player).set_aside);
  CHECK(test::ReadBytes(dir / "445007EB.rtv.d3d12.xpso.old") == older);
}

TEST(shader_list_merge_refuses_a_wrong_version_shipped_list) {
  const fs::path player = test::TempDir("merge_refuse") / "445007EB.rtv.d3d12.xpso";
  const std::vector<uint8_t> mine = List({Pipeline(7, 8, 70)});
  test::WriteBytes(player, mine);
  ListMergeResult result = MergePipelineList(List({Pipeline(1, 2, 1)}, kDxrt, 0x20210425), player);
  CHECK(result.refused && !result.written && !result.set_aside);
  CHECK(test::ReadBytes(player) == mine);
  // Records that don't verify at the size this build knows: refused too, not guessed at.
  std::vector<uint8_t> odd = List({Pipeline(1, 2, 1, 76)});
  result = MergePipelineList(odd, player);
  CHECK(result.refused);
  CHECK(test::ReadBytes(player) == mine);
  // Not a list at all.
  result = MergePipelineList(std::vector<uint8_t>{1, 2, 3}, player);
  CHECK(result.refused);
  CHECK(test::ReadBytes(player) == mine);
}

TEST(shader_list_merge_commits_nothing_once_cancelled) {
  const fs::path dir = test::TempDir("merge_cancel");
  const fs::path player = dir / "445007EB.rtv.d3d12.xpso";
  const std::vector<uint8_t> old = List({Pipeline(7, 8, 70)}, kDxrt, 1);
  test::WriteBytes(player, old);
  CancelToken cancel;
  cancel.Cancel();
  const ListMergeResult result = MergePipelineList(List({Pipeline(1, 2, 1)}), player, &cancel);
  CHECK(!result.written && !result.set_aside);
  CHECK(test::ReadBytes(player) == old);
  CHECK(!fs::exists(dir / "445007EB.rtv.d3d12.xpso.old"));
  CHECK(!fs::exists(dir / "445007EB.rtv.d3d12.xpso.tmp"));
}

TEST(shader_skip_never_races_the_last_rename) {
  // Review R2: Skip lands while the job is committing its last file. Either the rename finishes
  // before Skip returns, or it never happens; it can never land after Skip, when the title may be
  // opening the storage.
  const fs::path dir = test::TempDir("merge_race");
  const fs::path player = dir / "445007EB.rtv.d3d12.xpso";
  const std::vector<uint8_t> old = List({Pipeline(7, 8, 70)}, kDxrt, 1);
  test::WriteBytes(player, old);
  CancelToken cancel;
  std::atomic<bool> committing{false};
  cancel.SetCommitHookForTesting([&] {
    committing = true;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));  // the rename, slowly
  });
  std::thread job([&] { (void)MergePipelineList(List({Pipeline(1, 2, 1)}), player, &cancel); });
  while (!committing) std::this_thread::yield();
  cancel.Cancel();  // Skip, mid-commit
  // When Skip returns the commit is complete (both the set-aside and the rename)...
  CHECK(fs::exists(dir / "445007EB.rtv.d3d12.xpso.old"));
  CHECK(SameRecords(ReadList(player), {Pipeline(1, 2, 1)}));
  job.join();
  // ...and nothing commits after it.
  cancel.SetCommitHookForTesting({});
  const auto before = test::ReadBytes(player);
  const ListMergeResult later = MergePipelineList(List({Pipeline(3, 4, 30)}), player, &cancel);
  CHECK(!later.written);
  CHECK(test::ReadBytes(player) == before);
  CHECK(!fs::exists(dir / "445007EB.rtv.d3d12.xpso.tmp"));
}

TEST(shader_list_merge_survives_a_temp_file_left_by_a_kill) {
  const fs::path dir = test::TempDir("merge_kill");
  const fs::path player = dir / "445007EB.rtv.d3d12.xpso";
  test::WriteBytes(player, List({Pipeline(7, 8, 70)}));
  // A kill between writing the temporary file and renaming it: the real file is still whole.
  test::WriteBytes(dir / "445007EB.rtv.d3d12.xpso.tmp", {1, 2, 3});
  CHECK_EQ(ReadList(player).size(), size_t{1});
  const ListMergeResult result = MergePipelineList(List({Pipeline(1, 2, 1)}), player);
  CHECK(result.written);
  CHECK(SameRecords(ReadList(player), {Pipeline(7, 8, 70), Pipeline(1, 2, 1)}));
  CHECK(!fs::exists(dir / "445007EB.rtv.d3d12.xpso.tmp"));
}

// Recipes and the .xsh -----------------------------------------------------------------------------

TEST(shader_recipes_round_trip_and_reject_damage) {
  FakeShaders s;
  ShaderRecipe xex = s.ps;
  xex.source = ShaderRecipe::Source::kXexImage;
  const std::vector<uint8_t> bytes = SerializeRecipes({s.ps, s.vs, xex});
  auto parsed = ParseRecipes(bytes);
  CHECK(parsed && parsed->size() == 3);
  CHECK((*parsed)[1].ucode_hash == s.vs.ucode_hash && (*parsed)[1].xor_deltas == s.vs.xor_deltas);
  CHECK((*parsed)[1].path == "Maps/A.map" && (*parsed)[1].byte_offset == 1000);
  CHECK((*parsed)[2].source == ShaderRecipe::Source::kXexImage);
  for (size_t cut : {size_t{3}, size_t{20}, bytes.size() - 1}) {
    CHECK(!ParseRecipes(std::span(bytes).first(cut)));
  }
  std::vector<uint8_t> versioned = bytes;
  versioned[4] = 2;
  CHECK(!ParseRecipes(versioned));
}

TEST(shader_rebuild_checks_every_shader_against_its_hash) {
  const fs::path root = test::TempDir("rebuild");
  for (const auto& [path, data] : test::FakeGame()) test::WriteBytes(root / "game" / path, data);
  auto source = FolderSource::Open(root / "game");
  CHECK(source.has_value());
  FakeShaders s;
  // Tried before the real ones, so a match by hash alone can't hide them.
  ShaderRecipe wrong = s.ps;  // bytes that aren't the shader it claims
  wrong.byte_offset = 404;
  ShaderRecipe missing = s.ps;
  missing.path = "Maps/none.map";
  missing.ucode_hash = 1;
  ShaderRecipe past_end = s.ps;
  past_end.byte_offset = 9990;
  past_end.ucode_hash = 2;
  ShaderRecipe xex = s.ps;
  xex.source = ShaderRecipe::Source::kXexImage;
  xex.ucode_hash = 3;
  ShaderRecipe bad_delta = s.vs;
  bad_delta.xor_deltas.push_back({30, 1});  // past the shader
  bad_delta.ucode_hash = 4;
  ShaderRecipe unpatched = s.vs;  // a vertex shader whose fetch patches weren't applied
  unpatched.xor_deltas.clear();
  const fs::path xsh = root / "cache" / "445007EB.xsh";
  int progress = 0;
  const ShaderRebuildResult result =
      RebuildShaderFile({wrong, unpatched, s.ps, s.vs, missing, past_end, xex, bad_delta}, source->get(), xsh,
                        ShaderBackend::kD3D12, nullptr, [&] { ++progress; });
  CHECK(result.error.empty() && result.written);
  CHECK_EQ(result.rebuilt, uint64_t{2});
  CHECK_EQ(result.dropped, uint64_t{6});
  CHECK_EQ(progress, 8);
  CHECK(result.shaders == std::set<uint64_t>({s.ps.ucode_hash, s.vs.ucode_hash}));
  // The layout the SDK reads: 'XESH', be_u32 version, then (hash, count | type << 31, ucode).
  const std::vector<uint8_t> bytes = test::ReadBytes(xsh);
  CHECK(bytes.size() == 8 + 12 + 160 + 12 + 120);
  CHECK(bytes[0] == 'X' && bytes[3] == 'H' && bytes[4] == 0x20 && bytes[5] == 0x20 && bytes[7] == 0x19);
  CHECK(bytes[8 + 8] == 40 && bytes[8 + 11] == 0x80);  // 40 dwords, pixel
  CHECK(std::equal(bytes.begin() + 20, bytes.begin() + 180, s.map.begin() + 400));
}

TEST(shader_rebuild_keeps_the_players_shaders_and_sets_old_files_aside) {
  const fs::path root = test::TempDir("rebuild_keep");
  for (const auto& [path, data] : test::FakeGame()) test::WriteBytes(root / "game" / path, data);
  auto source = FolderSource::Open(root / "game");
  FakeShaders s;
  const fs::path xsh = root / "cache" / "445007EB.xsh";
  CHECK(RebuildShaderFile({s.ps}, source->get(), xsh, ShaderBackend::kD3D12).written);
  const std::vector<uint8_t> with_ps = test::ReadBytes(xsh);
  // The player's file keeps what it had; only the new shader is appended.
  ShaderRebuildResult result = RebuildShaderFile({s.vs}, source->get(), xsh, ShaderBackend::kD3D12);
  CHECK(result.written && result.shaders.size() == 2);
  const std::vector<uint8_t> both = test::ReadBytes(xsh);
  CHECK(std::equal(with_ps.begin(), with_ps.end(), both.begin()));
  // Nothing new: not rewritten, and already-present shaders count as rebuilt.
  result = RebuildShaderFile({s.ps, s.vs}, nullptr, xsh, ShaderBackend::kD3D12);
  CHECK(!result.written && result.rebuilt == 2 && result.dropped == 0);
  // The Vulkan backend's .xsh version differs: the D3D12 file is set aside under its version.
  result = RebuildShaderFile({s.ps}, source->get(), xsh, ShaderBackend::kVulkan);
  CHECK(result.set_aside && !result.restored && result.written && result.shaders.size() == 1);
  CHECK(test::ReadBytes(SetAsideShaderFile(xsh, 0x20201219)) == both);
  CHECK(SetAsideShaderFile(xsh, 0x20201219).filename() == "445007EB.xsh.20201219.old");
  // Cancelled: nothing replaced, even when the cancel comes after the last shader was rebuilt.
  const std::vector<uint8_t> vk = test::ReadBytes(xsh);
  CancelToken cancelled;
  cancelled.Cancel();
  result = RebuildShaderFile({s.vs}, source->get(), xsh, ShaderBackend::kD3D12, &cancelled);
  CHECK(!result.written && !result.set_aside);
  CHECK(test::ReadBytes(xsh) == vk);
  CancelToken late;
  result = RebuildShaderFile({s.vs}, source->get(), xsh, ShaderBackend::kD3D12, &late, [&] { late.Cancel(); });
  CHECK(!result.written && !result.set_aside && !result.restored && !result.error.empty());
  CHECK(test::ReadBytes(xsh) == vk);
  CHECK(fs::exists(SetAsideShaderFile(xsh, 0x20201219)));  // not taken back by a cancelled run
}

TEST(shader_rebuild_switching_drivers_back_and_forth_loses_nothing) {
  // Review R3: a player who switches between D3D12 and Vulkan keeps each backend's discovered
  // shaders: each switch sets the other's file aside under its version and takes its own back.
  const fs::path root = test::TempDir("rebuild_switch");
  for (const auto& [path, data] : test::FakeGame()) test::WriteBytes(root / "game" / path, data);
  auto source = FolderSource::Open(root / "game");
  FakeShaders s;
  const fs::path xsh = root / "cache" / "445007EB.xsh";
  CHECK(RebuildShaderFile({s.ps, s.vs}, source->get(), xsh, ShaderBackend::kD3D12).written);
  const std::vector<uint8_t> d3d12 = test::ReadBytes(xsh);  // stands in for shaders met in play
  CHECK(RebuildShaderFile({s.ps}, source->get(), xsh, ShaderBackend::kVulkan).set_aside);
  const std::vector<uint8_t> vulkan = test::ReadBytes(xsh);
  // Back to D3D12, with recipes that only give one shader: the other comes back from the set-aside.
  ShaderRebuildResult back = RebuildShaderFile({s.ps}, source->get(), xsh, ShaderBackend::kD3D12);
  CHECK(back.set_aside && back.restored && back.written);
  CHECK(back.shaders == std::set<uint64_t>({s.ps.ucode_hash, s.vs.ucode_hash}));
  CHECK(test::ReadBytes(xsh) == d3d12);
  CHECK(!fs::exists(SetAsideShaderFile(xsh, 0x20201219)));  // it's the live file again
  CHECK(test::ReadBytes(SetAsideShaderFile(xsh, 0x20261017)) == vulkan);
  // And to Vulkan again.
  back = RebuildShaderFile({}, source->get(), xsh, ShaderBackend::kVulkan);
  CHECK(back.restored && test::ReadBytes(xsh) == vulkan);
  CHECK(test::ReadBytes(SetAsideShaderFile(xsh, 0x20201219)) == d3d12);
}

TEST(shader_usable_counts_pipelines_whose_shaders_are_all_there) {
  const std::vector<PipelineRecord> records = {Pipeline(1, 2, 1), Pipeline(1, 0, 2), Pipeline(1, 9, 3),
                                               Pipeline(9, 2, 4)};
  CHECK_EQ(CountUsable(records, {1, 2}), uint64_t{2});
  CHECK_EQ(CountUsable(records, {1}), uint64_t{1});
  CHECK_EQ(CountUsable(records, {}), uint64_t{0});
}

// The lock --------------------------------------------------------------------------------------

TEST(shader_cache_lock_admits_one_holder) {
  const fs::path file = test::TempDir("shader_lock") / "shaders" / ".prepare.lock";
  ShaderCacheLock first, second;
  CHECK(first.TryLock(file) && first.Held());
  CHECK(!second.TryLock(file) && !second.Held());
  first.Unlock();
  CHECK(second.TryLock(file));
  {
    ShaderCacheLock third;
    CHECK(!third.TryLock(file));
  }
  second.Unlock();
  {
    ShaderCacheLock scoped;
    CHECK(scoped.TryLock(file));
  }
  CHECK(first.TryLock(file));  // released by the scoped one going away
}

// The job ---------------------------------------------------------------------------------------

TEST(shader_job_prepares_and_stamps) {
  PrepWorld w = MakePrepWorld("job");
  // A Vulkan list too, every one of its pipelines usable: a D3D12 stamp must not count it.
  const FakeShaders& sh = w.shaders;
  test::WriteBytes(w.paths.shipped / "445007EB.fbo.vk.xpso",
                   List({Pipeline(sh.vs.ucode_hash, sh.ps.ucode_hash, 4, 68), Pipeline(sh.vs.ucode_hash, 0, 5, 68),
                         Pipeline(sh.vs.ucode_hash, sh.ps.ucode_hash, 6, 68)},
                        0, 0x20260228));
  const ShaderPrepPlan plan = w.Plan();
  CHECK(NeedsPreparation(plan));
  ShaderPrepJob job(plan);
  const ShaderPrepReport report = RunJob(job);
  CHECK(report.state == PrepState::kDone);
  CHECK_EQ(report.shaders_rebuilt, uint64_t{2});
  CHECK_EQ(report.lists_merged, uint64_t{2});
  CHECK_EQ(job.StepsDone(), job.StepsTotal());
  CHECK_EQ(job.StepsTotal(), uint64_t{4});
  CHECK(!NeedsPreparation(plan));
  const std::optional<PreparedStamp> prepared = PreparedStamp::Load(w.paths.Prepared());
  CHECK(prepared.has_value());
  if (!prepared) return;
  CHECK_EQ(prepared->backend, std::string("d3d12"));
  CHECK_EQ(prepared->pipelines_usable, uint64_t{2});  // rtv's, not the Vulkan list's 3
  CHECK(prepared->pipelines_usable_by_path == (std::map<std::string, uint64_t>{{"rtv", 2}}));
  CHECK_EQ(RuntimeLoadPreparedSummary(w.paths.Prepared()).pipelines_usable, uint32_t{2});
  CHECK(!fs::exists(w.paths.root / "shaders.state"));
  CHECK(!fs::exists(w.paths.root / "warm.toml"));  // the runtime's file: preparation never writes it
  CHECK(SameRecords(ReadList(w.paths.Shareable() / "445007EB.rtv.d3d12.xpso"), w.shipped));
  CHECK(report.Summary() == "2 shaders prepared.");
  // A new release's list, a new exe, another disc or another driver: prepare again.
  ShaderPrepPlan other = plan;
  other.exe_version = "1.2.4";
  CHECK(NeedsPreparation(other));
  other = plan;
  other.game_manifest = "test-r2";
  CHECK(NeedsPreparation(other));
  other = plan;
  other.backend = ShaderBackend::kVulkan;
  CHECK(NeedsPreparation(other));
  test::WriteBytes(w.paths.shipped / "445007EB.rov.d3d12.xpso", List({Pipeline(1, 2, 1)}, kDxro));
  CHECK(NeedsPreparation(plan));
}

TEST(shader_job_with_nothing_shipped_is_harmless) {
  PrepWorld w = MakePrepWorld("job_empty");
  fs::remove_all(w.paths.shipped);
  ShaderPrepJob job(w.Plan());
  const ShaderPrepReport report = RunJob(job);
  CHECK(report.state == PrepState::kDone);
  CHECK(report.Summary() == "Nothing to prepare.");
  CHECK(!fs::exists(w.paths.ShaderFile()));
  CHECK(!NeedsPreparation(w.Plan()));
}

TEST(shader_job_drops_what_the_game_files_cant_rebuild) {
  PrepWorld w = MakePrepWorld("job_damaged");
  test::WriteBytes(w.game / "Maps" / "A.map", test::Pattern(10000, 99));  // a damaged copy
  ShaderPrepJob job(w.Plan());
  const ShaderPrepReport report = RunJob(job);
  CHECK(report.state == PrepState::kDone);
  CHECK(report.shaders_rebuilt == 0 && report.shaders_dropped == 2);
  CHECK(report.Summary().find("2 skipped") != std::string::npos);
  const std::optional<PreparedStamp> prepared = PreparedStamp::Load(w.paths.Prepared());
  CHECK(prepared && prepared->pipelines_usable == 0);
  // So the runtime, creating nothing, still stamps warm.toml (W7): it reads 0 here.
  CHECK_EQ(RuntimeLoadPreparedSummary(w.paths.Prepared()).pipelines_usable, uint32_t{0});
}

TEST(shader_job_cancelled_stamps_nothing) {
  PrepWorld w = MakePrepWorld("job_cancel");
  const std::vector<uint8_t> mine = List({Pipeline(7, 8, 70)}, kDxrt, 1);
  test::WriteBytes(w.paths.Shareable() / "445007EB.rtv.d3d12.xpso", mine);
  ShaderPrepPlan plan = w.Plan();
  std::atomic<ShaderPrepJob*> self{nullptr};
  plan.after_step = [&] {
    if (ShaderPrepJob* job = self.load()) job->Cancel();
  };
  ShaderPrepJob job(plan);
  self = &job;
  const ShaderPrepReport report = RunJob(job);
  CHECK(report.state == PrepState::kCancelled);
  CHECK(!PreparedStamp::Load(w.paths.Prepared()));
  CHECK(NeedsPreparation(w.Plan()));
  CHECK(test::ReadBytes(w.paths.Shareable() / "445007EB.rtv.d3d12.xpso") == mine);
  CHECK(!fs::exists(w.paths.ShaderFile()));

  // Cancelled after the last step, with every file already in place: still no stamp.
  ShaderPrepPlan late = w.Plan();
  std::atomic<ShaderPrepJob*> late_self{nullptr};
  late.after_step = [&] {
    ShaderPrepJob* job = late_self.load();
    if (job && job->StepsDone() == job->StepsTotal()) job->Cancel();
  };
  ShaderPrepJob late_job(late);
  late_self = &late_job;
  CHECK(RunJob(late_job).state == PrepState::kCancelled);
  CHECK(fs::exists(w.paths.ShaderFile()));
  CHECK(!PreparedStamp::Load(w.paths.Prepared()));
  CHECK(NeedsPreparation(w.Plan()));
}

TEST(shader_job_failure_stamps_nothing) {
  {
    PrepWorld w = MakePrepWorld("job_fail");
    // The shareable folder can't be written: something else is in the way.
    test::WriteBytes(w.paths.Shareable(), {1});
    ShaderPrepJob job(w.Plan());
    const ShaderPrepReport report = RunJob(job);
    CHECK(report.state == PrepState::kFailed && !report.error.empty());
    CHECK(!report.Summary().empty());
    CHECK(NeedsPreparation(w.Plan()));
  }
  {
    // Only the .xsh can't be read (a folder in its place); the lists would merge fine.
    PrepWorld w = MakePrepWorld("job_fail_xsh");
    fs::create_directories(w.paths.ShaderFile());
    ShaderPrepJob job(w.Plan());
    CHECK(RunJob(job).state == PrepState::kFailed);
    CHECK(NeedsPreparation(w.Plan()));
  }
  {
    // Only a list can't be read; the .xsh rebuilds fine.
    PrepWorld w = MakePrepWorld("job_fail_list");
    fs::create_directories(w.paths.Shareable() / "445007EB.rtv.d3d12.xpso");
    ShaderPrepJob job(w.Plan());
    CHECK(RunJob(job).state == PrepState::kFailed);
    CHECK(fs::exists(w.paths.ShaderFile()));
    CHECK(NeedsPreparation(w.Plan()));
  }
}

TEST(shader_job_never_makes_anyone_wait) {
  PrepWorld w = MakePrepWorld("job_stall");
  auto gate = std::make_shared<Gate>();
  ShaderPrepPlan plan = w.Plan();
  plan.after_step = [gate] { gate->Wait(); };  // a read from a drive that stopped answering
  const auto start = Clock::now();
  {
    ShaderPrepJob job(plan);
    job.Start();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(!job.Finished());
  }
  CHECK(Clock::now() - start < std::chrono::seconds(2));
  // Once the drive answers, the abandoned worker stops without stamping.
  gate->open = true;
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  CHECK(!PreparedStamp::Load(w.paths.Prepared()));
}

// The wizard page -------------------------------------------------------------------------------

namespace {

struct PageWorld {
  test::FileMap files = test::FakeGame();
  DiscManifest manifest = test::ManifestFor(files);
  LauncherPaths paths;
  fs::path image;
  PrepWorld prep;
};

PageWorld MakePageWorld(const std::string& name) {
  PageWorld w;
  w.prep = MakePrepWorld("page_" + name);
  w.paths.exe_dir = w.prep.root / "program";
  w.paths.config_root = w.prep.root / "config";
  w.paths.local_root = w.prep.root / "local";
  w.image = w.prep.root / "downloads" / "Eat Lead.iso";
  test::WriteBytes(w.image, test::BuildXiso(w.files));
  return w;
}

void TickWhile(WizardModel& wizard, WizardPage from) {
  const auto deadline = Clock::now() + std::chrono::seconds(20);
  while (wizard.Page() == from && Clock::now() < deadline) {
    wizard.Tick();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

/** The launcher's planner: the cache paths, and the record the game will start from. */
WizardModel::ShaderPlanner Planner(const PageWorld& w, std::vector<InstallRecord>* asked,
                                   std::function<void()> after_step = {}) {
  return [&w, asked, after_step](const InstallRecord& record) -> std::optional<ShaderPrepPlan> {
    if (asked) asked->push_back(record);
    ShaderPrepPlan plan = w.prep.Plan();
    plan.kind = record.kind;
    plan.game_path = record.game_path;
    plan.game_manifest = record.manifest_id;
    plan.after_step = after_step;
    return plan;
  };
}

void InstallTo(WizardModel& wizard, const PageWorld& w) {
  wizard.SetFreeSpaceProvider({}, 0);
  wizard.PickSource(w.image);
  TickWhile(wizard, WizardPage::kChecking);
  CHECK(wizard.Page() == WizardPage::kOptions);
  test::PressInstall(wizard);
  TickWhile(wizard, WizardPage::kInstalling);
}

}  // namespace

TEST(shader_page_runs_between_installing_and_done) {
  PageWorld w = MakePageWorld("install");
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  std::vector<InstallRecord> asked;
  wizard.SetShaderPlanner(Planner(w, &asked));
  InstallTo(wizard, w);
  CHECK(wizard.Page() == WizardPage::kPreparingShaders);
  CHECK(wizard.Finish() == "The installation isn't finished.");  // no Play yet
  // The job reads the copy that was just made.
  CHECK(asked.size() == 1);
  if (asked.size() != 1) return;
  CHECK(asked[0].kind == InstallKind::kCopy && asked[0].game_path == wizard.EffectiveTarget());
  CHECK(asked[0].manifest_id == w.manifest.Id());
  TickWhile(wizard, WizardPage::kPreparingShaders);
  CHECK(wizard.Page() == WizardPage::kDone);
  CHECK(wizard.ShaderPrepAttempted());
  CHECK_EQ(wizard.ShaderPrepSummary(), std::string("2 shaders prepared."));
  CHECK(PreparedStamp::Load(w.prep.paths.Prepared()).has_value());
  CHECK(wizard.Finish().empty());
}

TEST(shader_page_is_skipped_without_a_plan) {
  PageWorld w = MakePageWorld("no_plan");
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  wizard.SetShaderPlanner([](const InstallRecord&) { return std::optional<ShaderPrepPlan>(); });
  InstallTo(wizard, w);
  CHECK(wizard.Page() == WizardPage::kDone);
  CHECK(!wizard.ShaderPrepAttempted());
}

TEST(shader_page_offers_skip_so_a_stall_never_traps_the_player) {
  PageWorld w = MakePageWorld("stall");
  auto gate = std::make_shared<Gate>();
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  wizard.SetShaderPlanner(Planner(w, nullptr, [gate] { gate->Wait(); }));
  InstallTo(wizard, w);
  CHECK(wizard.Page() == WizardPage::kPreparingShaders);
  const auto now = Clock::now();
  for (int i = 0; i < 20; ++i) wizard.Tick();
  CHECK(wizard.Page() == WizardPage::kPreparingShaders);
  // No Skip at first: the page normally takes a second or two...
  CHECK(!wizard.CanSkipShaderPrep(now));
  wizard.SkipShaderPrep(now);
  CHECK(wizard.Page() == WizardPage::kPreparingShaders);
  // ...but once it has run a while, Skip goes on to Done without waiting for the job.
  const auto later = now + kShaderPrepSkipAfter;
  CHECK(wizard.CanSkipShaderPrep(later));
  wizard.SkipShaderPrep(later);
  CHECK(wizard.Page() == WizardPage::kDone);
  CHECK(wizard.ShaderPrepAttempted());  // so the start doesn't run it again straight away
  CHECK(wizard.ShaderPrepSummary().find("Skipped") != std::string::npos);
  CHECK(!wizard.CanSkipShaderPrep(later));
  CHECK(wizard.Finish().empty());
  gate->open = true;
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  for (int i = 0; i < 5; ++i) wizard.Tick();
  CHECK(wizard.Page() == WizardPage::kDone);
  CHECK(!PreparedStamp::Load(w.prep.paths.Prepared()));  // the next start prepares again
}

TEST(shader_page_runs_after_a_verify_on_the_install_as_it_is) {
  PageWorld w = MakePageWorld("verify");
  InstallRecord record;
  record.kind = InstallKind::kFolder;
  record.game_path = w.prep.game;
  record.manifest_id = "installed-r0";  // what install.toml says, which the start compares against
  WizardModel wizard(w.manifest, w.paths, record, {});
  std::vector<InstallRecord> asked;
  wizard.SetShaderPlanner(Planner(w, &asked));
  wizard.BeginVerify(record);
  TickWhile(wizard, WizardPage::kChecking);
  TickWhile(wizard, WizardPage::kInstalling);
  if (wizard.Page() == WizardPage::kProblems) wizard.AcceptProblems();
  CHECK(wizard.Page() == WizardPage::kPreparingShaders);
  CHECK(asked.size() == 1);
  if (asked.size() != 1) return;
  // The install as it is, not a new record built from the verify.
  CHECK(asked[0].game_path == w.prep.game && asked[0].kind == InstallKind::kFolder);
  CHECK_EQ(asked[0].manifest_id, std::string("installed-r0"));
  TickWhile(wizard, WizardPage::kPreparingShaders);
  CHECK(wizard.Page() == WizardPage::kDone);
}

TEST(shader_page_runs_after_install_anyway) {
  PageWorld w = MakePageWorld("anyway");
  // A copy with one damaged file: the player chooses "Install anyway".
  fs::path folder = w.prep.root / "extracted";
  for (const auto& [path, data] : w.files) test::WriteBytes(folder / path, data);
  test::WriteBytes(folder / "Maps" / "B.map", {0x55});
  WizardModel wizard(w.manifest, w.paths, std::nullopt, {});
  wizard.SetShaderPlanner(Planner(w, nullptr));
  wizard.PickSource(folder);
  TickWhile(wizard, WizardPage::kChecking);
  CHECK(wizard.Page() == WizardPage::kOptions);
  test::PressInstall(wizard);
  TickWhile(wizard, WizardPage::kInstalling);
  CHECK(wizard.Page() == WizardPage::kProblems);
  wizard.AcceptProblems();
  CHECK(wizard.Page() == WizardPage::kPreparingShaders);
  TickWhile(wizard, WizardPage::kPreparingShaders);
  CHECK(wizard.Page() == WizardPage::kDone);
}

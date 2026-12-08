// eatlead launcher tests - preparing shaders: shaders.state stamps, the pipeline list merge, the
// .xsh rebuild, the cache lock, the job and the wizard page (notes/precompile-interface.md §13).
// The "shaders" are pseudo-random bytes from the fake game: no game data anywhere.

#include <chrono>
#include <thread>

#include "core/game_source.h"
#include "core/hash.h"
#include "core/shader_cache.h"
#include "core/shader_prep_job.h"
#include "core/shader_state.h"
#include "core/wizard_model.h"
#include "fixtures.h"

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

WarmStamp SomeWarm() {
  WarmStamp warm;
  warm.adapter = "Test GPU";
  warm.vendor_id = 0x10DE;
  warm.device_id = 0x2783;
  warm.driver_version = "32.0.15.6614";
  warm.render_path = "rtv";
  warm.resolution_scale = "1x1";
  warm.msaa = 1;
  warm.exe_version = "1.2.3";
  warm.list_hash = "abc";
  return warm;
}

/** A one-shot gate a worker can wait on. */
struct Gate {
  std::atomic<bool> open{false};
  void Wait() const {
    while (!open) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
};

}  // namespace

// shaders.state ----------------------------------------------------------------------------------

TEST(shader_state_round_trips_and_save_warm_keeps_prepared) {
  const fs::path file = test::TempDir("shader_state") / "shaders.state";
  ShaderState state;
  PreparedStamp prepared;
  prepared.exe_version = "1.2.3";
  prepared.storage_version = kD3D12Version;
  prepared.list_hash = "0123456789abcdef";
  prepared.game_manifest = "test-r1";
  prepared.shaders_rebuilt = 412;
  prepared.shaders_dropped = 3;
  prepared.pipelines_usable = {{"rtv", 3613}, {"rov", 0}};
  prepared.at = "2026-12-08T10:00:00Z";
  state.prepared = prepared;
  CHECK(state.Save(file).has_value());
  CHECK(SaveWarm(file, SomeWarm()).has_value());
  const ShaderState loaded = ShaderState::Load(file);
  CHECK(loaded.prepared && loaded.warm);
  CHECK(PreparedIsCurrent(loaded.prepared, prepared));
  CHECK_EQ(loaded.prepared->shaders_rebuilt, uint64_t{412});
  CHECK_EQ(loaded.prepared->shaders_dropped, uint64_t{3});
  CHECK(loaded.prepared->pipelines_usable == prepared.pipelines_usable);
  CHECK(ColdReasonFor(loaded.warm, SomeWarm()) == ColdReason::kWarm);
  CHECK_EQ(loaded.warm->adapter, std::string("Test GPU"));
}

TEST(shader_state_missing_or_damaged_is_stale) {
  const fs::path dir = test::TempDir("shader_state_bad");
  CHECK(!ShaderState::Load(dir / "none").prepared);
  test::WriteBytes(dir / "bad", {'[', '[', 'x'});
  CHECK(!ShaderState::Load(dir / "bad").prepared);
  const std::string other = "version = 2\n[prepared]\nexe_version = \"1.2.3\"\n";
  test::WriteBytes(dir / "v2", {other.begin(), other.end()});
  CHECK(!ShaderState::Load(dir / "v2").prepared);
  CHECK(!PreparedIsCurrent(std::nullopt, PreparedStamp{}));
}

TEST(shader_state_prepared_goes_stale_on_each_input) {
  PreparedStamp now;
  now.exe_version = "1.2.3";
  now.storage_version = kD3D12Version;
  now.list_hash = "aaa";
  now.game_manifest = "test-r1";
  CHECK(PreparedIsCurrent(now, now));
  PreparedStamp counts = now;  // Counts and time aren't inputs.
  counts.shaders_rebuilt = 9;
  counts.at = "later";
  CHECK(PreparedIsCurrent(counts, now));
  PreparedStamp a = now;
  a.exe_version = "1.2.4";
  CHECK(!PreparedIsCurrent(a, now));
  PreparedStamp b = now;
  b.list_hash = "bbb";
  CHECK(!PreparedIsCurrent(b, now));
  PreparedStamp c = now;
  c.storage_version = 1;
  CHECK(!PreparedIsCurrent(c, now));
  PreparedStamp d = now;
  d.game_manifest = "other";
  CHECK(!PreparedIsCurrent(d, now));
}

TEST(shader_state_each_warm_mismatch_gives_its_reason) {
  const WarmStamp now = SomeWarm();
  CHECK(ColdReasonFor(std::nullopt, now) == ColdReason::kFirstLaunch);
  CHECK(ColdReasonFor(now, now) == ColdReason::kWarm);
  WarmStamp counts = now;  // What the last compile counted doesn't matter.
  counts.pipelines = 3613;
  counts.compile_ms = 370;
  counts.adapter = "renamed";
  CHECK(ColdReasonFor(counts, now) == ColdReason::kWarm);
  const auto reason = [&](auto change) {
    WarmStamp last = now;
    change(last);
    return ColdReasonFor(last, now);
  };
  CHECK(reason([](WarmStamp& w) { w.exe_version = "1.2.2"; }) == ColdReason::kGameUpdated);
  CHECK(reason([](WarmStamp& w) { w.list_hash = "old"; }) == ColdReason::kGameUpdated);
  CHECK(reason([](WarmStamp& w) { w.vendor_id = 0x1002; }) == ColdReason::kNewGraphicsCard);
  CHECK(reason([](WarmStamp& w) { w.device_id = 1; }) == ColdReason::kNewGraphicsCard);
  CHECK(reason([](WarmStamp& w) { w.driver_version = "31.0"; }) == ColdReason::kDriverUpdated);
  CHECK(reason([](WarmStamp& w) { w.render_path = "rov"; }) == ColdReason::kSettingsChanged);
  CHECK(reason([](WarmStamp& w) { w.resolution_scale = "2x2"; }) == ColdReason::kSettingsChanged);
  CHECK(reason([](WarmStamp& w) { w.msaa = 4; }) == ColdReason::kSettingsChanged);
  // The first rule that matches wins.
  CHECK(reason([](WarmStamp& w) {
          w.exe_version = "0";
          w.vendor_id = 0;
          w.driver_version = "0";
        }) == ColdReason::kGameUpdated);
  CHECK(reason([](WarmStamp& w) {
          w.device_id = 0;
          w.driver_version = "0";
          w.msaa = 2;
        }) == ColdReason::kNewGraphicsCard);
  CHECK(reason([](WarmStamp& w) {
          w.driver_version = "0";
          w.msaa = 2;
        }) == ColdReason::kDriverUpdated);
  CHECK(!ColdReasonText(ColdReason::kFirstLaunch).empty());
}

TEST(shader_state_warm_is_written_only_on_done) {
  PreparedStamp prepared;
  prepared.pipelines_usable = {{"rtv", 3}, {"rov", 0}};
  // Before kDone (a quit during the screen): the old [warm] stays, so the next start is cold.
  CHECK(!ShouldWriteWarm({false, 3613, "rtv"}, prepared));
  CHECK(!ShouldWriteWarm({false, 0, "rtv"}, std::nullopt));
  // kDone, held or after a Skip.
  CHECK(ShouldWriteWarm({true, 3613, "rtv"}, prepared));
  // Nothing created although the cache had usable pipelines for that path: the SDK couldn't use it.
  CHECK(!ShouldWriteWarm({true, 0, "rtv"}, prepared));
  // Nothing created because nothing was usable: that is warm (W7), or every start would be cold.
  CHECK(ShouldWriteWarm({true, 0, "rov"}, prepared));
  CHECK(ShouldWriteWarm({true, 0, "fbo"}, prepared));
  CHECK(ShouldWriteWarm({true, 0, "rtv"}, std::nullopt));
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
  std::atomic<bool> cancel{true};
  const ListMergeResult result = MergePipelineList(List({Pipeline(1, 2, 1)}), player, &cancel);
  CHECK(!result.written && !result.set_aside);
  CHECK(test::ReadBytes(player) == old);
  CHECK(!fs::exists(dir / "445007EB.rtv.d3d12.xpso.old"));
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
  // The Vulkan backend's .xsh version differs: the D3D12 file is set aside, not lost.
  result = RebuildShaderFile({s.ps}, source->get(), xsh, ShaderBackend::kVulkan);
  CHECK(result.set_aside && result.written && result.shaders.size() == 1);
  CHECK(test::ReadBytes(root / "cache" / "445007EB.xsh.old") == both);
  // Cancelled: nothing replaced, even when the cancel comes after the last shader was rebuilt.
  const std::vector<uint8_t> vk = test::ReadBytes(xsh);
  std::atomic<bool> cancel{true};
  result = RebuildShaderFile({s.vs}, source->get(), xsh, ShaderBackend::kD3D12, &cancel);
  CHECK(!result.written && !result.set_aside);
  CHECK(test::ReadBytes(xsh) == vk);
  cancel = false;
  result = RebuildShaderFile({s.vs}, source->get(), xsh, ShaderBackend::kD3D12, &cancel, [&] { cancel = true; });
  CHECK(!result.written && !result.set_aside && !result.error.empty());
  CHECK(test::ReadBytes(xsh) == vk);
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
  const ShaderPrepPlan plan = w.Plan();
  CHECK(NeedsPreparation(plan));
  ShaderPrepJob job(plan);
  const ShaderPrepReport report = RunJob(job);
  CHECK(report.state == PrepState::kDone);
  CHECK_EQ(report.shaders_rebuilt, uint64_t{2});
  CHECK_EQ(report.lists_merged, uint64_t{1});
  CHECK_EQ(job.StepsDone(), job.StepsTotal());
  CHECK_EQ(job.StepsTotal(), uint64_t{3});
  CHECK(!NeedsPreparation(plan));
  const ShaderState state = ShaderState::Load(w.paths.State());
  CHECK(state.prepared && state.prepared->pipelines_usable.at("rtv") == 2);
  CHECK(SameRecords(ReadList(w.paths.Shareable() / "445007EB.rtv.d3d12.xpso"), w.shipped));
  CHECK(report.Summary() == "2 shaders prepared.");
  // A new release's list, a new exe or another disc: prepare again.
  ShaderPrepPlan other = plan;
  other.exe_version = "1.2.4";
  CHECK(NeedsPreparation(other));
  other = plan;
  other.game_manifest = "test-r2";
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
  const ShaderState state = ShaderState::Load(w.paths.State());
  CHECK(state.prepared && state.prepared->pipelines_usable.at("rtv") == 0);
  // So a launch that creates nothing still counts as warm (W7).
  CHECK(ShouldWriteWarm({true, 0, "rtv"}, state.prepared));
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
  CHECK(!ShaderState::Load(w.paths.State()).prepared);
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
  CHECK(!ShaderState::Load(w.paths.State()).prepared);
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
  CHECK(!ShaderState::Load(w.paths.State()).prepared);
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
  wizard.StartInstall();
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
  CHECK(ShaderState::Load(w.prep.paths.State()).prepared.has_value());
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
  CHECK(!ShaderState::Load(w.prep.paths.State()).prepared);  // the next start prepares again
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
  wizard.StartInstall();
  TickWhile(wizard, WizardPage::kInstalling);
  CHECK(wizard.Page() == WizardPage::kProblems);
  wizard.AcceptProblems();
  CHECK(wizard.Page() == WizardPage::kPreparingShaders);
  TickWhile(wizard, WizardPage::kPreparingShaders);
  CHECK(wizard.Page() == WizardPage::kDone);
}

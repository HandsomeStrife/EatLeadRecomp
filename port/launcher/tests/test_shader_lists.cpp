// eatlead launcher tests - building the shipped shader lists and recipes, and the release audit
// (core/shader_lists.h). The "game" is the synthetic FakeGame; no game data anywhere.

#include "test.h"

#include <cstring>
#include <map>
#include <set>

#include "core/game_source.h"
#include "core/hash.h"
#include "core/shader_cache.h"
#include "core/shader_lists.h"
#include "fixtures.h"

using namespace eatlead::launcher;

namespace {

constexpr uint32_t kDxrt = 0x54525844;
constexpr uint32_t kDxro = 0x4F525844;

uint32_t Version(uint32_t api) { return FindListFormat(api)->version; }

void PutLe(std::vector<uint8_t>& out, uint64_t v, int bytes) {
  for (int i = 0; i < bytes; ++i) out.push_back(uint8_t(v >> (8 * i)));
}

/** An .xsh as the SDK writes it: 'XESH', be_u32 version, then (hash, count | type << 31, ucode). */
std::vector<uint8_t> Xsh(const std::vector<std::pair<uint8_t, std::vector<uint8_t>>>& shaders) {
  std::vector<uint8_t> out;
  PutLe(out, kXshMagic, 4);
  for (uint8_t b : {0x20, 0x20, 0x12, 0x19}) out.push_back(b);
  for (const auto& [type, ucode] : shaders) {
    PutLe(out, HashXxh3_64(ucode), 8);
    PutLe(out, uint32_t(ucode.size() / 4) | uint32_t(type) << 31, 4);
    out.insert(out.end(), ucode.begin(), ucode.end());
  }
  return out;
}

/** A stored D3D12 pipeline naming these shaders. */
PipelineRecord Pipeline(uint64_t vs, uint64_t ps, uint32_t seed) {
  std::vector<uint8_t> bytes(72);
  const std::vector<uint8_t> state = test::Pattern(32, seed);
  std::copy(state.begin(), state.end(), bytes.begin() + 40);
  auto put = [&](size_t at, uint64_t v) {
    for (int i = 0; i < 8; ++i) bytes[at + i] = uint8_t(v >> (8 * i));
  };
  put(8, vs);
  put(16, seed);
  put(24, ps);
  put(0, HashXxh3_64(std::span(bytes).subspan(8)));
  return {bytes};
}

std::vector<uint8_t> List(const std::vector<PipelineRecord>& records, uint32_t api, uint32_t version) {
  PipelineList list;
  list.magic_api = api;
  list.version = version;
  list.records = records;
  return SerializePipelineList(list);
}

uint64_t Hash(const std::vector<uint8_t>& bytes) { return HashXxh3_64(bytes); }

/** The fake game, and shaders cut from its Maps/A.map (Pattern(10000, 2)) the way the game stores them. */
struct World {
  fs::path root;
  std::unique_ptr<GameSource> game;
  std::vector<uint8_t> map = test::Pattern(10000, 2);
  std::vector<uint8_t> ps;          // byte for byte at an odd offset
  std::vector<uint8_t> vs;          // the file's bytes with two fetch dwords patched
  std::vector<uint8_t> vs_far;      // patched in more than half its dwords: not taken
  std::vector<uint8_t> ps_patched;  // a pixel shader that differs: pixel shaders are never patched
  std::vector<uint8_t> nowhere = test::Pattern(64, 99);
  std::vector<uint8_t> in_xex;      // only in default.xex, which isn't searched

  explicit World(const std::string& name) : root(test::TempDir(name)) {
    test::FileMap files = test::FakeGame();
    for (const auto& [path, data] : files) test::WriteBytes(root / "game" / path, data);
    auto source = FolderSource::Open(root / "game");
    CHECK(source.has_value());
    game = std::move(*source);
    ps.assign(map.begin() + 401, map.begin() + 401 + 160);
    vs.assign(map.begin() + 2000, map.begin() + 2000 + 120);
    vs[13 * 4] ^= 0x5A;
    vs[14 * 4 + 2] ^= 0x01;
    vs_far.assign(map.begin() + 4000, map.begin() + 4000 + 40);
    for (size_t d = 4; d < 10; ++d) vs_far[d * 4] ^= 0xFF;
    ps_patched.assign(map.begin() + 6000, map.begin() + 6000 + 80);
    ps_patched[10 * 4] ^= 0x01;
    const std::vector<uint8_t>& xex = files.at("default.xex");
    in_xex.assign(xex.begin() + 4096, xex.begin() + 4096 + 64);
  }

  std::map<uint64_t, StoredShader> Shaders() const {
    std::map<uint64_t, StoredShader> out;
    for (const auto& [type, ucode] : std::vector<std::pair<uint8_t, std::vector<uint8_t>>>{
             {1, ps}, {0, vs}, {0, vs_far}, {1, ps_patched}, {1, nowhere}, {1, in_xex}}) {
      out[Hash(ucode)] = {type, ucode};
    }
    return out;
  }

  /** A play-test cache: the .xsh, a current D3D12 RTV list, and an RTV list of an older SDK. */
  std::vector<fs::path> Cache() const {
    const fs::path dir = root / "cache";
    test::WriteBytes(dir / "a" / "445007EB.xsh", Xsh({{1, ps}, {0, vs}, {1, nowhere}}));
    test::WriteBytes(dir / "b" / "445007EB.xsh", Xsh({{0, vs}, {0, vs_far}}));
    test::WriteBytes(dir / "a" / "445007EB.rtv.d3d12.xpso",
                     List({Pipeline(Hash(vs), Hash(ps), 1), Pipeline(Hash(vs), 0, 2),
                           Pipeline(Hash(vs), Hash(nowhere), 3)},
                          kDxrt, Version(kDxrt)));
    test::WriteBytes(dir / "b" / "445007EB.rtv.d3d12.xpso",
                     List({Pipeline(Hash(vs), Hash(ps), 1), Pipeline(Hash(vs_far), Hash(ps), 4),
                           Pipeline(Hash(vs), Hash(test::Pattern(64, 98)), 5)},
                          kDxrt, Version(kDxrt)));
    test::WriteBytes(dir / "c" / "445007EB.rtv.d3d12.xpso",
                     List({Pipeline(Hash(vs), Hash(ps), 6)}, kDxrt, Version(kDxrt) - 1));
    return {dir / "a" / "445007EB.xsh", dir / "b" / "445007EB.xsh", dir / "a" / "445007EB.rtv.d3d12.xpso",
            dir / "b" / "445007EB.rtv.d3d12.xpso", dir / "c" / "445007EB.rtv.d3d12.xpso"};
  }

  /** A stage with the built shader files in data/shaders and a program file. */
  fs::path Stage(const ShippedListsBuild& build) const {
    const fs::path stage = root / "stage";
    test::WriteBytes(stage / "eatlead.exe", test::Pattern(4096, 7));
    for (const auto& [name, bytes] : build.files) test::WriteBytes(stage / "data" / "shaders" / name, bytes);
    return stage;
  }
};

bool Has(const std::vector<std::string>& problems, const std::string& text) {
  for (const std::string& p : problems) {
    if (p.find(text) != std::string::npos) return true;
  }
  return false;
}

}  // namespace

TEST(shader_storage_reads_every_entry_up_to_a_damaged_one) {
  const std::vector<uint8_t> a = test::Pattern(40, 1), b = test::Pattern(80, 2), c = test::Pattern(16, 3);
  std::vector<uint8_t> bytes = Xsh({{1, a}, {0, b}, {1, c}});
  bytes[bytes.size() - 1] ^= 1;  // c's ucode no longer matches its hash
  std::map<uint64_t, StoredShader> out;
  CHECK_EQ(ReadShaderStorage(bytes, out).value_or(99), size_t{2});
  CHECK(out.size() == 2 && out.at(Hash(a)).type == 1 && out.at(Hash(b)).type == 0 && out.at(Hash(b)).ucode == b);
  CHECK(!ReadShaderStorage(test::Pattern(64, 4), out).has_value());
}

TEST(shader_recipes_are_found_exact_or_with_vertex_fetch_patches) {
  World w("lists_find");
  const RecipeSearch search = FindShaderRecipes(w.Shaders(), *w.game);
  std::map<uint64_t, ShaderRecipe> by_hash;
  for (const ShaderRecipe& r : search.recipes) by_hash[r.ucode_hash] = r;
  CHECK_EQ(by_hash.size(), size_t{2});
  const ShaderRecipe& ps = by_hash.at(Hash(w.ps));
  CHECK(ps.path == "Maps/A.map" && ps.byte_offset == 401 && ps.xor_deltas.empty() && ps.type == 1 &&
        ps.dword_count == 40);
  const ShaderRecipe& vs = by_hash.at(Hash(w.vs));
  CHECK(vs.byte_offset == 2000 && vs.type == 0 && vs.xor_deltas.size() == 2);
  CHECK(vs.xor_deltas[0].first == 13 && vs.xor_deltas[1].first == 14);
  // Too many patches, a patched pixel shader, nowhere, and only in the XEX: no recipe.
  const std::set<uint64_t> missing(search.not_found.begin(), search.not_found.end());
  CHECK(missing == std::set<uint64_t>({Hash(w.vs_far), Hash(w.ps_patched), Hash(w.nowhere), Hash(w.in_xex)}));
  // What the wizard does with them gives back the very shaders.
  const fs::path xsh = w.root / "rebuilt" / "445007EB.xsh";
  const ShaderRebuildResult rebuilt = RebuildShaderFile(search.recipes, w.game.get(), xsh, ShaderBackend::kD3D12);
  CHECK(rebuilt.written && rebuilt.rebuilt == 2 && rebuilt.dropped == 0);
  std::map<uint64_t, StoredShader> back;
  std::ignore = ReadShaderStorage(test::ReadBytes(xsh), back);
  CHECK(back.size() == 2 && back.at(Hash(w.vs)).ucode == w.vs && back.at(Hash(w.ps)).ucode == w.ps);
}

TEST(shipped_lists_keep_only_pipelines_whose_shaders_have_recipes) {
  World w("lists_build");
  const ShippedListsBuild build = BuildShippedLists(w.Cache(), *w.game);
  std::map<std::string, std::vector<uint8_t>> files(build.files.begin(), build.files.end());
  CHECK(files.size() == 2 && files.contains("445007EB.rtv.d3d12.xpso") && files.contains("recipes.bin"));
  CHECK_EQ(build.lists.size(), size_t{1});
  const ShippedListsBuild::ListStats& stats = build.lists[0];
  CHECK(stats.files == 2 && stats.older_files == 1 && stats.seen == 5);
  // Kept: (vs, ps) and (vs, none). Dropped: a pixel shader nowhere in the game, a vertex shader with
  // too many differences, and one no cache has.
  CHECK_EQ(stats.kept, size_t{2});
  const PipelineList list = ParsePipelineList(files.at("445007EB.rtv.d3d12.xpso"));
  CHECK(list.version == Version(kDxrt) && list.records.size() == 2);
  for (const PipelineRecord& record : list.records) CHECK(record.VertexShader() == Hash(w.vs));
  const auto recipes = ParseRecipes(files.at("recipes.bin"));
  CHECK(recipes.has_value() && recipes->size() == 2);  // only what a shipped pipeline uses
  CHECK_EQ(build.shaders_missing.size(), size_t{1});
  CHECK_EQ(build.shaders_not_found.size(), size_t{2});
}

TEST(shader_audit_passes_a_clean_release) {
  World w("lists_audit_ok");
  const fs::path stage = w.Stage(BuildShippedLists(w.Cache(), *w.game));
  CHECK(AuditShippedShaders(stage, w.game.get()).empty());
  CHECK(AuditShippedShaders(stage, nullptr).empty());
}

TEST(shader_audit_refuses_microcode_and_bad_lists) {
  World w("lists_audit_bad");
  const ShippedListsBuild build = BuildShippedLists(w.Cache(), *w.game);
  const fs::path stage = w.Stage(build);
  // An .xsh, by name and by magic.
  test::WriteBytes(stage / "445007EB.xsh", Xsh({{1, w.ps}}));
  test::WriteBytes(stage / "data" / "cache.bin", Xsh({{0, w.vs}}));
  // A 32-byte run of a shader hidden in a program file (only a scan with the game finds it).
  std::vector<uint8_t> dll = test::Pattern(3000, 8);
  std::copy(w.ps.begin() + 40, w.ps.begin() + 72, dll.begin() + 1234);
  test::WriteBytes(stage / "helper.dll", dll);
  std::vector<std::string> problems = AuditShippedShaders(stage, w.game.get());
  CHECK(Has(problems, "445007EB.xsh: shader microcode"));
  CHECK(Has(problems, "data/cache.bin: shader microcode"));
  CHECK(Has(problems, "helper.dll: contains shader microcode from the game (at byte 1234)"));
  CHECK(!Has(AuditShippedShaders(stage, nullptr), "helper.dll"));

  // Lists and recipes that aren't exactly what the port reads.
  World v("lists_audit_lists");
  const fs::path s2 = v.Stage(BuildShippedLists(v.Cache(), *v.game));
  const fs::path dir = s2 / "data" / "shaders";
  std::vector<uint8_t> list = test::ReadBytes(dir / "445007EB.rtv.d3d12.xpso");
  std::vector<uint8_t> junk = list;
  junk.push_back(0);
  test::WriteBytes(dir / "445007EB.rtv.d3d12.xpso", junk);
  CHECK(Has(AuditShippedShaders(s2, nullptr), "not exactly its verified records"));
  std::vector<uint8_t> old = list;
  old[11] ^= 1;  // the big-endian version's low byte
  test::WriteBytes(dir / "445007EB.rtv.d3d12.xpso", old);
  CHECK(Has(AuditShippedShaders(s2, nullptr), "the port expects"));
  test::WriteBytes(dir / "445007EB.rtv.d3d12.xpso", list);
  test::WriteBytes(dir / "445007EB.rov.d3d12.xpso", list);  // an RTV list under the ROV name
  CHECK(Has(AuditShippedShaders(s2, nullptr), "should be named 445007EB.rtv.d3d12.xpso"));
  fs::remove(dir / "445007EB.rov.d3d12.xpso");
  std::vector<uint8_t> recipes = test::ReadBytes(dir / "recipes.bin");
  recipes.push_back(7);
  test::WriteBytes(dir / "recipes.bin", recipes);
  CHECK(Has(AuditShippedShaders(s2, nullptr), "recipes.bin: doesn't read back"));
  // A recipe that no longer rebuilds from the game files.
  auto parsed = ParseRecipes(std::span(recipes).first(recipes.size() - 1));
  CHECK(parsed.has_value());
  (*parsed)[0].byte_offset += 4;
  const std::vector<uint8_t> moved = SerializeRecipes(*parsed);
  test::WriteBytes(dir / "recipes.bin", moved);
  CHECK(Has(AuditShippedShaders(s2, v.game.get()), "doesn't rebuild from the game files"));
  // A pipeline whose shader has no recipe.
  parsed->erase(parsed->begin());
  test::WriteBytes(dir / "recipes.bin", SerializeRecipes(*parsed));
  CHECK(Has(AuditShippedShaders(s2, nullptr), "name a shader with no recipe"));
  // Nothing shipped at all.
  fs::remove_all(dir);
  problems = AuditShippedShaders(s2, nullptr);
  CHECK(Has(problems, "no pipeline list") && Has(problems, "no recipes.bin"));
  (void)kDxro;
}

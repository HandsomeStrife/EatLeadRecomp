// eatlead launcher tests - building the shipped shader lists and recipes, and the release audit
// (core/shader_lists.h). The "game" is the synthetic FakeGame; no game data anywhere.

#include "test.h"

#include <cstring>
#include <format>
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
  std::vector<uint8_t> vs_many;     // patched in 11 of 40 dwords, over a quarter: not taken
  std::vector<uint8_t> ps_patched;  // a pixel shader that differs: pixel shaders are never patched
  std::vector<uint8_t> nowhere = test::Pattern(64, 99);
  std::vector<uint8_t> in_xex;      // only in default.xex, which isn't searched

  explicit World(const std::string& name) : root(test::TempDir(name)) {
    test::FileMap files = test::FakeGame();
    for (const auto& [path, data] : files) test::WriteBytes(root / "game" / path, data);
    test::WriteBytes(root / "game" / "Maps/Z.map", std::vector<uint8_t>(4096, 0));  // padding, as real files have
    auto source = FolderSource::Open(root / "game");
    CHECK(source.has_value());
    game = std::move(*source);
    ps.assign(map.begin() + 401, map.begin() + 401 + 160);
    vs.assign(map.begin() + 2000, map.begin() + 2000 + 120);
    vs[13 * 4] ^= 0x5A;
    vs[14 * 4 + 2] ^= 0x01;
    vs_far.assign(map.begin() + 4000, map.begin() + 4000 + 40);
    for (size_t d = 4; d < 10; ++d) vs_far[d * 4] ^= 0xFF;
    vs_many.assign(map.begin() + 5000, map.begin() + 5000 + 160);
    for (size_t d = 4; d < 15; ++d) vs_many[d * 4] ^= 0xFF;
    ps_patched.assign(map.begin() + 6000, map.begin() + 6000 + 80);
    ps_patched[10 * 4] ^= 0x01;
    const std::vector<uint8_t>& xex = files.at("default.xex");
    in_xex.assign(xex.begin() + 4096, xex.begin() + 4096 + 64);
  }

  std::map<uint64_t, StoredShader> Shaders() const {
    std::map<uint64_t, StoredShader> out;
    for (const auto& [type, ucode] : std::vector<std::pair<uint8_t, std::vector<uint8_t>>>{
             {1, ps}, {0, vs}, {0, vs_far}, {0, vs_many}, {1, ps_patched}, {1, nowhere}, {1, in_xex}}) {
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

/**
 * A recipe saying `ucode` lies in `file` (at `path`) at `offset`: every dword that differs becomes a
 * delta, as a forger or a broken generator would write it.
 */
ShaderRecipe Claim(const std::vector<uint8_t>& file, const std::string& path, size_t offset, uint8_t type,
                   const std::vector<uint8_t>& ucode) {
  ShaderRecipe recipe;
  recipe.ucode_hash = HashXxh3_64(ucode);
  recipe.type = type;
  recipe.dword_count = uint32_t(ucode.size() / 4);
  recipe.path = path;
  recipe.byte_offset = offset;
  for (size_t d = 0; d < ucode.size() / 4; ++d) {
    uint32_t a, b;
    std::memcpy(&a, file.data() + offset + d * 4, 4);
    std::memcpy(&b, ucode.data() + d * 4, 4);
    if (a != b) recipe.xor_deltas.emplace_back(uint32_t(d), a ^ b);
  }
  return recipe;
}

/** `dwords` dwords of Maps/A.map at `offset`, with the dwords from 4 on in `patched` flipped. */
std::vector<uint8_t> Patched(const World& w, size_t offset, size_t dwords, size_t patched) {
  std::vector<uint8_t> ucode(w.map.begin() + offset, w.map.begin() + offset + dwords * 4);
  for (size_t d = 4; d < 4 + patched; ++d) ucode[d * 4] ^= 0xA5;
  return ucode;
}

bool Parses(const ShaderRecipe& recipe) { return ParseRecipes(SerializeRecipes({recipe})).has_value(); }

/** Why ParseRecipes refuses a file holding just this recipe, or empty. */
std::string Refusal(const ShaderRecipe& recipe) {
  const auto parsed = ParseRecipes(SerializeRecipes({recipe}));
  return parsed ? std::string() : parsed.error();
}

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
  // Too many patches (over half, and over a quarter), a patched pixel shader, nowhere, and only in the XEX: no recipe.
  const std::set<uint64_t> missing(search.not_found.begin(), search.not_found.end());
  CHECK(missing == std::set<uint64_t>({Hash(w.nowhere), Hash(w.in_xex)}));
  // Found, but only past the delta limits: counted apart (review RS5), not as "nowhere".
  const std::set<uint64_t> over(search.over_limit.begin(), search.over_limit.end());
  CHECK(over == std::set<uint64_t>({Hash(w.vs_far), Hash(w.vs_many), Hash(w.ps_patched)}));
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
  CHECK(build.shaders_not_found == std::vector<uint64_t>{Hash(w.nowhere)});
  CHECK(build.shaders_over_limit == std::vector<uint64_t>{Hash(w.vs_far)});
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

// Review RS1: microcode stored as deltas -----------------------------------------------------------

TEST(shader_recipes_carry_only_a_few_vertex_fetch_deltas) {
  World w("lists_delta_limits");
  const std::string a = "Maps/A.map";
  // A quarter of the dwords is the limit (the shipped recipes reach 22%).
  CHECK(Parses(Claim(w.map, a, 2000, 0, Patched(w, 2000, 40, 10))));
  const ShaderRecipe over_quarter = Claim(w.map, a, 2000, 0, Patched(w, 2000, 40, 11));
  CHECK(Refusal(over_quarter).find("more than a quarter") != std::string::npos);
  // At most 32, however long the shader.
  CHECK(Parses(Claim(w.map, a, 1000, 0, Patched(w, 1000, 200, 32))));
  const ShaderRecipe over_count = Claim(w.map, a, 1000, 0, Patched(w, 1000, 200, 33));
  CHECK(Refusal(over_count).find("33 deltas, more than 32") != std::string::npos);
  // None on a pixel shader, not even one.
  CHECK(Parses(Claim(w.map, a, 3000, 1, Patched(w, 3000, 40, 0))));
  const ShaderRecipe pixel = Claim(w.map, a, 3000, 1, Patched(w, 3000, 40, 1));
  CHECK(Refusal(pixel).find("pixel shader") != std::string::npos);
  // One delta per dword, in order, and each one changes it (review RS4).
  const ShaderRecipe fine = Claim(w.map, a, 2000, 0, Patched(w, 2000, 40, 3));
  CHECK(Parses(fine));
  ShaderRecipe swapped = fine;
  std::swap(swapped.xor_deltas[0], swapped.xor_deltas[1]);
  CHECK(Refusal(swapped).find("not strictly increasing") != std::string::npos);
  ShaderRecipe zero = fine;
  zero.xor_deltas.emplace_back(30, 0);
  CHECK(Refusal(zero).find("a zero delta at dword 30") != std::string::npos);
}

TEST(shader_audit_refuses_microcode_stored_as_deltas) {
  World w("lists_audit_forged");
  const ShippedListsBuild build = BuildShippedLists(w.Cache(), *w.game);
  const fs::path stage = w.Stage(build);
  const fs::path dir = stage / "data" / "shaders";
  const std::vector<uint8_t> list = test::ReadBytes(dir / "445007EB.rtv.d3d12.xpso");
  const std::vector<uint8_t> recipes = test::ReadBytes(dir / "recipes.bin");
  CHECK(AuditShippedShaders(stage, w.game.get()).empty());
  const std::vector<uint8_t> zeros(4096, 0);
  // Ships the build plus `extra` recipes, each named by a pipeline in the slot its type says, or
  // as told.
  enum class Use { kByType, kVertex, kPixel, kBoth, kNone };
  const auto ship = [&](const std::vector<ShaderRecipe>& extra, Use use = Use::kByType) {
    std::vector<PipelineRecord> records = ParsePipelineList(list).records;
    std::vector<ShaderRecipe> all = ParseRecipes(recipes).value_or(std::vector<ShaderRecipe>{});
    for (const ShaderRecipe& recipe : extra) {
      const Use slot = use != Use::kByType ? use : recipe.type == 0 ? Use::kVertex : Use::kPixel;
      const auto seed = [&] { return uint32_t(100 + records.size()); };
      if (slot == Use::kVertex || slot == Use::kBoth) records.push_back(Pipeline(recipe.ucode_hash, Hash(w.ps), seed()));
      if (slot == Use::kPixel || slot == Use::kBoth) records.push_back(Pipeline(Hash(w.vs), recipe.ucode_hash, seed()));
      all.push_back(recipe);
    }
    test::WriteBytes(dir / "445007EB.rtv.d3d12.xpso", List(records, kDxrt, Version(kDxrt)));
    test::WriteBytes(dir / "recipes.bin", SerializeRecipes(all));
    return AuditShippedShaders(stage, w.game.get());
  };

  // The reviewer's forged file: a pixel shader claimed to lie over a run of zeros, every non-zero
  // dword stored as a delta. Over zeros each delta is the microcode, and the rebuilt shader hashes
  // right, so before RS1 the audit passed it.
  const std::vector<uint8_t> secret = test::Pattern(111 * 4, 77);
  const ShaderRecipe forged = Claim(zeros, "Maps/Z.map", 512, 1, secret);
  CHECK(forged.xor_deltas.size() > 100);
  CHECK(!Parses(forged));
  std::vector<std::string> problems = ship({forged});
  CHECK(Has(problems, "data/shaders/recipes.bin: recipe " + std::format("{:016x}", forged.ucode_hash)));
  // The same, but within every delta limit (a mostly-zero shader): the zero run alone refuses it.
  std::vector<uint8_t> sparse(160, 0);
  for (size_t d = 0; d < 40; d += 4) std::copy_n(secret.begin() + d * 4, 4, sparse.begin() + d * 4);
  const ShaderRecipe over_zeros = Claim(zeros, "Maps/Z.map", 512, 0, sparse);
  CHECK(Parses(over_zeros) && over_zeros.xor_deltas.size() == 10);
  CHECK(Has(ship({over_zeros}), "shader " + std::format("{:016x}", over_zeros.ucode_hash) + " lies over a run of zeros"));
  CHECK(ship({over_zeros}).size() == 1);
  // A recipe that rebuilds fine but no shipped pipeline uses: refused, with or without the game.
  const ShaderRecipe unused = Claim(w.map, "Maps/A.map", 3000, 1, Patched(w, 3000, 40, 0));
  problems = ship({unused}, Use::kNone);
  CHECK(problems.size() == 1 && Has(problems, std::format("shader {:016x} is used by no shipped pipeline",
                                                          unused.ucode_hash)));
  CHECK(Has(AuditShippedShaders(stage, nullptr), "used by no shipped pipeline"));
  // The same recipe named by a pipeline is fine: each refusal above is for its own reason.
  CHECK(ship({unused}).empty());

  // Review RS4, the reviewer's first forgery: a real vertex shader's recipe, with arbitrary dwords
  // added as pairs on one dword whose XOR cancels. It still rebuilds and hash-checks, within 32
  // deltas and a quarter, and the 32-byte scan can't see values stored 8 bytes apart.
  ShaderRecipe stacked = Claim(w.map, "Maps/A.map", 1000, 0, Patched(w, 1000, 200, 2));
  uint32_t cancel = 0;
  std::vector<std::pair<uint32_t, uint32_t>> smuggled;
  for (uint32_t i = 0; i < 11; ++i) {
    smuggled.emplace_back(0, 0x10203040u + i * 0x01010101u);
    cancel ^= smuggled.back().second;
  }
  smuggled.emplace_back(0, cancel);
  stacked.xor_deltas.insert(stacked.xor_deltas.begin(), smuggled.begin(), smuggled.end());
  CHECK(stacked.xor_deltas.size() == 14 && cancel != 0);
  CHECK(Refusal(stacked).find("not strictly increasing") != std::string::npos);
  problems = ship({stacked});
  CHECK(Has(problems, std::format("recipe {:016x}: delta indices not strictly increasing", stacked.ucode_hash)));

  // The reviewer's second forgery: a pixel shader labelled vertex, so the pixel-delta rule doesn't
  // apply. As reported (two cancelling deltas on one dword) and with real differences.
  ShaderRecipe relabelled = Claim(w.map, "Maps/A.map", 3000, 0, Patched(w, 3000, 40, 0));
  relabelled.xor_deltas = {{7, 0xDEADBEEF}, {7, 0xDEADBEEF}};
  CHECK(!ship({relabelled}, Use::kPixel).empty());
  const ShaderRecipe as_vertex = Claim(w.map, "Maps/A.map", 3000, 0, Patched(w, 3000, 40, 2));
  CHECK(Parses(as_vertex) && as_vertex.xor_deltas.size() == 2);
  problems = ship({as_vertex}, Use::kPixel);
  CHECK(problems.size() == 1 &&
        Has(problems, std::format("shader {:016x} is used as a pixel shader but its recipe says vertex",
                                  as_vertex.ucode_hash)));
  CHECK(Has(AuditShippedShaders(stage, nullptr), "its recipe says vertex"));
  // The other way round, and a shader used in both slots.
  const ShaderRecipe as_pixel = Claim(w.map, "Maps/A.map", 3000, 1, Patched(w, 3000, 40, 0));
  problems = ship({as_pixel}, Use::kVertex);
  CHECK(problems.size() == 1 && Has(problems, "is used as a vertex shader but its recipe says pixel"));
  problems = ship({as_pixel}, Use::kBoth);
  CHECK(problems.size() == 1 && Has(problems, "is used as both a vertex and a pixel shader"));
  // Each in the slot its type says is fine.
  CHECK(ship({as_vertex}).empty() && ship({as_pixel}).empty());
}

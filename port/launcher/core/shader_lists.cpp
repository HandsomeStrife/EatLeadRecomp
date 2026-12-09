// eatlead launcher - the shipped pipeline lists and recipes

#include "shader_lists.h"

#include <algorithm>
#include <bitset>
#include <cstring>
#include <format>
#include <memory>
#include <set>
#include <tuple>
#include <unordered_map>

#include "game_source.h"
#include "hash.h"

namespace eatlead::launcher {

namespace {

uint32_t Le32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return v;
}

uint64_t Le64(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return v;
}

std::string Hex(uint64_t v) { return std::format("{:016x}", v); }

bool IsXex(const std::string& path) {
  const std::string lower = ToLowerAscii(path);
  return lower.size() >= 4 && lower.compare(lower.size() - 4, 4, ".xex") == 0;
}

std::string ListName(const PipelineListFormat& format) {
  return std::format("{:08X}.{}.{}.xpso", kShaderTitleId, format.path, format.api);
}

/** Applies a recipe's deltas to bytes read at its offset; the result is what the wizard rebuilds. */
void ApplyDeltas(std::vector<uint8_t>& ucode, const ShaderRecipe& recipe) {
  for (const auto& [dword, value] : recipe.xor_deltas) {
    uint32_t word;
    std::memcpy(&word, ucode.data() + size_t(dword) * 4, 4);
    word ^= value;
    std::memcpy(ucode.data() + size_t(dword) * 4, &word, 4);
  }
}

/** The bytes a recipe points at in the game files, before its deltas; empty when they can't be read. */
std::vector<uint8_t> ReadRecipeRun(const ShaderRecipe& recipe, GameSource& game) {
  const SourceFile* file = recipe.source == ShaderRecipe::Source::kDiscFile ? game.Find(recipe.path) : nullptr;
  const uint64_t size = uint64_t(recipe.dword_count) * 4;
  if (!file || recipe.dword_count == 0 || recipe.byte_offset > file->size || size > file->size - recipe.byte_offset) {
    return {};
  }
  std::vector<uint8_t> run(size);
  if (!game.Read(*file, recipe.byte_offset, run.data(), run.size())) return {};
  return run;
}

/** Rebuilds one recipe from its run, exactly as RebuildShaderFile does; empty on failure. */
std::vector<uint8_t> Rebuild(const ShaderRecipe& recipe, std::vector<uint8_t> ucode) {
  if (ucode.empty()) return {};
  for (const auto& [dword, value] : recipe.xor_deltas) {
    if (dword >= recipe.dword_count) return {};
  }
  ApplyDeltas(ucode, recipe);
  if (HashXxh3_64(ucode) != recipe.ucode_hash) return {};
  return ucode;
}

std::vector<uint8_t> Rebuild(const ShaderRecipe& recipe, GameSource& game) {
  return Rebuild(recipe, ReadRecipeRun(recipe, game));
}

/** A cheap first test of an 8-byte key before the map lookup. */
class KeyFilter {
 public:
  void Add(uint64_t key) { bits_->set(Slot(key)); }
  bool MayContain(uint64_t key) const { return bits_->test(Slot(key)); }

 private:
  static size_t Slot(uint64_t key) { return size_t((key * 0x9E3779B97F4A7C15ull) >> 40); }
  std::unique_ptr<std::bitset<1u << 24>> bits_ = std::make_unique<std::bitset<1u << 24>>();
};

}  // namespace

std::expected<size_t, std::string> ReadShaderStorage(std::span<const uint8_t> bytes,
                                                     std::map<uint64_t, StoredShader>& out) {
  if (bytes.size() < kXshHeaderBytes || Le32(bytes.data()) != kXshMagic) return std::unexpected("not an .xsh");
  size_t at = kXshHeaderBytes;
  size_t read = 0;
  while (at + kShaderRecordHeaderBytes <= bytes.size()) {
    const uint64_t hash = Le64(bytes.data() + at);
    const uint32_t word = Le32(bytes.data() + at + 8);
    const size_t size = size_t(word & 0x7FFFFFFFu) * 4;
    at += kShaderRecordHeaderBytes;
    if (size == 0 || size > bytes.size() - at) break;
    const std::span<const uint8_t> ucode = bytes.subspan(at, size);
    if (HashXxh3_64(ucode) != hash) break;
    at += size;
    StoredShader& shader = out[hash];
    if (shader.ucode.empty()) {
      shader.type = uint8_t(word >> 31);
      shader.ucode.assign(ucode.begin(), ucode.end());
    }
    ++read;
  }
  return read;
}

RecipeSearch FindShaderRecipes(const std::map<uint64_t, StoredShader>& shaders, GameSource& game,
                               const std::function<void(const std::string&)>& on_file) {
  struct Best {
    ShaderRecipe recipe;
    size_t diffs = SIZE_MAX;
  };
  std::map<uint64_t, Best> best;
  std::set<uint64_t> over_limit;  // had a candidate the delta limits refused
  std::unordered_map<uint64_t, std::vector<uint64_t>> by_key;  // first 8 bytes -> shader hashes
  KeyFilter filter;
  size_t longest = 0;
  for (const auto& [hash, shader] : shaders) {
    if (shader.ucode.size() < 16) continue;
    const uint64_t key = Le64(shader.ucode.data());
    by_key[key].push_back(hash);
    filter.Add(key);
    longest = std::max(longest, shader.ucode.size());
  }

  constexpr size_t kChunk = size_t(64) << 20;
  std::vector<uint8_t> buffer;
  for (const SourceFile& file : game.Files()) {
    if (IsXex(file.path) || file.size < 16) continue;
    if (on_file) on_file(file.path);
    // Chunks overlap by the longest shader, so a shader across a boundary is seen whole once.
    for (uint64_t start = 0; start < file.size; start += kChunk) {
      const size_t length = size_t(std::min<uint64_t>(file.size - start, kChunk + longest));
      buffer.resize(length);
      if (!game.Read(file, start, buffer.data(), length)) break;
      const size_t positions = std::min<size_t>(length - 7, kChunk);
      for (size_t pos = 0; pos < positions && pos + 8 <= length; ++pos) {
        const uint64_t key = Le64(buffer.data() + pos);
        if (!filter.MayContain(key)) continue;
        const auto found = by_key.find(key);
        if (found == by_key.end()) continue;
        for (const uint64_t hash : found->second) {
          const StoredShader& shader = shaders.at(hash);
          const size_t size = shader.ucode.size();
          if (pos + size > length) continue;
          const uint8_t* here = buffer.data() + pos;
          if (std::memcmp(here, shader.ucode.data(), 16) != 0) continue;  // the first four dwords
          const size_t dwords = size / 4;
          std::vector<std::pair<uint32_t, uint32_t>> deltas;
          for (size_t d = 4; d < dwords; ++d) {
            const uint32_t disc = Le32(here + d * 4);
            const uint32_t stored = Le32(shader.ucode.data() + d * 4);
            if (disc != stored) deltas.emplace_back(uint32_t(d), disc ^ stored);
          }
          ShaderRecipe recipe;
          recipe.ucode_hash = hash;
          recipe.type = shader.type;
          recipe.source = ShaderRecipe::Source::kDiscFile;
          recipe.dword_count = uint32_t(dwords);
          recipe.path = file.path;
          recipe.byte_offset = start + pos;
          recipe.xor_deltas = std::move(deltas);
          // The same limits ParseRecipes enforces, so the audit never meets a recipe made here.
          if (!RecipeDeltaProblem(recipe).empty()) {
            over_limit.insert(hash);
            continue;
          }
          Best& current = best[hash];
          if (recipe.xor_deltas.size() >= current.diffs) continue;
          current.diffs = recipe.xor_deltas.size();
          current.recipe = std::move(recipe);
        }
      }
      if (start + kChunk >= file.size) break;
    }
  }

  RecipeSearch search;
  for (const auto& [hash, shader] : shaders) {
    const auto found = best.find(hash);
    if (found != best.end() && Rebuild(found->second.recipe, game) == shader.ucode) {
      search.recipes.push_back(found->second.recipe);
    } else if (found == best.end() && over_limit.contains(hash)) {
      search.over_limit.push_back(hash);
    } else {
      search.not_found.push_back(hash);
    }
  }
  return search;
}

ShippedListsBuild BuildShippedLists(const std::vector<fs::path>& cache_files, GameSource& game,
                                    const std::function<void(const std::string&)>& on_file) {
  ShippedListsBuild build;
  std::map<uint64_t, StoredShader> pool;
  struct Merged {
    const PipelineListFormat* format = nullptr;
    ShippedListsBuild::ListStats stats;
    std::map<uint64_t, PipelineRecord> records;  // by description hash
  };
  std::map<uint32_t, Merged> merged;  // by magic_api
  for (const PipelineListFormat& format : KnownListFormats()) {
    Merged& m = merged[format.magic_api];
    m.format = &format;
    m.stats.name = ListName(format);
  }
  for (const fs::path& file : cache_files) {
    auto bytes = ReadWholeFile(file, 1ull << 30);
    if (!bytes) continue;
    if (bytes->size() >= 4 && Le32(bytes->data()) == kXshMagic) {
      std::ignore = ReadShaderStorage(*bytes, pool);
      continue;
    }
    const PipelineList list = ParsePipelineList(*bytes);
    if (!list.header_ok || !list.format) continue;
    Merged& m = merged[list.magic_api];
    if (list.version != list.format->version) {
      ++m.stats.older_files;
      continue;
    }
    ++m.stats.files;
    for (const PipelineRecord& record : list.records) m.records.emplace(record.DescriptionHash(), record);
  }

  std::set<uint64_t> needed;
  for (const auto& [api, m] : merged) {
    for (const auto& [hash, record] : m.records) {
      needed.insert(record.VertexShader());
      if (record.PixelShader() != 0) needed.insert(record.PixelShader());
    }
  }
  build.shaders_needed = needed.size();
  std::map<uint64_t, StoredShader> wanted;
  for (const uint64_t hash : needed) {
    const auto found = pool.find(hash);
    if (found == pool.end()) {
      build.shaders_missing.push_back(hash);
    } else {
      wanted.emplace(hash, found->second);
    }
  }
  const RecipeSearch search = FindShaderRecipes(wanted, game, on_file);
  build.shaders_not_found = search.not_found;
  build.shaders_over_limit = search.over_limit;
  std::set<uint64_t> have;
  for (const ShaderRecipe& recipe : search.recipes) have.insert(recipe.ucode_hash);

  for (auto& [api, m] : merged) {
    m.stats.seen = m.records.size();
    PipelineList out;
    out.magic_api = api;
    out.version = m.format->version;
    for (const auto& [hash, record] : m.records) {
      if (have.contains(record.VertexShader()) && (record.PixelShader() == 0 || have.contains(record.PixelShader()))) {
        out.records.push_back(record);
      }
    }
    m.stats.kept = out.records.size();
    if (!out.records.empty()) build.files.emplace_back(m.stats.name, SerializePipelineList(out));
    if (m.stats.files || m.stats.older_files) build.lists.push_back(m.stats);
  }
  // Only the recipes a shipped pipeline uses.
  std::set<uint64_t> used;
  for (const auto& [name, bytes] : build.files) {
    for (const PipelineRecord& record : ParsePipelineList(bytes).records) {
      used.insert(record.VertexShader());
      if (record.PixelShader() != 0) used.insert(record.PixelShader());
    }
  }
  std::vector<ShaderRecipe> recipes;
  for (const ShaderRecipe& recipe : search.recipes) {
    if (used.contains(recipe.ucode_hash)) recipes.push_back(recipe);
  }
  build.recipes = recipes.size();
  if (!recipes.empty()) build.files.emplace_back(std::string(kRecipesName), SerializeRecipes(recipes));
  return build;
}

std::vector<std::string> AuditShippedShaders(const fs::path& stage, GameSource* game) {
  std::vector<std::string> problems;
  std::error_code ec;
  std::vector<std::pair<std::string, std::vector<uint8_t>>> staged;  // relative path, bytes
  for (auto it = fs::recursive_directory_iterator(stage, ec); it != fs::recursive_directory_iterator(); ++it) {
    if (!it->is_regular_file()) continue;
    const std::string rel = PathToUtf8(it->path().lexically_relative(stage));
    auto data = ReadWholeFile(it->path(), 1ull << 31);
    if (!data) {
      problems.push_back(rel + ": unreadable");
      continue;
    }
    if (ToLowerAscii(PathToUtf8(it->path().extension())) == ".xsh" ||
        (data->size() >= 4 && Le32(data->data()) == kXshMagic)) {
      problems.push_back(rel + ": shader microcode (.xsh) never ships");
    }
    staged.emplace_back(rel, std::move(*data));
  }

  const fs::path shipped = stage / "data" / "shaders";
  std::vector<ShaderRecipe> recipes;
  std::vector<PipelineList> lists;
  bool have_recipes = false;
  for (auto it = fs::directory_iterator(shipped, ec); !ec && it != fs::directory_iterator(); ++it) {
    const std::string name = PathToUtf8(it->path().filename());
    const std::string rel = "data/shaders/" + name;
    auto bytes = ReadWholeFile(it->path(), 1ull << 30);
    if (!bytes) {
      problems.push_back(rel + ": unreadable");
      continue;
    }
    if (name == kRecipesName) {
      auto parsed = ParseRecipes(*bytes);
      if (!parsed) {
        problems.push_back(rel + ": " + parsed.error());
      } else if (SerializeRecipes(*parsed) != *bytes) {
        problems.push_back(rel + ": doesn't read back byte for byte (extra or damaged data)");
      } else {
        recipes = std::move(*parsed);
        have_recipes = true;
      }
      continue;
    }
    PipelineList list = ParsePipelineList(*bytes);
    if (!list.header_ok || !list.format) {
      problems.push_back(rel + ": not a pipeline list in a known format");
    } else if (name != ListName(*list.format)) {
      problems.push_back(rel + ": should be named " + ListName(*list.format) + " (the SDK's storage name)");
    } else if (list.version != list.format->version) {
      problems.push_back(std::format("{}: version {:08X}, the port expects {:08X}", rel, list.version,
                                     list.format->version));
    } else if (SerializePipelineList(list) != *bytes) {
      problems.push_back(rel + ": not exactly its verified records (a damaged record or extra data)");
    } else if (list.records.empty()) {
      problems.push_back(rel + ": empty");
    } else {
      lists.push_back(std::move(list));
    }
  }
  if (lists.empty()) problems.push_back("data/shaders: no pipeline list");
  if (!have_recipes) problems.push_back("data/shaders: no recipes.bin");

  std::set<uint64_t> recipe_hashes;
  for (const ShaderRecipe& recipe : recipes) recipe_hashes.insert(recipe.ucode_hash);
  size_t uncovered = 0;
  for (const PipelineList& list : lists) {
    for (const PipelineRecord& record : list.records) {
      if (!recipe_hashes.contains(record.VertexShader()) ||
          (record.PixelShader() != 0 && !recipe_hashes.contains(record.PixelShader()))) {
        ++uncovered;
      }
    }
  }
  if (uncovered) problems.push_back(std::format("data/shaders: {} pipelines name a shader with no recipe", uncovered));
  // A recipe no shipped pipeline uses has no reason to ship; it could only carry something else.
  // And its type must be the slot the lists use it in: the pixel-delta rule rests on it.
  std::set<uint64_t> as_vertex, as_pixel;
  for (const PipelineList& list : lists) {
    for (const PipelineRecord& record : list.records) {
      as_vertex.insert(record.VertexShader());
      if (record.PixelShader() != 0) as_pixel.insert(record.PixelShader());
    }
  }
  for (const ShaderRecipe& recipe : recipes) {
    const bool vertex = as_vertex.contains(recipe.ucode_hash), pixel = as_pixel.contains(recipe.ucode_hash);
    const std::string what = "data/shaders/recipes.bin: shader " + Hex(recipe.ucode_hash);
    if (!vertex && !pixel) {
      problems.push_back(what + " is used by no shipped pipeline");
    } else if (vertex && pixel) {
      problems.push_back(what + " is used as both a vertex and a pixel shader");
    } else if (vertex && recipe.type != 0) {
      problems.push_back(what + " is used as a vertex shader but its recipe says pixel");
    } else if (pixel && recipe.type != 1) {
      problems.push_back(what + " is used as a pixel shader but its recipe says vertex");
    }
  }

  if (!game) return problems;
  // Every 32-byte run of every shader, at dword steps, skipping runs of fewer than 4 distinct dwords
  // (zeros and fills that any binary has).
  constexpr size_t kRun = 32;
  std::unordered_map<uint64_t, std::vector<std::pair<const std::vector<uint8_t>*, size_t>>> runs;
  KeyFilter filter;
  std::vector<std::vector<uint8_t>> ucodes;
  ucodes.reserve(recipes.size());
  for (const ShaderRecipe& recipe : recipes) {
    std::vector<uint8_t> run = ReadRecipeRun(recipe, *game);
    if (!run.empty() && std::ranges::all_of(run, [](uint8_t b) { return b == 0; })) {
      // Over zeros, the deltas are the shader's microcode itself.
      problems.push_back(std::format("data/shaders/recipes.bin: shader {} lies over a run of zeros",
                                     Hex(recipe.ucode_hash)));
      continue;
    }
    std::vector<uint8_t> ucode = Rebuild(recipe, std::move(run));
    if (ucode.empty()) {
      problems.push_back(std::format("data/shaders/recipes.bin: shader {} doesn't rebuild from the game files",
                                     Hex(recipe.ucode_hash)));
      continue;
    }
    ucodes.push_back(std::move(ucode));
  }
  for (const std::vector<uint8_t>& ucode : ucodes) {
    for (size_t at = 0; at + kRun <= ucode.size(); at += 4) {
      std::set<uint32_t> distinct;
      for (size_t d = 0; d < kRun; d += 4) distinct.insert(Le32(ucode.data() + at + d));
      if (distinct.size() < 4) continue;
      const uint64_t key = Le64(ucode.data() + at);
      runs[key].emplace_back(&ucode, at);
      filter.Add(key);
    }
  }
  for (const auto& [rel, data] : staged) {
    bool reported = false;
    for (size_t pos = 0; !reported && pos + kRun <= data.size(); ++pos) {
      const uint64_t key = Le64(data.data() + pos);
      if (!filter.MayContain(key)) continue;
      const auto found = runs.find(key);
      if (found == runs.end()) continue;
      for (const auto& [ucode, at] : found->second) {
        if (std::memcmp(data.data() + pos, ucode->data() + at, kRun) == 0) {
          problems.push_back(std::format("{}: contains shader microcode from the game (at byte {})", rel, pos));
          reported = true;
          break;
        }
      }
    }
  }
  return problems;
}

}  // namespace eatlead::launcher

// eatlead launcher - the shipped pipeline lists and recipes: building them from play-test caches
// (release only, eatlead-disc-tool shader-lists) and auditing a staged release for them
//
// What ships (installer.md decision 9): the pipeline description lists (.xpso: hashes and render
// state) and recipes.bin (where each shader lies in the player's own game files). Shader microcode
// (.xsh) never ships; the wizard rebuilds it from the player's disc by recipe (shader_cache.h).

#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "file_io.h"
#include "shader_cache.h"

namespace eatlead::launcher {

class GameSource;

/** A shader from an .xsh: its type (0 vertex, 1 pixel) and microcode, as stored. */
struct StoredShader {
  uint8_t type = 0;
  std::vector<uint8_t> ucode;
};

/**
 * Adds the shaders of an .xsh of either backend (the entry layout is the same) to `out`, keyed by
 * ucode hash. Reading stops at the first entry that is cut off or whose hash doesn't verify.
 * @return The number of shaders read, or why the file isn't an .xsh.
 */
std::expected<size_t, std::string> ReadShaderStorage(std::span<const uint8_t> bytes,
                                                     std::map<uint64_t, StoredShader>& out);

/**
 * Where each shader lies in the game files: byte for byte, or (vertex shaders) with a few dwords
 * patched, recorded as XOR deltas. Only a candidate whose first four dwords match and whose deltas
 * RecipeDeltaProblem accepts is taken, and every recipe is rebuilt and hash-checked before it is
 * returned. XEX images are not searched (the launcher can't read them, W2).
 */
struct RecipeSearch {
  std::vector<ShaderRecipe> recipes;   ///< Sorted by ucode hash.
  std::vector<uint64_t> not_found;     ///< Shaders with no place in the game files.
  std::vector<uint64_t> over_limit;    ///< Found, but only with more deltas than RecipeDeltaProblem allows.
};
RecipeSearch FindShaderRecipes(const std::map<uint64_t, StoredShader>& shaders, GameSource& game,
                               const std::function<void(const std::string&)>& on_file = {});

/** The release's shader files, built from play-test caches. */
struct ShippedListsBuild {
  struct ListStats {
    std::string name;          ///< 445007EB.<path>.<api>.xpso
    size_t files = 0;          ///< Cache lists of this format and the current version read.
    size_t older_files = 0;    ///< ... of another version, not used (another SDK's descriptions).
    size_t seen = 0;           ///< Distinct pipelines in them.
    size_t kept = 0;           ///< Pipelines whose shaders all have recipes, shipped.
  };
  std::vector<std::pair<std::string, std::vector<uint8_t>>> files;  ///< Name and bytes, lists then recipes.bin.
  std::vector<ListStats> lists;
  size_t shaders_needed = 0;                 ///< Distinct shaders the lists name.
  std::vector<uint64_t> shaders_missing;     ///< Named by a list but in no cache's .xsh.
  std::vector<uint64_t> shaders_not_found;   ///< In a cache, but nowhere in the game files.
  std::vector<uint64_t> shaders_over_limit;  ///< In the game files, but patched past the delta limits.
  size_t recipes = 0;
};
/**
 * Merges every pipeline list (*.xpso) in `cache_files` per format, using only lists of the version
 * the port expects (KnownListFormats), reads every .xsh among them, finds recipes in `game`, and
 * keeps the pipelines whose shaders all have one.
 */
ShippedListsBuild BuildShippedLists(const std::vector<fs::path>& cache_files, GameSource& game,
                                    const std::function<void(const std::string&)>& on_file = {});

/**
 * The shader side of the release audit; empty when the stage is fine.
 * - No .xsh (by name or magic) anywhere in the stage.
 * - <stage>/data/shaders holds at least one pipeline list and recipes.bin, and nothing else.
 * - Each list has a known format at the version the port expects, every record verifies and the
 *   file is exactly its records; recipes.bin reads back byte for byte; every listed pipeline's
 *   shaders have a recipe.
 * - recipes.bin's deltas are within RecipeDeltaProblem's limits (ParseRecipes), and every recipe is
 *   for a shader a shipped pipeline uses, with the type of the slot the lists use it in (vertex or
 *   pixel, never both): the pixel-delta rule must not rest on the recipe's own claim.
 * - With `game`: every recipe rebuilds and hash-checks, no recipe lies over a run of zeros (where its
 *   deltas would be the microcode itself), and no staged file contains a 32-byte run of any rebuilt
 *   shader's microcode.
 *
 * The limit (review RS3): the microcode scan knows only the shaders the recipes rebuild. Microcode of
 * a shader without a recipe (one the generator couldn't place) in a staged file isn't found. Today
 * that is covered by refusing any .xsh and allowing nothing in data/shaders but the lists and
 * recipes.bin, each read back byte for byte. Anything else derived from the game that is ever staged
 * needs its own check here, or a scan against the generator's input .xsh files.
 */
std::vector<std::string> AuditShippedShaders(const fs::path& stage, GameSource* game);

}  // namespace eatlead::launcher

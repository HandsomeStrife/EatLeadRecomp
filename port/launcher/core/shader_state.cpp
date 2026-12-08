// eatlead launcher - prepared.toml

#include "shader_state.h"

#include <algorithm>
#include <sstream>

#define TOML_EXCEPTIONS 0
#include "toml.hpp"

namespace eatlead::launcher {

namespace {

template <typename View>
uint64_t U64(const View& node) {
  return static_cast<uint64_t>(std::max<int64_t>(0, node.value_or(int64_t{0})));
}

}  // namespace

std::optional<PreparedStamp> PreparedStamp::Load(const fs::path& file) {
  auto text = ReadTextFile(file, 1 << 20);
  if (!text) return std::nullopt;
  toml::parse_result parsed = toml::parse(*text);
  if (!parsed) return std::nullopt;
  const auto p = parsed.table()["prepared"];
  if (!p.is_table() || p["version"].value_or(int64_t{0}) != kPreparedVersion) return std::nullopt;
  PreparedStamp stamp;
  stamp.exe_version = p["exe_version"].value_or(std::string());
  stamp.backend = p["backend"].value_or(std::string());
  stamp.storage_version = static_cast<uint32_t>(U64(p["storage_version"]));
  stamp.list_hash = p["list_hash"].value_or(std::string());
  stamp.game_manifest = p["game_manifest"].value_or(std::string());
  stamp.shaders_rebuilt = U64(p["shaders_rebuilt"]);
  stamp.shaders_dropped = U64(p["shaders_dropped"]);
  stamp.pipelines_usable = U64(p["pipelines_usable"]);
  if (const toml::table* by_path = p["pipelines_usable_by_path"].as_table()) {
    for (const auto& [key, value] : *by_path) {
      stamp.pipelines_usable_by_path[std::string(key.str())] =
          static_cast<uint64_t>(std::max<int64_t>(0, value.value_or(int64_t{0})));
    }
  }
  stamp.at = p["at"].value_or(std::string());
  return stamp;
}

std::string PreparedStamp::ToToml() const {
  toml::table by_path;
  for (const auto& [path, count] : pipelines_usable_by_path) by_path.insert(path, static_cast<int64_t>(count));
  toml::table prepared{
      {"version", kPreparedVersion},
      {"exe_version", exe_version},
      {"backend", backend},
      {"storage_version", static_cast<int64_t>(storage_version)},
      {"list_hash", list_hash},
      {"game_manifest", game_manifest},
      {"shaders_rebuilt", static_cast<int64_t>(shaders_rebuilt)},
      {"shaders_dropped", static_cast<int64_t>(shaders_dropped)},
      {"pipelines_usable", static_cast<int64_t>(pipelines_usable)},
      {"pipelines_usable_by_path", by_path},
      {"at", at},
  };
  toml::table root{{"prepared", prepared}};
  std::ostringstream out;
  out << "# What the shader cache was prepared from. Written by EatLeadRecomp's preparation only;\n"
      << "# deleting it means the shaders are prepared again at the next start.\n"
      << root << "\n";
  return out.str();
}

bool PreparedIsCurrent(const std::optional<PreparedStamp>& prepared, const PreparedStamp& now) {
  return prepared && prepared->exe_version == now.exe_version && prepared->backend == now.backend &&
         prepared->storage_version == now.storage_version && prepared->list_hash == now.list_hash &&
         prepared->game_manifest == now.game_manifest;
}

}  // namespace eatlead::launcher

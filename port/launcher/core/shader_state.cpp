// eatlead launcher - shaders.state

#include "shader_state.h"

#include <format>
#include <sstream>

#define TOML_EXCEPTIONS 0
#include "toml.hpp"

namespace eatlead::launcher {

namespace {

constexpr int64_t kStateVersion = 1;

uint64_t U64(const toml::node_view<const toml::node>& node) {
  return static_cast<uint64_t>(std::max<int64_t>(0, node.value_or(int64_t{0})));
}

std::string Str(const toml::node_view<const toml::node>& node) { return node.value_or(std::string()); }

}  // namespace

ShaderState ShaderState::Load(const fs::path& file) {
  ShaderState state;
  auto text = ReadTextFile(file, 1 << 20);
  if (!text) return state;
  toml::parse_result parsed = toml::parse(*text);
  if (!parsed) return state;
  const toml::table& root = parsed.table();
  if (root["version"].value_or(int64_t{0}) != kStateVersion) return state;
  if (const toml::table* prepared = root["prepared"].as_table()) {
    const auto p = toml::node_view<const toml::node>(prepared);
    PreparedStamp stamp;
    stamp.exe_version = Str(p["exe_version"]);
    stamp.storage_version = static_cast<uint32_t>(U64(p["storage_version"]));
    stamp.list_hash = Str(p["list_hash"]);
    stamp.game_manifest = Str(p["game_manifest"]);
    stamp.shaders_rebuilt = U64(p["shaders_rebuilt"]);
    stamp.shaders_dropped = U64(p["shaders_dropped"]);
    if (const toml::table* usable = p["pipelines_usable"].as_table()) {
      for (const auto& [key, value] : *usable) {
        stamp.pipelines_usable[std::string(key.str())] =
            static_cast<uint64_t>(std::max<int64_t>(0, value.value_or(int64_t{0})));
      }
    }
    stamp.at = Str(p["at"]);
    state.prepared = std::move(stamp);
  }
  if (const toml::table* warm = root["warm"].as_table()) {
    const auto w = toml::node_view<const toml::node>(warm);
    WarmStamp stamp;
    stamp.adapter = Str(w["adapter"]);
    stamp.vendor_id = static_cast<uint32_t>(U64(w["vendor_id"]));
    stamp.device_id = static_cast<uint32_t>(U64(w["device_id"]));
    stamp.driver_version = Str(w["driver_version"]);
    stamp.render_path = Str(w["render_path"]);
    stamp.resolution_scale = Str(w["resolution_scale"]);
    stamp.msaa = static_cast<uint32_t>(U64(w["msaa"]));
    stamp.exe_version = Str(w["exe_version"]);
    stamp.list_hash = Str(w["list_hash"]);
    stamp.pipelines = U64(w["pipelines"]);
    stamp.failed = U64(w["failed"]);
    stamp.compile_ms = U64(w["compile_ms"]);
    stamp.at = Str(w["at"]);
    state.warm = std::move(stamp);
  }
  return state;
}

std::expected<void, std::string> ShaderState::Save(const fs::path& file) const {
  toml::table root{{"version", kStateVersion}};
  if (prepared) {
    toml::table usable;
    for (const auto& [path, count] : prepared->pipelines_usable) usable.insert(path, static_cast<int64_t>(count));
    root.insert("prepared", toml::table{
                                {"exe_version", prepared->exe_version},
                                {"storage_version", static_cast<int64_t>(prepared->storage_version)},
                                {"list_hash", prepared->list_hash},
                                {"game_manifest", prepared->game_manifest},
                                {"shaders_rebuilt", static_cast<int64_t>(prepared->shaders_rebuilt)},
                                {"shaders_dropped", static_cast<int64_t>(prepared->shaders_dropped)},
                                {"pipelines_usable", usable},
                                {"at", prepared->at},
                            });
  }
  if (warm) {
    root.insert("warm", toml::table{
                            {"adapter", warm->adapter},
                            {"vendor_id", static_cast<int64_t>(warm->vendor_id)},
                            {"device_id", static_cast<int64_t>(warm->device_id)},
                            {"driver_version", warm->driver_version},
                            {"render_path", warm->render_path},
                            {"resolution_scale", warm->resolution_scale},
                            {"msaa", static_cast<int64_t>(warm->msaa)},
                            {"exe_version", warm->exe_version},
                            {"list_hash", warm->list_hash},
                            {"pipelines", static_cast<int64_t>(warm->pipelines)},
                            {"failed", static_cast<int64_t>(warm->failed)},
                            {"compile_ms", static_cast<int64_t>(warm->compile_ms)},
                            {"at", warm->at},
                        });
  }
  std::ostringstream out;
  out << "# Written by EatLeadRecomp. Deleting it only means shaders are prepared again.\n" << root << "\n";
  return WriteFileAtomic(file, out.str());
}

bool PreparedIsCurrent(const std::optional<PreparedStamp>& prepared, const PreparedStamp& now) {
  return prepared && prepared->exe_version == now.exe_version && prepared->list_hash == now.list_hash &&
         prepared->storage_version == now.storage_version && prepared->game_manifest == now.game_manifest;
}

ColdReason ColdReasonFor(const std::optional<WarmStamp>& last, const WarmStamp& now) {
  if (!last) return ColdReason::kFirstLaunch;
  if (last->exe_version != now.exe_version || last->list_hash != now.list_hash) return ColdReason::kGameUpdated;
  if (last->vendor_id != now.vendor_id || last->device_id != now.device_id) return ColdReason::kNewGraphicsCard;
  if (last->driver_version != now.driver_version) return ColdReason::kDriverUpdated;
  if (last->render_path != now.render_path || last->resolution_scale != now.resolution_scale ||
      last->msaa != now.msaa) {
    return ColdReason::kSettingsChanged;
  }
  return ColdReason::kWarm;
}

std::string_view ColdReasonText(ColdReason reason) {
  switch (reason) {
    case ColdReason::kWarm: return "";
    case ColdReason::kFirstLaunch: return "First launch";
    case ColdReason::kGameUpdated: return "Game updated";
    case ColdReason::kNewGraphicsCard: return "New graphics card";
    case ColdReason::kDriverUpdated: return "Graphics driver updated";
    case ColdReason::kSettingsChanged: return "Graphics settings changed";
  }
  return "";
}

bool ShouldWriteWarm(const PrecompileOutcome& outcome, const std::optional<PreparedStamp>& prepared) {
  if (!outcome.done) return false;
  if (outcome.total == 0 && prepared) {
    const auto usable = prepared->pipelines_usable.find(outcome.render_path);
    if (usable != prepared->pipelines_usable.end() && usable->second > 0) return false;
  }
  return true;
}

std::expected<void, std::string> SaveWarm(const fs::path& file, const WarmStamp& warm) {
  ShaderState state = ShaderState::Load(file);
  state.warm = warm;
  return state.Save(file);
}

}  // namespace eatlead::launcher

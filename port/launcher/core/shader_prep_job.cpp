// eatlead launcher - the "Preparing shaders" job

#include "shader_prep_job.h"

#include <algorithm>
#include <format>
#include <mutex>
#include <thread>

#include "game_source.h"

namespace eatlead::launcher {

struct ShaderPrepJob::Shared {
  std::atomic<PrepState> state{PrepState::kIdle};
  CancelToken cancel;
  std::atomic<uint64_t> steps_done{0}, steps_total{0};
  mutable std::mutex mutex;
  ShaderPrepReport report;
};

namespace {

std::unique_ptr<GameSource> OpenGame(InstallKind kind, const fs::path& path, std::string* error) {
  if (kind == InstallKind::kImage) {
    auto image = DiscImageSource::Open(path);
    if (image) return std::move(*image);
    *error = image.error();
  } else {
    auto folder = FolderSource::Open(path);
    if (folder) return std::move(*folder);
    *error = folder.error();
  }
  return nullptr;
}

}  // namespace

PreparedStamp ExpectedStamp(const ShaderPrepPlan& plan) {
  PreparedStamp stamp;
  stamp.exe_version = plan.exe_version;
  stamp.backend = std::string(ShaderBackendName(plan.backend));
  stamp.storage_version = PipelineStorageVersion(plan.backend);
  stamp.list_hash = ShippedListHash(plan.paths.shipped);
  stamp.game_manifest = plan.game_manifest;
  return stamp;
}

bool NeedsPreparation(const ShaderPrepPlan& plan) {
  return !PreparedIsCurrent(PreparedStamp::Load(plan.paths.Prepared()), ExpectedStamp(plan));
}

std::string ShaderPrepReport::Summary() const {
  switch (state) {
    case PrepState::kFailed:
      return "The graphics couldn't be prepared now; the game prepares them as you play.";
    case PrepState::kCancelled:
      return "Skipped. If anything still needs preparing, the game does it the next time it starts.";
    case PrepState::kDone:
      if (shaders_rebuilt == 0 && shaders_dropped == 0 && records_added == 0) return "Nothing to prepare.";
      if (shaders_dropped == 0) return std::format("{} shaders prepared.", shaders_rebuilt);
      return std::format("{} shaders prepared, {} skipped (they'll load during play).", shaders_rebuilt,
                         shaders_dropped);
    default:
      return {};
  }
}

ShaderPrepJob::ShaderPrepJob(ShaderPrepPlan plan) : plan_(std::move(plan)), shared_(std::make_shared<Shared>()) {}

ShaderPrepJob::~ShaderPrepJob() { Cancel(); }

void ShaderPrepJob::Cancel() { shared_->cancel.Cancel(); }

PrepState ShaderPrepJob::State() const { return shared_->state.load(); }

bool ShaderPrepJob::Finished() const {
  const PrepState state = State();
  return state == PrepState::kDone || state == PrepState::kFailed || state == PrepState::kCancelled;
}

uint64_t ShaderPrepJob::StepsDone() const { return shared_->steps_done.load(); }
uint64_t ShaderPrepJob::StepsTotal() const { return shared_->steps_total.load(); }

ShaderPrepReport ShaderPrepJob::Report() const {
  std::lock_guard lock(shared_->mutex);
  ShaderPrepReport report = shared_->report;
  report.state = State();
  return report;
}

void ShaderPrepJob::Start() {
  if (State() != PrepState::kIdle) return;
  shared_->state = PrepState::kRunning;
  // Detached: the job owns a copy of the plan and the shared state, so nobody waits on it.
  std::thread([plan = plan_, shared = shared_] {
    ShaderPrepReport report;
    const auto finish = [&](PrepState state) {
      {
        std::lock_guard lock(shared->mutex);
        shared->report = report;
      }
      shared->state = state;
    };
    const auto step = [&] {
      ++shared->steps_done;
      if (plan.after_step) plan.after_step();
    };

    std::string source_error;
    std::unique_ptr<GameSource> source = OpenGame(plan.kind, plan.game_path, &source_error);
    if (!source) report.log.push_back(std::format("shaders: can't read the game files: {}", source_error));

    std::vector<ShaderRecipe> recipes;
    const std::vector<fs::path> shipped = ShippedShaderFiles(plan.paths.shipped);
    std::vector<fs::path> lists;
    for (const fs::path& file : shipped) {
      if (file.filename() != kRecipesName) {
        lists.push_back(file);
        continue;
      }
      auto bytes = ReadWholeFile(file);
      auto parsed = bytes ? ParseRecipes(*bytes) : std::unexpected(bytes.error());
      if (parsed) {
        recipes = std::move(*parsed);
      } else {
        report.log.push_back(std::format("shaders: {} is unusable: {}", PathToUtf8(file), parsed.error()));
      }
    }
    shared->steps_total = recipes.size() + lists.size();

    ShaderRebuildResult rebuilt = RebuildShaderFile(recipes, source.get(), plan.paths.ShaderFile(), plan.backend,
                                                    &shared->cancel, step);
    if (shared->cancel.Cancelled()) return finish(PrepState::kCancelled);
    if (!rebuilt.error.empty()) {
      report.error = rebuilt.error;
      return finish(PrepState::kFailed);
    }
    report.shaders_rebuilt = rebuilt.rebuilt;
    report.shaders_dropped = rebuilt.dropped;
    if (rebuilt.set_aside) report.log.push_back("shaders: set another version's .xsh aside");
    if (rebuilt.restored) report.log.push_back("shaders: took back this driver's own .xsh, set aside earlier");
    if (rebuilt.dropped) {
      report.log.push_back(std::format("shaders: {} of {} recipes didn't rebuild; their pipelines are created in play",
                                       rebuilt.dropped, recipes.size()));
    }

    for (const fs::path& file : lists) {
      if (shared->cancel.Cancelled()) return finish(PrepState::kCancelled);
      auto bytes = ReadWholeFile(file);
      if (!bytes) {
        report.error = bytes.error();
        return finish(PrepState::kFailed);
      }
      const ListMergeResult merged =
          MergePipelineList(*bytes, plan.paths.Shareable() / file.filename(), &shared->cancel);
      if (shared->cancel.Cancelled()) return finish(PrepState::kCancelled);
      if (merged.refused) {
        ++report.lists_refused;
        report.log.push_back(std::format("shaders: not using {}: {}", PathToUtf8(file.filename()), merged.error));
      } else if (!merged.error.empty()) {
        report.error = merged.error;
        return finish(PrepState::kFailed);
      } else {
        ++report.lists_merged;
        report.records_added += merged.added;
        if (merged.set_aside) {
          report.log.push_back(std::format("shaders: set an old-format {} aside as .old", PathToUtf8(file.filename())));
        }
      }
      step();
    }

    // What the SDK can actually create from each of this backend's lists now: the shipped records
    // and the player's own (the runtime's warm rule, W7).
    PreparedStamp stamp = ExpectedStamp(plan);
    stamp.shaders_rebuilt = rebuilt.rebuilt;
    stamp.shaders_dropped = rebuilt.dropped;
    const std::string_view api = plan.backend == ShaderBackend::kD3D12 ? "d3d12" : "vk";
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(plan.paths.Shareable(), ec)) {
      if (entry.path().extension() != ".xpso") continue;
      auto bytes = ReadWholeFile(entry.path(), 256ull << 20);
      if (!bytes) continue;
      const PipelineList list = ParsePipelineList(*bytes);
      if (list.header_ok && list.version == list.format->version && list.format->api == api) {
        const uint64_t usable = CountUsable(list.records, rebuilt.shaders);
        stamp.pipelines_usable_by_path[std::string(list.format->path)] = usable;
        stamp.pipelines_usable = std::max(stamp.pipelines_usable, usable);
      }
    }
    stamp.at = NowUtc();
    if (auto saved = CommitFile(&shared->cancel, plan.paths.Prepared(), stamp.ToToml()); !saved) {
      if (shared->cancel.Cancelled()) return finish(PrepState::kCancelled);
      report.error = saved.error();
      return finish(PrepState::kFailed);
    }
    finish(PrepState::kDone);
  }).detach();
}

}  // namespace eatlead::launcher

// eatlead - ReXGlue Recompiled Project

#include <format>
#include <string>
#include <string_view>
#include <utility>

#include <rex/path_settings.h>
#include <rex/app/title_app.h>
#include <rex/gpu/graphics_system.h>
#include <rex/logging/log_category.h>
#include <rex/result.h>
#include <rex/setting.h>
#include <rex/settings_registry.h>

#include "eatlead_autoplay.h"
#include "eatlead_cursor.h"
#include "eatlead_cutscenes.h"
#include "eatlead_display_type.h"
#include "eatlead_focus.h"
#include "eatlead_game_options.h"
#include "eatlead_game_state.h"
#include "eatlead_glyphs.h"
#include "eatlead_kbm.h"
#include "eatlead_load_waits.h"
#include "eatlead_pad_inject.h"
#include "eatlead_quit.h"
#include "eatlead_resume.h"
#include "eatlead_script_rate.h"
#include "eatlead_settings.h"
#include "eatlead_settings_menu.h"
#include "eatlead_title_defaults.h"
#include "generated/default/eatlead_init.h"
#include "core/open_url.h"
#include "ui/disc_icon.h"
#include "ui/launcher.h"

namespace {

using eatlead::kTitleSettingDefaults;

// Known limit: a title can't change a setting's default yet, so "reset to default" in the F4
// settings overlay goes to the SDK's default for the rest of the session, and the next start
// applies these again (notes/review-sdk.md D3). The PC Settings menu resets to these itself.

/**
 * Checks that every built-in default names a registered setting. SetText parks an unknown name
 * and succeeds, so a default the SDK doesn't have would otherwise do nothing at all: built against
 * an SDK without gpu.xenos.depth_bias_shader_offset, the port would run RTV without the fix and
 * the label flicker would return with no error. Settings of a driver that is not loaded are
 * expected to be missing.
 *
 * @param driver The selected graphics driver, from IGraphicsSystem::GetDriverName.
 * @return The defaults that name no registered setting, comma separated, or empty.
 */
std::string FindUnregisteredTitleSettingDefaults(std::string_view driver) {
  std::string missing;
  for (const auto& [name, value] : kTitleSettingDefaults) {
    if (name.starts_with("gpu.d3d12.") && driver != "d3d12") {
      continue;
    }
    if (!REX_SETTINGS().Find(name)) {
      missing += missing.empty() ? std::string(name) : std::format(", {}", name);
    }
  }
  return missing;
}

}  // namespace

class EatleadApp : public rex::app::TitleApp {
 public:
  EatleadApp() : TitleApp("eatlead", kPPCImageConfig) {}

 protected:
  rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    REX_TRY_VOID(TitleApp::OnConfigure(settings));
    for (const auto& [name, value] : kTitleSettingDefaults) {
      REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, name, value));
    }
    REX_TRY_VOID(settings.Register(eatlead::quit::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::settings_menu::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::kbm::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::resume::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::cutscenes::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::pad_inject::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::game_state::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::focus::DebugSettings()));
    REX_TRY_VOID(settings.Register(eatlead::game_options::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::script_rate::DebugSettings()));
    eatlead::focus::OnConfigure(GetAudio());
    REX_TRY_VOID(eatlead::launcher::Configure(*this, settings));
    return settings.Register(eatlead::Settings());
  }

  rex::Result<void> OnInit() override {
    REX_TRY_VOID(TitleApp::OnInit());
    // The driver modules have registered their settings by now.
    const std::string missing = FindUnregisteredTitleSettingDefaults(GetGraphics().GetDriverName());
    if (!missing.empty()) {
      const std::string message = std::format(
          "built-in defaults name settings this SDK does not have: {}. The SDK is probably not the "
          "pinned submodule; rebuild it with scripts/build-sdk.sh or .ps1",
          missing);
#ifdef NDEBUG
      REXLOG_ERROR("eatlead: {}", message);
#else
      return rex::Err(rex::ErrorCategory::kRuntime, message);
#endif
    }
    eatlead::SetGraphics(&GetGraphics());
    eatlead::cutscenes::OnInit(GetUI());
    eatlead::load_waits::Install();
    eatlead::display_type::Install();
    eatlead::script_rate::Install();
    eatlead::focus::Install(GetUI());
    eatlead::autoplay::Init(GetInput(), GetUI(), log_root.Get());
    eatlead::resume::Init(GetInput());
    eatlead::glyphs::InitUi(GetUI());
    eatlead::settings_menu::InitUi(GetUI(), GetInput());
    eatlead::cursor::Init(GetUI(), GetInput());
    return eatlead::kbm::Init(GetInput(), GetUI());
  }

  rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    REX_TRY_VOID(TitleApp::OnTitleLaunch(title));
    REX_TRY_VOID(eatlead::autoplay::OnTitleLaunch(title));
    eatlead::resume::OnTitleLaunch(REX_PATHS().user_root.Get());
    REX_TRY_VOID(eatlead::glyphs::OnTitleLaunch(title));
    eatlead::kbm::OnTitleLaunch(title);
    eatlead::game_options::OnTitleLaunch(title);
    // Last pad filter: it isolates the game's input while the PC Settings menu is open.
    eatlead::settings_menu::SetSaveSlot(eatlead::launcher::ConfiguredSaveSlot());
    eatlead::settings_menu::SetRollbackAvailable(eatlead::launcher::PreviousVersionKept());
    eatlead::settings_menu::SetUpdatesByRecompLauncher(eatlead::launcher::StartedByRecompLauncher());
    // "Report a problem" in PC Settings writes the launcher's report (port/launcher/core/report).
    eatlead::settings_menu::SetReportHooks({
        [this](const std::string& description, const std::string& folder) {
          const auto report = eatlead::launcher::WriteProblemReportFromGame(
              description, eatlead::launcher::PathFromUtf8(folder), log_root.Get());
          eatlead::settings_menu::ReportOutcome outcome;
          outcome.saved = report.saved;
          outcome.fallback = report.fallback;
          outcome.file = eatlead::launcher::PathToUtf8(report.zip.filename());
          outcome.folder = eatlead::launcher::PathToUtf8(report.saved ? report.folder : report.log_folder);
          outcome.error = report.error;
          return outcome;
        },
        [](const std::string& folder) {
          return eatlead::launcher::OpenFolder(eatlead::launcher::PathFromUtf8(folder));
        }});
    REX_TRY_VOID(eatlead::settings_menu::OnTitleLaunch(title));
    eatlead::launcher::DiscIconOnTitleLaunch(title, GetUI());
    return eatlead::quit::OnTitleLaunch(title);
  }

  // Closing the window, SIGINT and the script's own quit end the app without a title exit, so stop a
  // waiting autoplay script here too, or its thread holds the shutdown open.
  void OnShutdown() override {
    eatlead::autoplay::Stop();
    eatlead::kbm::Shutdown();
    eatlead::cursor::Shutdown();
    eatlead::launcher::DiscIconShutdown();
    TitleApp::OnShutdown();
  }

  // Close straight away only when the player chose our quit item; anything else gets the stock
  // "Title exited" prompt.
  void OnTitleExit(rex::kernel::TitleExitReason reason) override {
    eatlead::autoplay::Stop();
    if (eatlead::quit::ShouldCloseOnTitleExit(reason)) {
      rex::app::RequestShutdown(0);
      return;
    }
    TitleApp::OnTitleExit(reason);
  }
};

// The launcher runs the install wizard and update prompt before the title starts.
REX_TITLE_APP_MAIN(EatleadApp, eatlead::launcher::Main)

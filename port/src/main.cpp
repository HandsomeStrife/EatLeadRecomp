// eatlead - ReXGlue Recompiled Project

#include <format>
#include <string>
#include <string_view>
#include <utility>

#include <rex/app/title_app.h>
#include <rex/gpu/graphics_system.h>
#include <rex/logging/log_category.h>
#include <rex/result.h>
#include <rex/setting.h>
#include <rex/settings_registry.h>

#include "eatlead_autoplay.h"
#include "eatlead_cutscenes.h"
#include "eatlead_focus.h"
#include "eatlead_game_state.h"
#include "eatlead_glyphs.h"
#include "eatlead_kbm.h"
#include "eatlead_load_waits.h"
#include "eatlead_pad_inject.h"
#include "eatlead_quit.h"
#include "eatlead_settings.h"
#include "generated/default/eatlead_init.h"
#include "ui/launcher.h"

namespace {

// Shipping graphics defaults, chosen by the depth-bias A/B (notes/depthbias.md). They are set at
// the title layer, so the player's config file, the environment and the command line still
// override them, and a saved config leaves them out. Settings of a driver that is not loaded
// (gpu.d3d12 on Linux) wait unused. eatlead.fps already defaults to 60.
//
// Known limit: a title can't change a setting's default yet, so "reset to default" in the settings
// overlay goes to the SDK's default for the rest of the session, and the next start applies these
// again (notes/review-sdk.md D3). A PC settings menu should reset to these values itself.
constexpr std::pair<std::string_view, std::string_view> kTitleSettingDefaults[] = {
    // Host render targets with the decal polygon offset in the pixel shader: fixes the label
    // flicker like ROV does, with fast pipeline creation and fixed-function blending.
    {"gpu.d3d12.render_target_path", "rtv"},
    {"gpu.xenos.depth_bias_shader_offset", "true"},
    // 2x2 internal resolution (supersampled 1080p), 16x anisotropic filtering.
    {"gpu.resolution_scale_x", "2"},
    {"gpu.resolution_scale_y", "2"},
    {"gpu.anisotropic_override", "5"},
    // Room for the resolution-scaled render-to-texture resolves.
    {"gpu.xenos.texture_cache_memory_limit_render_to_texture", "128"},
    // Hold the title while its stored pipelines are created, behind the "Optimising shaders"
    // screen (notes/precompile-interface.md).
    {"gpu.xenos.precompile_hold_title", "true"},
};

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
    REX_TRY_VOID(settings.Register(eatlead::kbm::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::cutscenes::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::pad_inject::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::game_state::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::focus::DebugSettings()));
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
    eatlead::focus::Install(GetUI());
    eatlead::autoplay::Init(GetInput(), GetUI(), log_root.Get());
    eatlead::glyphs::InitUi(GetUI());
    return eatlead::kbm::Init(GetInput(), GetUI());
  }

  rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    REX_TRY_VOID(TitleApp::OnTitleLaunch(title));
    REX_TRY_VOID(eatlead::autoplay::OnTitleLaunch(title));
    REX_TRY_VOID(eatlead::glyphs::OnTitleLaunch(title));
    eatlead::kbm::OnTitleLaunch(title);
    return eatlead::quit::OnTitleLaunch(title);
  }

  // Closing the window, SIGINT and the script's own quit end the app without a title exit, so stop a
  // waiting autoplay script here too, or its thread holds the shutdown open.
  void OnShutdown() override {
    eatlead::autoplay::Stop();
    eatlead::kbm::Shutdown();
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

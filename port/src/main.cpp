// eatlead - ReXGlue Recompiled Project

#include <string_view>
#include <utility>

#include <rex/app/title_app.h>
#include <rex/setting.h>

#include "eatlead_quit.h"
#include "eatlead_settings.h"
#include "generated/default/eatlead_init.h"

namespace {

// Shipping graphics defaults, chosen by the depth-bias A/B (notes/depthbias.md). They are set at the
// title layer, so the player's config file, the environment and the command line still override
// them, and a saved config leaves them out. Settings of a driver that is not loaded (gpu.d3d12 on
// Linux) wait unused. eatlead.fps already defaults to 60.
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
};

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
    return settings.Register(eatlead::Settings());
  }

  rex::Result<void> OnInit() override {
    REX_TRY_VOID(TitleApp::OnInit());
    eatlead::SetGraphics(&GetGraphics());
    return {};
  }

  rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    REX_TRY_VOID(TitleApp::OnTitleLaunch(title));
    return eatlead::quit::OnTitleLaunch(title);
  }

  // Close straight away only when the player chose our quit item; anything else gets the stock
  // "Title exited" prompt.
  void OnTitleExit(rex::kernel::TitleExitReason reason) override {
    if (eatlead::quit::ShouldCloseOnTitleExit(reason)) {
      rex::app::RequestShutdown(0);
      return;
    }
    TitleApp::OnTitleExit(reason);
  }
};

REX_TITLE_APP(EatleadApp)

// eatlead - ReXGlue Recompiled Project

#include <rex/app/title_app.h>

#include "eatlead_autoplay.h"
#include "eatlead_glyphs.h"
#include "eatlead_kbm.h"
#include "eatlead_quit.h"
#include "eatlead_settings.h"
#include "generated/default/eatlead_init.h"

class EatleadApp : public rex::app::TitleApp {
 public:
  EatleadApp() : TitleApp("eatlead", kPPCImageConfig) {}

 protected:
  rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    REX_TRY_VOID(TitleApp::OnConfigure(settings));
    REX_TRY_VOID(settings.Register(eatlead::quit::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::kbm::Settings()));
    return settings.Register(eatlead::Settings());
  }

  rex::Result<void> OnInit() override {
    REX_TRY_VOID(TitleApp::OnInit());
    eatlead::SetGraphics(&GetGraphics());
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

  void OnShutdown() override {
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

REX_TITLE_APP(EatleadApp)

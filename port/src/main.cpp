// eatlead - ReXGlue Recompiled Project

#include <rex/app/title_app.h>

#include "eatlead_cutscenes.h"
#include "eatlead_focus.h"
#include "eatlead_game_state.h"
#include "eatlead_load_waits.h"
#include "eatlead_pad_inject.h"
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
    REX_TRY_VOID(settings.Register(eatlead::cutscenes::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::pad_inject::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::game_state::Settings()));
    REX_TRY_VOID(settings.Register(eatlead::focus::DebugSettings()));
    eatlead::focus::OnConfigure(GetAudio());
    return settings.Register(eatlead::Settings());
  }

  rex::Result<void> OnInit() override {
    REX_TRY_VOID(TitleApp::OnInit());
    eatlead::SetGraphics(&GetGraphics());
    eatlead::cutscenes::OnInit(GetUI());
    eatlead::load_waits::Install();
    eatlead::focus::Install(GetUI());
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

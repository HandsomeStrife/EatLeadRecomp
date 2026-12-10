// eatlead - keyboard and mouse button prompts at run time: finds the game's button sprite sheet
// in guest memory and swaps in the keyboard and mouse sheet (eatlead_glyph_sheet.h) while keyboard
// and mouse are in use, and shows a keyboard and mouse controls panel over the Controller Layout
// screen. See notes/kbm.md section 7.

#pragma once

#include <rex/result.h>

namespace rex::kernel {
class TitleRuntime;
}
namespace rex::ui {
class IUISystem;
}

namespace eatlead::glyphs {

// TitleApp::OnInit (UI thread): the panel and its font.
void InitUi(rex::ui::IUISystem& ui);
// TitleApp::OnTitleLaunch: reads the original sheet from the disc and starts drawing ours.
rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title);
// Once per game frame on the game thread (from InputTick): find, verify and swap the sheet.
void Tick();
// Any thread. The title screen ("Press START", DG_Splash) is the last dialog the game showed. The
// game's Hide ops do not name their dialog, so it stays true until another dialog is shown: check
// that the game is still paused too (eatlead_kbm does).
bool SplashShown();

}  // namespace eatlead::glyphs

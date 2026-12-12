// Tests for the PC Settings menu model (port/src/eatlead_settings_menu_logic.h), its rows and the
// strings table, against a fake settings backend. No SDK:
//   port/tests/run_unit_tests.sh (sources below).
// test-sources: eatlead_settings_menu_logic.cpp eatlead_settings_menu_rows.cpp eatlead_strings.cpp

#include "eatlead_display_type_logic.h"
#include "eatlead_settings_menu_logic.h"
#include "eatlead_strings.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace eatlead;
using namespace eatlead::settings_menu;

namespace {

int g_failures = 0;

void Check(bool ok, const std::string& what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what.c_str());
    ++g_failures;
  }
}

// Every setting the rows name, with its SDK default, our default and its mode.
class FakeBackend final : public Backend {
 public:
  struct Entry {
    std::string value, sdk_default, ours;
    Mode mode = Mode::kNormal;
    bool locked = false;
    bool pending = false;
  };

  FakeBackend() {
    for (const Row& row : Rows()) {
      for (const std::string& name : row.Settings()) {
        if (!entries.count(name)) {
          std::string first = "0";
          if (row.control == Control::kToggle || row.control == Control::kAction) first = "false";
          if (row.control == Control::kChoice) first = row.choices[0].assigns[0].value;
          if (row.control == Control::kSlider) first = std::to_string(row.min);
          if (row.control == Control::kBinding) first = "Space";
          entries[name] = {first, first, first};
        }
      }
      if (!row.visible_setting.empty() && !entries.count(row.visible_setting)) {
        entries[row.visible_setting] = {"", "", ""};
      }
    }
  }

  bool Has(std::string_view name) const override { return entries.count(std::string(name)) != 0; }
  std::string Get(std::string_view name) const override {
    auto it = entries.find(std::string(name));
    return it == entries.end() ? std::string() : it->second.value;
  }
  bool Set(std::string_view name, std::string_view text) override {
    auto it = entries.find(std::string(name));
    if (it == entries.end() || it->second.locked) return false;
    if (it->second.mode != Mode::kNormal && !SameValue(it->second.value, text)) it->second.pending = true;
    it->second.value = std::string(text);
    ++writes;
    return true;
  }
  std::string Default(std::string_view name) const override {
    auto it = entries.find(std::string(name));
    return it == entries.end() ? std::string() : it->second.ours;
  }
  bool Reset(std::string_view name) override { return Set(name, Default(name)); }
  Mode GetMode(std::string_view name) const override { return entries.at(std::string(name)).mode; }
  bool Pending(std::string_view name) const override { return entries.at(std::string(name)).pending; }
  bool Locked(std::string_view name) const override { return entries.at(std::string(name)).locked; }

  std::map<std::string, Entry> entries;
  int writes = 0;
};

// Moves the cursor to the row with this label on the current page.
bool GoTo(Menu& menu, const std::string& label) {
  const auto visible = menu.Visible();
  for (size_t i = 0; i < visible.size(); ++i) {
    if (visible[i]->label == label) {
      menu.SetCursor(i);
      return true;
    }
  }
  return false;
}

void TestStrings() {
  std::set<std::string> needed;
  for (const Row& row : Rows()) {
    needed.insert(row.label);
    needed.insert(row.help);
    for (const Choice& choice : row.choices) {
      if (!choice.label.empty() && choice.label[0] != '=') needed.insert(choice.label);
    }
  }
  for (const char* key : {"title", "page.display", "page.graphics", "page.audio", "page.controls", "page.keys",
                          "page.gameplay", "page.updates", "prompt.select", "prompt.change",
                          "prompt.back", "prompt.default", "prompt.page", "prompt.restart",
                          "prompt.add_key", "prompt.remove_key", "prompt.yes", "prompt.no",
                          "tag.restart", "tag.next_start", "tag.locked", "banner.pending",
                          "confirm.restart_level", "confirm.reset_page", "confirm.reset_all",
                          "confirm.rollback", "capture.title", "capture.hint", "val.on", "val.off",
                          "val.scheduled", "val.show", "val.hide", "val.unbound", "help.locked",
                          "report.title", "report.kind_label", "report.text_label", "report.text_hint",
                          "report.includes", "report.inc.text", "report.inc.pc", "report.inc.settings",
                          "report.inc.logs", "report.privacy", "report.save", "report.cancel",
                          "report.open_folder", "report.close", "report.saving", "report.saved",
                          "report.fallback", "report.send", "report.failed", "report.failed_logs"}) {
    needed.insert(key);
  }
  for (const std::string& kind : ReportKinds()) {
    needed.insert("report.kind." + kind);
  }
  for (const std::string& key : needed) {
    Check(HasString(key), "string exists: " + key);
    Check(IsComplete(key), "string in all 5 languages: " + key);
  }
  std::set<std::string_view> seen;
  for (std::string_view key : StringKeys()) {
    Check(seen.insert(key).second, "string key unique: " + std::string(key));
    // No dead row text: every row's label and help belongs to a row.
    if (key.rfind("row.", 0) == 0 || key.rfind("help.", 0) == 0) {
      Check(needed.count(std::string(key)) > 0, "string used by a row: " + std::string(key));
    }
  }
  Check(Tr(Lang::kGerman, "title") == "PC-Einstellungen", "German title");
  Check(Tr(Lang::kFrench, "no.such.key") == "no.such.key", "unknown key comes back as itself");
  Check(LangFromXLanguage(4) == Lang::kFrench && LangFromXLanguage(3) == Lang::kGerman &&
            LangFromXLanguage(6) == Lang::kItalian && LangFromXLanguage(5) == Lang::kSpanish &&
            LangFromXLanguage(1) == Lang::kEnglish && LangFromXLanguage(2) == Lang::kEnglish,
        "XLanguage to the game's languages");
  Check(Fill("a {n} b {n}", "n", "7") == "a 7 b 7", "Fill replaces every token");
}

void TestValues() {
  Check(SameValue("0", "0.0") && SameValue("60", "60.000") && !SameValue("60", "30"), "numbers");
  Check(SameValue("true", "1") && SameValue("false", "0") && !SameValue("true", "false"), "bools");
  Check(SameValue("rtv", "rtv") && !SameValue("rtv", "rov") && SameValue("", ""), "text");
  Check(SplitKeys(" Space , Return,") == std::vector<std::string>{"Space", "Return"}, "split keys");
  Check(JoinKeys({"A", "B"}) == "A,B" && JoinKeys({}).empty(), "join keys");
}

void TestNavigation() {
  FakeBackend backend;
  Menu menu(backend, Rows());
  Check(!menu.IsOpen(), "starts closed");
  Check(menu.Handle(Command::kAccept).kind == Effect::kNone && backend.writes == 0,
        "a closed menu ignores commands");
  menu.Open();
  Check(menu.GetState() == State::kBrowse && menu.GetPage() == Page::kDisplay, "opens on Display");
  const size_t count = menu.Visible().size();
  menu.Handle(Command::kUp);
  Check(menu.GetCursor() == count - 1, "up from the top wraps to the bottom");
  menu.Handle(Command::kDown);
  Check(menu.GetCursor() == 0, "down from the bottom wraps to the top");
  menu.Handle(Command::kPrevPage);
  Check(menu.GetPage() == Page::kUpdates, "LB from the first page wraps to the last");
  menu.Handle(Command::kNextPage);
  menu.Handle(Command::kNextPage);
  Check(menu.GetPage() == Page::kGraphics && menu.GetCursor() == 0, "RB moves a page, cursor on top");
  const Effect closed = menu.Handle(Command::kBack);
  Check(closed.kind == Effect::kClosed && !menu.IsOpen(), "B closes");
}

void TestChanges() {
  FakeBackend backend;
  backend.entries["eatlead.fps"].mode = Mode::kRestart;
  Menu menu(backend, Rows());
  menu.Open();
  Check(GoTo(menu, "row.fps"), "fps row on Display");
  Effect effect = menu.Handle(Command::kRight);
  Check(effect.kind == Effect::kChanged && backend.Get("eatlead.fps") == "60", "fps 30 -> 60");
  Check(menu.AppliesText(*menu.Current(), Lang::kEnglish) == "Restart", "fps is tagged Restart");
  Check(menu.PendingCount() == 1, "fps change waits for a restart");
  menu.Handle(Command::kRight);
  Check(backend.Get("eatlead.fps") == "30", "choices wrap");

  // A choice that sets two settings.
  Check(GoTo(menu, "row.window"), "window row");
  menu.Handle(Command::kRight);  // windowed -> borderless
  menu.Handle(Command::kRight);  // -> exclusive
  Check(backend.Get("ui.fullscreen") == "true" && backend.Get("ui.fullscreen_exclusive") == "true",
        "exclusive sets both settings");
  Check(menu.ValueText(*menu.Current(), Lang::kGerman) == "Exklusives Vollbild", "value in German");

  // Toggle with A.
  menu.SetPage(Page::kGameplay);
  Check(GoTo(menu, "row.skip_intro"), "skip intro row");
  menu.Handle(Command::kAccept);
  Check(backend.Get("eatlead.skip_intro") == "true", "A toggles");
  Check(menu.DiffersFromDefault(*menu.Current()), "changed row differs from the default");
  menu.Handle(Command::kDefault);
  Check(backend.Get("eatlead.skip_intro") == "false" && !menu.DiffersFromDefault(*menu.Current()),
        "Y resets the row to our default");

  // Slider steps and clamps, and keeps integer text for integer steps.
  menu.SetPage(Page::kGraphics);
  Check(GoTo(menu, "row.fov"), "fov row");
  menu.Handle(Command::kRight);
  Check(backend.Get("eatlead.fov") == "55", "fov 50 -> 55 as integer text");
  menu.Handle(Command::kLeft);
  menu.Handle(Command::kLeft);
  Check(backend.Get("eatlead.fov") == "50", "slider clamps at its minimum");
  Check(menu.ValueText(*menu.Current(), Lang::kEnglish) == "50°", "degrees shown");

  // Log slider for the mouse sensitivity.
  menu.SetPage(Page::kControls);
  backend.entries["eatlead_kbm.sensitivity"].value = "0.012";
  Check(GoTo(menu, "row.sensitivity"), "sensitivity row");
  menu.Handle(Command::kRight);
  const double up = std::stod(backend.Get("eatlead_kbm.sensitivity"));
  Check(up > 0.0129 && up < 0.0135, "log step multiplies by 1.1 (" + backend.Get("eatlead_kbm.sensitivity") + ")");
  menu.Handle(Command::kLeft);
  Check(SameValue(backend.Get("eatlead_kbm.sensitivity"), "0.012"), "and divides back");

  // Inverted slider: FSR sharpness shows 100% at reduction 0, and Right sharpens.
  menu.SetPage(Page::kGraphics);
  backend.entries["gpu.xenos.present_effect"].value = "fsr";
  backend.entries["gpu.xenos.present_fsr_sharpness_reduction"].value = "0.2";
  Check(GoTo(menu, "row.sharpness"), "FSR sharpness shown for FSR");
  Check(menu.Current()->setting == "gpu.xenos.present_fsr_sharpness_reduction", "the FSR one");
  Check(menu.ValueText(*menu.Current(), Lang::kEnglish) == "90%", "0.2 stops shows as 90%");
  menu.Handle(Command::kRight);
  Check(SameValue(backend.Get("gpu.xenos.present_fsr_sharpness_reduction"), "0.1"), "Right sharpens");
}

void TestVisibility() {
  FakeBackend backend;
  Menu menu(backend, Rows());
  menu.Open();
  menu.SetPage(Page::kGraphics);
  backend.entries["gpu.xenos.present_effect"].value = "bilinear";
  Check(!GoTo(menu, "row.sharpness"), "no sharpness under bilinear");
  backend.entries["gpu.xenos.present_effect"].value = "cas";
  Check(GoTo(menu, "row.sharpness") && menu.Current()->setting == "gpu.xenos.present_cas_sharpness",
        "CAS sharpness under CAS");
  Check(!GoTo(menu, "row.dither"), "advanced rows start hidden");
  Check(GoTo(menu, "row.advanced"), "the Advanced row");
  menu.Handle(Command::kAccept);
  Check(GoTo(menu, "row.dither"), "advanced rows shown after A on Advanced");

  // A setting that is not registered hides its row (FOV before its branch merges, d3d12 on Linux).
  backend.entries.erase("eatlead.fov");
  backend.entries.erase("gpu.d3d12.render_target_path");
  Check(!GoTo(menu, "row.fov"), "unregistered setting: row hidden");
  Check(!GoTo(menu, "row.render_path"), "no render path without d3d12");
  Check(!GoTo(menu, "row.depth_fix"), "its dependent row hidden too");

  menu.SetPage(Page::kControls);
  backend.entries["eatlead_kbm.aim"].value = "raw";
  Check(GoTo(menu, "row.zoom_sens") && !GoTo(menu, "row.stick_rate"), "direct aim rows");
  backend.entries["eatlead_kbm.aim"].value = "stick";
  Check(!GoTo(menu, "row.zoom_sens") && GoTo(menu, "row.stick_rate"), "stick aim rows");

  // Every page has rows and every row's settings and choices are well formed.
  for (size_t page = 0; page < static_cast<size_t>(Page::kCount); ++page) {
    FakeBackend full;
    Menu all(full, Rows());
    all.Open();
    all.SetPage(static_cast<Page>(page));
    Check(all.Visible().size() >= 2, "page " + std::to_string(page) + " has rows");
  }
  for (const Row& row : Rows()) {
    if (row.control == Control::kChoice) {
      Check(row.choices.size() >= 2, row.label + " has choices");
    }
    if (row.control == Control::kSlider) {
      Check(row.min < row.max && row.step > 0, row.label + " slider range");
    }
  }
}

void TestBindings() {
  FakeBackend backend;
  Menu menu(backend, Rows());
  menu.Open();
  menu.SetPage(Page::kKeys);
  Check(menu.Visible().size() == 22, "21 bindings and Reset this page");
  Check(GoTo(menu, "action.rt"), "fire binding");
  backend.entries["eatlead_keys.rt"].value = "LMB";
  backend.entries["eatlead_keys.rt"].ours = "LMB";
  Check(menu.ValueText(*menu.Current(), Lang::kFrench) == "Clic gauche", "key names translated");

  Effect effect = menu.Handle(Command::kAccept);
  Check(effect.kind == Effect::kStartCapture && menu.GetState() == State::kCapture, "A starts a capture");
  Check(menu.Handle(Command::kDown).kind == Effect::kNone && menu.GetState() == State::kCapture,
        "navigation is ignored while capturing");
  effect = menu.OnCaptured(std::string("Mouse4"));
  Check(effect.kind == Effect::kChanged && backend.Get("eatlead_keys.rt") == "LMB,Mouse4",
        "a captured key is added");
  menu.Handle(Command::kAccept);
  effect = menu.OnCaptured(std::string("Mouse4"));
  Check(effect.kind == Effect::kNone && backend.Get("eatlead_keys.rt") == "LMB,Mouse4",
        "the same key twice is not added");
  menu.Handle(Command::kAccept);
  Check(menu.Handle(Command::kBack).kind == Effect::kNone && menu.GetState() == State::kBrowse && menu.IsOpen(),
        "B during a capture cancels it, the menu stays open");
  menu.Handle(Command::kAccept);
  Check(menu.OnCaptured(std::nullopt).kind == Effect::kNone && backend.Get("eatlead_keys.rt") == "LMB,Mouse4",
        "a canceled capture changes nothing");
  menu.Handle(Command::kAlt);
  Check(backend.Get("eatlead_keys.rt") == "LMB", "X removes the last key");
  menu.Handle(Command::kAlt);
  Check(backend.Get("eatlead_keys.rt").empty() &&
            menu.ValueText(*menu.Current(), Lang::kEnglish) == "(none)",
        "and the last one, leaving it unbound");
  menu.Handle(Command::kDefault);
  Check(backend.Get("eatlead_keys.rt") == "LMB", "Y restores the default keys");
}

void TestResetAndLocks() {
  FakeBackend backend;
  backend.entries["gpu.resolution_scale_x"] = {"1", "1", "2", Mode::kRestart};
  backend.entries["gpu.resolution_scale_y"] = {"1", "1", "2", Mode::kRestart};
  backend.entries["eatlead.skip_intro"].value = "true";
  Menu menu(backend, Rows());
  menu.Open();
  menu.SetPage(Page::kGraphics);
  Check(GoTo(menu, "row.res_scale"), "resolution scale row");
  menu.Handle(Command::kDefault);
  Check(backend.Get("gpu.resolution_scale_x") == "2" && backend.Get("gpu.resolution_scale_y") == "2",
        "Y resets to OUR default (2x), not the SDK's (1x)");

  // Reset page asks first, and only touches its page.
  backend.entries["eatlead.fov"].value = "90";
  Check(GoTo(menu, "row.reset_page"), "reset page row");
  Effect effect = menu.Handle(Command::kAccept);
  Check(menu.GetState() == State::kConfirmResetPage && backend.Get("eatlead.fov") == "90",
        "reset page asks first");
  menu.Handle(Command::kBack);
  Check(menu.GetState() == State::kBrowse && backend.Get("eatlead.fov") == "90", "B declines");
  menu.Handle(Command::kAccept);
  effect = menu.Handle(Command::kAccept);
  Check(effect.kind == Effect::kChanged && SameValue(backend.Get("eatlead.fov"), "50"), "A confirms");
  Check(backend.Get("eatlead.skip_intro") == "true", "another page is left alone");

  menu.SetPage(Page::kGameplay);
  Check(GoTo(menu, "row.reset_all"), "reset all row");
  menu.Handle(Command::kAccept);
  menu.Handle(Command::kAccept);
  Check(backend.Get("eatlead.skip_intro") == "false", "reset all reaches every page");

  // A locked setting (command line) cannot change.
  backend.entries["eatlead.no_min_load_time"].locked = true;
  Check(GoTo(menu, "row.faster_loads"), "faster loads row");
  const std::string before = backend.Get("eatlead.no_min_load_time");
  menu.Handle(Command::kAccept);
  menu.Handle(Command::kDefault);
  Check(backend.Get("eatlead.no_min_load_time") == before, "locked rows do not change");
  Check(menu.AppliesText(*menu.Current(), Lang::kEnglish) == "Locked", "and say so");
}

void TestRestart() {
  FakeBackend backend;
  backend.entries["eatlead.fps"].mode = Mode::kRestart;
  Menu menu(backend, Rows());
  menu.Open();
  Check(menu.Handle(Command::kAlt).kind == Effect::kNone, "X does nothing with no pending change");
  GoTo(menu, "row.fps");
  menu.Handle(Command::kRight);
  Check(menu.Handle(Command::kAlt).kind == Effect::kRestart, "X restarts at once in the front end");

  menu.SetInLevel(true);
  Effect effect = menu.Handle(Command::kAlt);
  Check(effect.kind == Effect::kNone && menu.GetState() == State::kConfirmRestart, "in a level it asks");
  Check(menu.Handle(Command::kDown).kind == Effect::kNone && menu.GetState() == State::kConfirmRestart,
        "the question waits for A or B");
  Check(menu.Handle(Command::kBack).kind == Effect::kNone && menu.IsOpen(), "B keeps playing");
  menu.Handle(Command::kAlt);
  Check(menu.Handle(Command::kAccept).kind == Effect::kRestart, "A restarts");

  // Updater rows: tagged Next start, never counted in the banner.
  FakeBackend updater;
  Menu menu2(updater, Rows());
  menu2.Open();
  menu2.SetPage(Page::kUpdates);
  GoTo(menu2, "row.channel");
  Check(menu2.AppliesText(*menu2.Current(), Lang::kEnglish) == "Next start", "updater: next start");
  menu2.Handle(Command::kRight);
  Check(menu2.PendingCount() == 0, "updater changes do not ask for a restart");
  GoTo(menu2, "row.rollback");
  menu2.Handle(Command::kAccept);
  Check(menu2.GetState() == State::kConfirmRollback, "rollback asks");
  menu2.Handle(Command::kAccept);
  Check(updater.Get("updater.rollback_on_next_start") == "true" &&
            menu2.ValueText(*menu2.Current(), Lang::kEnglish) == "Scheduled",
        "rollback scheduled");
  menu2.Handle(Command::kAccept);
  Check(updater.Get("updater.rollback_on_next_start") == "false", "A again unschedules it");

  // No previous version kept (a Setup install): no Rollback row, unless one is already scheduled.
  FakeBackend fresh;
  Menu menu4(fresh, Rows());
  menu4.Open();
  menu4.SetPage(Page::kUpdates);
  Check(GoTo(menu4, "row.rollback"), "rollback row shown while unknown");
  menu4.SetRollbackAvailable(false);
  Check(!GoTo(menu4, "row.rollback") && GoTo(menu4, "row.verify"), "no previous version: row hidden");
  fresh.Set("updater.rollback_on_next_start", "true");
  Check(GoTo(menu4, "row.rollback"), "a scheduled rollback can still be taken back");

  // Resume on launch: registered restart-required (the SDK marks it pending), but its row is
  // Next start, so it is not counted and X does not restart for it (review SW1).
  FakeBackend resume;
  resume.entries["eatlead.resume_on_launch"].mode = Mode::kRestart;
  Menu menu3(resume, Rows());
  menu3.Open();
  menu3.SetPage(Page::kGameplay);
  Check(GoTo(menu3, "row.resume"), "resume row on Game");
  Check(menu3.AppliesText(*menu3.Current(), Lang::kEnglish) == "Next start", "resume: next start");
  menu3.Handle(Command::kAccept);
  Check(resume.Get("eatlead.resume_on_launch") == "true" && resume.Pending("eatlead.resume_on_launch"),
        "resume turned on, pending in the registry");
  Check(menu3.PendingCount() == 0, "resume is not counted in the banner");
  Check(menu3.Handle(Command::kAlt).kind == Effect::kNone, "X does not restart for resume");
}

// "Switch save": the save picker shows before the title starts, so the row is a restart, counted in
// the banner, with the checkpoint question in a level. Nothing changes the slot while playing.
void TestSwitchSave() {
  FakeBackend backend;
  backend.entries["save_slots.choose_on_next_start"].mode = Mode::kRestart;
  Menu menu(backend, Rows());
  menu.Open();
  menu.SetPage(Page::kGameplay);
  Check(GoTo(menu, "row.switch_save"), "switch save row on Game");
  Check(menu.AppliesText(*menu.Current(), Lang::kEnglish) == "Restart", "switch save: restart tag");
  menu.Handle(Command::kAccept);
  Check(backend.Get("save_slots.choose_on_next_start") == "true" &&
            menu.ValueText(*menu.Current(), Lang::kEnglish) == "Scheduled",
        "switch save scheduled");
  Check(menu.PendingCount() == 1, "counted in the restart banner");
  menu.SetInLevel(true);
  menu.Handle(Command::kAlt);
  Check(menu.GetState() == State::kConfirmRestart, "in a level, restarting asks first");
  Check(menu.Handle(Command::kBack).kind == Effect::kNone && menu.IsOpen(), "B keeps playing");
  menu.Handle(Command::kAccept);
  Check(backend.Get("save_slots.choose_on_next_start") == "false", "A again unschedules it");

  // The save picker's text: every language, the same placeholders as English.
  int keys = 0;
  for (std::string_view key : StringKeys()) {
    if (!key.starts_with("slots.")) continue;
    ++keys;
    Check(IsComplete(key), "string in all 5 languages: " + std::string(key));
    const std::string_view english = Tr(Lang::kEnglish, key);
    for (int lang = 1; lang < static_cast<int>(Lang::kCount); ++lang) {
      const std::string_view text = Tr(static_cast<Lang>(lang), key);
      for (const char* token : {"{n}", "{name}", "{time}", "{detail}"}) {
        Check((english.find(token) == std::string_view::npos) == (text.find(token) == std::string_view::npos),
              "same placeholders: " + std::string(key) + " " + token);
      }
    }
  }
  Check(keys >= 30, "the save picker's strings are in the table");
  for (const char* key : {"key.Return", "key.Escape", "key.Delete", "prompt.no", "prompt.select"}) {
    Check(IsComplete(key), std::string("picker uses ") + key);
  }
}

void TestPadNav() {
  PadNav nav;
  auto has = [](const std::vector<Command>& commands, Command c) {
    return std::find(commands.begin(), commands.end(), c) != commands.end();
  };
  nav.Reset(0x1000);  // A held while the menu opens
  Check(nav.Update(0x1000, 0, 0, 0.0).empty(), "a button held at open is not a press");
  Check(nav.Update(0x0000, 0, 0, 0.1).empty(), "release");
  Check(has(nav.Update(0x1000, 0, 0, 0.2), Command::kAccept), "the next press is");
  Check(nav.Update(0x1000, 0, 0, 0.3).empty(), "holding A does not repeat");
  Check(has(nav.Update(0x2000, 0, 0, 0.4), Command::kBack), "B is back");
  Check(has(nav.Update(0x0010, 0, 0, 0.5), Command::kBack), "START is back");
  Check(has(nav.Update(0x0020, 0, 0, 0.6), Command::kBack), "BACK is back");
  Check(has(nav.Update(0x4000, 0, 0, 0.7), Command::kAlt) && has(nav.Update(0x8000, 0, 0, 0.8), Command::kDefault),
        "X and Y");
  Check(has(nav.Update(0x0100, 0, 0, 0.9), Command::kPrevPage) && has(nav.Update(0x0200, 0, 0, 1.0), Command::kNextPage),
        "LB and RB");

  // Polls at 60 Hz, as the game reads the pad, from `from` up to `to`: the downs seen.
  auto downs = [&nav](uint16_t buttons, double from, double to) {
    int n = 0;
    for (double t = from; t < to; t += 1.0 / 60.0) {
      for (Command c : nav.Update(buttons, 0, 0, t)) n += c == Command::kDown;
    }
    return n;
  };
  // D-pad down held: one step, then repeats after the delay.
  downs(0, 1.9, 2.0);
  Check(has(nav.Update(0x0002, 0, 0, 2.0), Command::kDown), "first step at once");
  Check(downs(0x0002, 2.01, 2.39) == 0, "no repeat before the delay");
  Check(downs(0x0002, 2.39, 2.43) == 1, "repeat after 0.4 s");
  Check(downs(0x0002, 2.43, 2.43 + 0.08 * 5) == 5, "then every 0.08 s");
  // A stall while it is held: the gap is not hold time (review SR3).
  downs(0, 2.9, 3.0);
  Check(has(nav.Update(0x0002, 0, 0, 3.0), Command::kDown), "a press");
  Check(nav.Update(0x0002, 0, 0, 4.0).empty(), "a 1 s stall with it held does not repeat");
  // 0.25 s of the stall counts (kMaxPollGap), then 0.15 s after it: the repeat at 4.15 s.
  Check(downs(0x0002, 4.0, 4.13) == 0, "nor right after it");
  Check(downs(0x0002, 4.13, 4.17) == 1, "the repeat comes after 0.4 s of polled hold");
  Check(nav.Update(0, 0, 0, 4.6).empty(), "release");
  // At 5 fps (a read every 0.21 s) the delay is still 0.4 s: the repeat on the second read after
  // the press, not the fourth.
  Check(has(nav.Update(0x0002, 0, 0, 5.0), Command::kDown), "5 fps: a press");
  Check(nav.Update(0x0002, 0, 0, 5.21).empty(), "5 fps: no repeat after 0.21 s");
  Check(has(nav.Update(0x0002, 0, 0, 5.42), Command::kDown), "5 fps: the repeat after 0.42 s");
  Check(nav.Update(0, 0, 0, 5.63).empty(), "5 fps: release");
  // Left stick works like the d-pad.
  nav.Update(0, 0, 0, 6.0);
  Check(has(nav.Update(0, 30000, 0, 6.1), Command::kRight) && has(nav.Update(0, 0, 0, 6.2), Command::kUp) == false,
        "stick right");
  Check(has(nav.Update(0, 0, 30000, 6.3), Command::kUp), "stick up");
  Check(nav.Update(0, 0, 10000, 6.4).empty(), "a small push is not a direction");
  // A direction held while the menu opens does not step or repeat.
  nav.Reset(0x0001);
  Check(nav.Update(0x0001, 0, 0, 7.0).empty() && nav.Update(0x0001, 0, 0, 8.0).empty(),
        "a held direction at open waits for release");
}


// The game's own options (eatlead_game_options.h): their rows, the switch back to the game's
// Options screen.
void TestGameOptionRows() {
  FakeBackend backend;
  backend.entries["eatlead_game.use_game_options_screen"] = {"false", "false", "false"};
  Menu menu(backend, Rows());
  menu.Open();
  const struct {
    Page page;
    const char* label;
  } kRows[] = {{Page::kDisplay, "row.brightness"},     {Page::kAudio, "row.effects_volume"},
               {Page::kAudio, "row.music_volume"},     {Page::kAudio, "row.voice_volume"},
               {Page::kAudio, "row.interface_volume"}, {Page::kControls, "row.invert_aim"},
               {Page::kControls, "row.aim_speed"}};
  for (const auto& row : kRows) {
    menu.SetPage(row.page);
    Check(GoTo(menu, row.label), std::string(row.label) + " shown");
  }
  menu.SetPage(Page::kControls);
  Check(!GoTo(menu, "row.invert_y"), "the mouse's own invert row is gone (one row for both)");
  bool layout_row = false;
  for (const Row& row : Rows()) {
    layout_row = layout_row || row.label == "row.controller_layout";
  }
  Check(!layout_row, "no Controller layout row on any page (a pad layout page of our own comes later)");

  // The volumes step by 5% and stay in 0-100%.
  menu.SetPage(Page::kAudio);
  backend.entries["eatlead_game.music_volume"].value = "0.75";
  Check(GoTo(menu, "row.music_volume"), "music row");
  Effect e = menu.Handle(Command::kRight);
  Check(e.kind == Effect::kChanged && SameValue(backend.Get("eatlead_game.music_volume"), "0.8"),
        "music 75% -> 80%");
  Check(menu.ValueText(*menu.Current(), Lang::kEnglish) == "80%", "shown as a percentage");
  backend.entries["eatlead_game.music_volume"].value = "1";
  menu.Handle(Command::kRight);
  Check(SameValue(backend.Get("eatlead_game.music_volume"), "1"), "music stops at 100%");
  Check(menu.AppliesText(*menu.Current(), Lang::kEnglish).empty(), "volumes apply now (no tag)");

  // Aim speed: the game's slider, 0.25-1.25.
  menu.SetPage(Page::kControls);
  backend.entries["eatlead_game.aim_speed"].value = "1.25";
  Check(GoTo(menu, "row.aim_speed"), "aim speed row");
  menu.Handle(Command::kRight);
  Check(SameValue(backend.Get("eatlead_game.aim_speed"), "1.25"), "aim speed stops at 1.25");
  backend.entries["eatlead_game.aim_speed"].value = "0.25";
  menu.Handle(Command::kLeft);
  Check(SameValue(backend.Get("eatlead_game.aim_speed"), "0.25"), "aim speed stops at 0.25");

  // The game's own Options screen: the rows leave PC Settings (the screen holds them).
  backend.entries["eatlead_game.use_game_options_screen"].value = "true";
  for (const auto& row : kRows) {
    menu.SetPage(row.page);
    Check(!GoTo(menu, row.label), std::string(row.label) + " hidden with the game's own screen");
  }
  menu.SetPage(Page::kGameplay);
  Check(GoTo(menu, "row.game_options_screen"), "the switch itself stays, to turn it back off");
  e = menu.Handle(Command::kAccept);
  Check(e.kind == Effect::kChanged && SameValue(backend.Get("eatlead_game.use_game_options_screen"), "false"),
        "and turns it off");
}

// Opens the report dialog from its row on the Updates page.
bool OpenReport(Menu& menu) {
  menu.SetPage(Page::kUpdates);
  if (!GoTo(menu, "row.report")) return false;
  menu.Handle(Command::kAccept);
  return menu.GetState() == State::kReport;
}

void TestReport() {
  FakeBackend backend;
  Menu menu(backend, Rows());
  menu.Open();
  // The row: on the Updates page, a button with no setting, so no tag and no value.
  menu.SetPage(Page::kUpdates);
  Check(GoTo(menu, "row.report"), "report row on the Updates page");
  Check(menu.AppliesText(*menu.Current(), Lang::kEnglish).empty() &&
            menu.ValueText(*menu.Current(), Lang::kEnglish).empty(),
        "report row: no tag, no value");
  Check(OpenReport(menu), "A opens the report dialog");
  Check(menu.GetReportPhase() == ReportPhase::kEdit && menu.GetReportItem() == ReportItem::kKind &&
            menu.GetReportKind() == 0 && menu.GetReportText().empty(),
        "the dialog opens clean, on the kind");
  const int writes = backend.writes;

  // B (and Esc, which is B to the menu) leaves the dialog for the menu, never the whole menu.
  Effect effect = menu.Handle(Command::kBack);
  Check(menu.GetState() == State::kBrowse && menu.IsOpen() && effect.kind == Effect::kNone,
        "B cancels the dialog, the menu stays open");
  Check(menu.Current() && menu.Current()->label == "row.report", "back on the report row");

  // The kind, without typing: left/right and A cycle it, wrapping.
  OpenReport(menu);
  menu.Handle(Command::kRight);
  Check(menu.GetReportKind() == 1 && ReportKinds()[1] == "crash", "right picks Crash");
  menu.Handle(Command::kLeft);
  menu.Handle(Command::kLeft);
  Check(menu.GetReportKind() == ReportKinds().size() - 1, "left wraps to the last kind");
  menu.Handle(Command::kAccept);
  Check(menu.GetReportKind() == 0, "A steps the kind too");
  // Up/down go round the items; A on the box asks for the keyboard.
  menu.Handle(Command::kDown);
  Check(menu.GetReportItem() == ReportItem::kText, "down: the text box");
  Check(menu.Handle(Command::kAccept).kind == Effect::kEditText, "A on the box: type");
  menu.Handle(Command::kDown);
  Check(menu.GetReportItem() == ReportItem::kSave, "down: Save");
  menu.Handle(Command::kRight);
  Check(menu.GetReportItem() == ReportItem::kCancel, "right: Cancel, beside Save");
  menu.Handle(Command::kDown);
  Check(menu.GetReportItem() == ReportItem::kKind, "down from Cancel wraps to the kind");
  menu.Handle(Command::kUp);
  menu.Handle(Command::kAccept);
  Check(menu.GetState() == State::kBrowse, "Cancel closes the dialog");

  // Leaving the dialog never loses what was picked or typed: the next open has it back.
  OpenReport(menu);
  menu.Handle(Command::kRight);
  menu.SetReportText("half a description");
  menu.Handle(Command::kBack);
  Check(OpenReport(menu) && menu.GetReportKind() == 1 && menu.GetReportText() == "half a description",
        "B and reopen: the kind and the text are kept");
  menu.SetReportItem(ReportItem::kCancel);
  menu.Handle(Command::kAccept);
  Check(OpenReport(menu) && menu.GetReportText() == "half a description", "Cancel and reopen: the text is kept");
  Check(menu.GetReportItem() == ReportItem::kKind, "reopen: the cursor starts on the kind");
  menu.Handle(Command::kLeft);
  menu.SetReportText("");
  menu.Handle(Command::kBack);

  // Save: the writer gets the kind and the text as typed, and the dialog waits for it.
  OpenReport(menu);
  menu.Handle(Command::kRight);
  menu.SetReportText("It froze\n  at the docks  ");
  menu.SetReportItem(ReportItem::kSave);
  effect = menu.Handle(Command::kAccept);
  Check(effect.kind == Effect::kSaveReport, "Save: write the report");
  Check(menu.ReportDescription() == "Kind of problem: Crash\n\nIt froze\n  at the docks  ",
        "the description: the kind, then the text exactly as typed");
  Check(menu.GetReportPhase() == ReportPhase::kSaving && menu.GetReportItem() == ReportItem::kClose,
        "saving: only Close");
  const uint32_t serial = menu.ReportSerial();
  for (Command command : {Command::kUp, Command::kDown, Command::kLeft, Command::kRight}) {
    menu.Handle(command);
    Check(menu.GetReportItem() == ReportItem::kClose, std::string("saving: ") + CommandName(command) + " stays on Close");
  }
  menu.Handle(Command::kUp);
  Check(menu.Handle(Command::kAccept).kind != Effect::kSaveReport, "saving: no way to a second save");
  Check(menu.GetState() == State::kBrowse && menu.ReportSerial() == serial, "Close while saving, no second save");
  // That save finishes after its dialog closed: dropped, even into a newer dialog.
  OpenReport(menu);
  ReportOutcome saved{true, false, "EatLead-problem-report-1.zip", "/home/x/Desktop", ""};
  menu.OnReportDone(serial, saved);
  Check(menu.GetReportPhase() == ReportPhase::kEdit, "a closed dialog's save does not land in the next");
  menu.SetReportItem(ReportItem::kSave);
  menu.Handle(Command::kAccept);
  Check(menu.ReportSerial() == serial + 1, "each save has its own number");
  menu.OnReportDone(serial, saved);
  Check(menu.GetReportPhase() == ReportPhase::kSaving, "an older save's outcome is ignored");
  menu.SetReportText("second try");
  menu.OnReportDone(serial + 1, saved);
  Check(menu.GetReportPhase() == ReportPhase::kSaved && menu.GetReportItem() == ReportItem::kOpenFolder,
        "saved: Open folder first");
  Check(menu.GetReportText().empty() && menu.GetReportKind() == 0, "saved: the next report starts clean");
  Check(menu.Handle(Command::kAccept).kind == Effect::kOpenFolder, "A: open the folder");
  Check(menu.GetState() == State::kReport, "opening the folder keeps the dialog");
  menu.Handle(Command::kRight);
  Check(menu.GetReportItem() == ReportItem::kClose, "right: Close");
  menu.Handle(Command::kAccept);
  Check(menu.GetState() == State::kBrowse && menu.IsOpen(), "Close: back to the menu");

  // Nothing chosen, nothing typed: an empty description (no file); the text alone stays as is.
  Check(ReportDescription(0, "").empty(), "no kind, no text: empty");
  Check(ReportDescription(0, " raw\r\n") == " raw\r\n", "text alone, as typed");
  Check(ReportDescription(2, "") == "Kind of problem: Freeze or hang\n", "kind alone");
  Check(ReportDescription(99, "x") == "x", "an unknown kind is left out");

  // The messages.
  std::string text = ReportResultText(saved, Lang::kEnglish);
  Check(text.find("EatLead-problem-report-1.zip") != std::string::npos &&
            text.find("/home/x/Desktop") != std::string::npos,
        "saved: names the file and the folder");
  Check(text.find("whoever invited you") != std::string::npos && text.find("GitHub") != std::string::npos,
        "saved: who to send it to");
  Check(text.find("Desktop couldn't") == std::string::npos, "saved on the Desktop: no fallback line");
  saved.fallback = true;
  Check(ReportResultText(saved, Lang::kEnglish).find("Desktop couldn't be used") != std::string::npos,
        "fallback: says so");
  const ReportOutcome failed{false, false, "", "/x/logs", "Couldn't write the report in /x (is the disk full?)"};
  text = ReportResultText(failed, Lang::kEnglish);
  Check(text.find("couldn't be saved") != std::string::npos && text.find("disk full") != std::string::npos &&
            text.find("/x/logs") != std::string::npos,
        "failed: why, and where the logs are");
  Check(ReportResultText(failed, Lang::kGerman).find("/x/logs") != std::string::npos, "failed, German: the folder");
  // A failure lands like a save, with Open folder for the logs.
  OpenReport(menu);
  menu.SetReportText("after a failure");
  menu.SetReportItem(ReportItem::kSave);
  menu.Handle(Command::kAccept);
  menu.OnReportDone(menu.ReportSerial(), failed);
  Check(menu.GetReportPhase() == ReportPhase::kFailed && menu.GetReportItem() == ReportItem::kOpenFolder,
        "failed: Open folder (the logs) first");
  Check(menu.GetReportText() == "after a failure", "failed: the text is kept for another try");
  menu.OnReportDone(menu.ReportSerial(), ReportOutcome{});
  Check(menu.GetReportPhase() == ReportPhase::kFailed, "an outcome lands once");
  menu.Handle(Command::kBack);
  Check(menu.GetState() == State::kBrowse, "B after a failure: back to the menu");
  // A failure with no folder offers Close only.
  OpenReport(menu);
  menu.SetReportItem(ReportItem::kSave);
  menu.Handle(Command::kAccept);
  menu.OnReportDone(menu.ReportSerial(), ReportOutcome{false, false, "", "", "no writer"});
  Check(menu.ReportItems() == std::vector<ReportItem>{ReportItem::kClose} &&
            menu.GetReportItem() == ReportItem::kClose,
        "failed, no folder: Close only");
  menu.Handle(Command::kBack);
  Check(backend.writes == writes, "the dialog changes no setting");
  // Closing the whole menu from the dialog's state (the panel closing) leaves nothing behind.
  OpenReport(menu);
  menu.Close();
  menu.Open();
  Check(menu.GetState() == State::kBrowse, "the menu reopens browsing, not in the dialog");
}

}  // namespace

// Display type: TV is the console's BT.709 (2, the SDK's default), PC monitor is sRGB (1). Live,
// and asks the game for a ramp rebuild only when the setting changes.
void TestDisplayType() {
  const Row* found = nullptr;
  for (const Row& row : Rows()) {
    if (row.label == "row.display_type") found = &row;
  }
  Check(found && found->page == Page::kDisplay, "display type row on Display");
  if (!found) return;
  const Row& row = *found;
  Check(row.setting == "kernel.display_gamma_type" && row.control == Control::kChoice,
        "display type is a choice on kernel.display_gamma_type");
  Check(row.choices.size() == 2, "two display types");
  if (row.choices.size() != 2) return;
  Check(row.choices[0].label == "val.display_tv" && row.choices[0].assigns.size() == 1 &&
            row.choices[0].assigns[0].setting == "kernel.display_gamma_type" &&
            row.choices[0].assigns[0].value == "2",
        "TV sets type 2 (BT.709)");
  Check(row.choices[1].label == "val.display_pc" && row.choices[1].assigns.size() == 1 &&
            row.choices[1].assigns[0].setting == "kernel.display_gamma_type" &&
            row.choices[1].assigns[0].value == "1",
        "PC monitor sets type 1 (sRGB)");

  FakeBackend backend;
  auto& entry = backend.entries["kernel.display_gamma_type"];
  entry = {"2", "2", "2"};
  Menu menu(backend, Rows());
  menu.Open();
  Check(GoTo(menu, "row.display_type"), "display type row shown");
  Check(menu.ValueText(*menu.Current(), Lang::kEnglish) == "TV (like the console)", "default is TV");
  Check(!menu.DiffersFromDefault(*menu.Current()), "TV is the default");
  menu.Handle(Command::kRight);
  Check(backend.Get("kernel.display_gamma_type") == "1", "Right picks PC monitor (1)");
  Check(menu.ValueText(*menu.Current(), Lang::kEnglish) == "PC monitor", "shows PC monitor");
  Check(menu.ValueText(*menu.Current(), Lang::kFrench) == "Écran PC", "in French");
  Check(menu.GetApplies(*menu.Current()) != Applies::kRestart &&
            menu.AppliesText(*menu.Current(), Lang::kEnglish).empty() && menu.PendingCount() == 0,
        "display type applies live, no restart");
  Check(Tr(Lang::kEnglish, "help.display_type").find("Changes straight away") != std::string_view::npos,
        "its help says it is live");
  menu.Handle(Command::kDefault);
  Check(backend.Get("kernel.display_gamma_type") == "2", "Y goes back to TV");
  backend.entries.erase("kernel.display_gamma_type");
  Check(!GoTo(menu, "row.display_type"), "hidden with an SDK without the setting");

  display_type::RampRefresh refresh(5);
  Check(!refresh.OnFrame(5), "unchanged since install: the game's own first ramp has it");
  Check(!refresh.OnFrame(5), "unchanged: no rebuild");
  Check(refresh.OnFrame(6), "changed: rebuild");
  Check(!refresh.OnFrame(6), "once per change");

  // Changed after install (and so maybe after the game's first ramp build) but before the first
  // frame, e.g. from the F4 list during an intro logo movie: the first frame must ask.
  display_type::RampRefresh early(5);
  Check(early.OnFrame(7), "changed before the first frame: rebuild");
  Check(!early.OnFrame(7), "and only once");
  Check(!early.OnFrame(std::nullopt), "the setting going away is not a change to apply");

  display_type::RampRefresh missing(std::nullopt);
  Check(!missing.OnFrame(std::nullopt) && !missing.OnFrame(std::nullopt),
        "not registered: nothing to do");
}

// Under Recomp Launcher our updater is off: its rows give way to a note, Reset leaves their settings
// alone, and verify, the wizard and Report a problem still work. Without it, the page is as before.
void TestRecompLauncher() {
  const auto labels = [](const Menu& menu) {
    std::vector<std::string> out;
    for (const Row* row : menu.Visible()) out.push_back(row->label);
    return out;
  };
  const std::vector<std::string> ours = {"row.check_updates", "row.channel", "row.interval", "row.keep_previous",
                                         "row.rollback"};
  const auto shows = [&](const Menu& menu, const std::string& label) {
    const auto visible = labels(menu);
    return std::find(visible.begin(), visible.end(), label) != visible.end();
  };

  FakeBackend usual;
  Menu before(usual, Rows());
  before.Open();
  before.SetPage(Page::kUpdates);
  Check(labels(before) == std::vector<std::string>({"row.check_updates", "row.channel", "row.interval",
                                                    "row.keep_previous", "row.rollback", "row.verify", "row.wizard",
                                                    "row.report", "row.reset_page"}),
        "without the launcher: the Updates page as before, no launcher note");

  FakeBackend backend;
  Menu menu(backend, Rows());
  menu.SetUpdatesByRecompLauncher(true);
  menu.Open();
  menu.SetPage(Page::kUpdates);
  for (const std::string& label : ours) Check(!shows(menu, label), "launcher: hides " + label);
  // Even a rollback scheduled before (which would otherwise keep its row).
  backend.Set("updater.rollback_on_next_start", "true");
  Check(!shows(menu, "row.rollback"), "launcher: hides a scheduled rollback too");
  backend.Set("updater.rollback_on_next_start", "false");
  Check(labels(menu) == std::vector<std::string>({"row.launcher_updates", "row.verify", "row.wizard", "row.report",
                                                  "row.reset_page"}),
        "launcher: the note first, then verify, wizard, report, reset");
  Check(GoTo(menu, "row.launcher_updates"), "launcher note row");
  Check(menu.AppliesText(*menu.Current(), Lang::kEnglish).empty() &&
            menu.ValueText(*menu.Current(), Lang::kEnglish).empty(),
        "launcher note: no tag, no value");
  Check(!menu.Current()->Selectable(), "launcher note: the help bar offers no Select");
  const int writes = backend.writes;
  Check(menu.Handle(Command::kAccept).kind == Effect::kNone && menu.GetState() == State::kBrowse &&
            backend.writes == writes,
        "launcher note: A does nothing");
  Check(OpenReport(menu), "launcher: Report a problem still opens");
  menu.Handle(Command::kBack);

  // Reset on this page leaves the hidden updater settings as they were.
  backend.Set("updater.check_on_startup", "true");
  backend.entries["updater.check_on_startup"].ours = "false";
  backend.Set("installer.run_wizard", "true");
  GoTo(menu, "row.reset_page");
  menu.Handle(Command::kAccept);
  menu.Handle(Command::kAccept);
  Check(backend.Get("updater.check_on_startup") == "true", "launcher: reset page leaves updater settings");
  Check(backend.Get("installer.run_wizard") == "false", "launcher: reset page still resets the shown rows");
  // Reset all too.
  menu.SetPage(Page::kGameplay);
  GoTo(menu, "row.reset_all");
  menu.Handle(Command::kAccept);
  menu.Handle(Command::kAccept);
  Check(backend.Get("updater.check_on_startup") == "true", "launcher: reset all leaves updater settings");

  // The same reset without the launcher resets them, as before.
  usual.Set("updater.check_on_startup", "true");
  usual.entries["updater.check_on_startup"].ours = "false";
  GoTo(before, "row.reset_page");
  before.Handle(Command::kAccept);
  before.Handle(Command::kAccept);
  Check(usual.Get("updater.check_on_startup") == "false", "without the launcher: reset page resets updater settings");
}

int main() {
  TestGameOptionRows();
  TestStrings();
  TestValues();
  TestNavigation();
  TestChanges();
  TestVisibility();
  TestBindings();
  TestResetAndLocks();
  TestRestart();
  TestSwitchSave();
  TestPadNav();
  TestReport();
  TestDisplayType();
  TestRecompLauncher();
  if (g_failures == 0) {
    std::printf("settings_menu_logic_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}

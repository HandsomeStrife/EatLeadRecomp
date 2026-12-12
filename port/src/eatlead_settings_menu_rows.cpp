// eatlead - the PC Settings menu's rows: every player option of the port, the SDK and the
// launcher, in page order. A row whose setting is not registered (a driver that is not loaded, a
// feature not merged yet) is hidden, so rows for settings still on their way can sit here already.
// When each one applies: notes/settings-menu.md section 1, checked in notes section 11.

#include "eatlead_settings_menu_logic.h"

#include "eatlead_display_type_logic.h"

#include <algorithm>
#include <initializer_list>
#include <string>
#include <utility>

namespace eatlead::settings_menu {

namespace {

using Values = std::initializer_list<std::pair<const char*, const char*>>;

Row Toggle(Page page, const char* id, const char* setting) {
  Row row;
  row.page = page;
  row.label = std::string("row.") + id;
  row.help = std::string("help.") + id;
  row.control = Control::kToggle;
  row.setting = setting;
  return row;
}

// One setting, one value per choice: {label, value}.
Row Pick(Page page, const char* id, const char* setting, Values values) {
  Row row = Toggle(page, id, setting);
  row.control = Control::kChoice;
  for (const auto& [label, value] : values) {
    row.choices.push_back({label, {{setting, value}}});
  }
  return row;
}

Row Slider(Page page, const char* id, const char* setting, double min, double max, double step,
           Number number) {
  Row row = Toggle(page, id, setting);
  row.control = Control::kSlider;
  row.min = min;
  row.max = max;
  row.step = step;
  row.number = number;
  return row;
}

Row Button(Page page, const char* id, const char* setting, Action action) {
  Row row = Toggle(page, id, setting);
  row.control = Control::kAction;
  row.action = action;
  return row;
}

Row Advanced(Page page) {
  Row row;
  row.page = page;
  row.label = "row.advanced";
  row.help = "help.advanced";
  row.control = Control::kAdvanced;
  return row;
}

Row VisibleIf(Row row, const char* setting, std::initializer_list<const char*> values) {
  row.visible_setting = setting;
  row.visible_values.assign(values.begin(), values.end());
  return row;
}

Row AdvancedRow(Row row) {
  row.advanced = true;
  return row;
}

Row WithApplies(Row row, Applies applies) {
  row.applies = applies;
  return row;
}

// The game's own options (eatlead_game_options.h): hidden while the game's Options screen holds
// them instead.
constexpr const char* kGameScreen = "eatlead_game.use_game_options_screen";
Row GameOption(Row row) {
  return VisibleIf(std::move(row), kGameScreen, {"false"});
}

Row ForUpdater(Row row, Updater updater) {
  row.updater = updater;
  return row;
}

constexpr const char* kBindingNames[] = {
    "a",       "b",         "x",         "y",          "lb",           "rb",        "lt",
    "rt",      "l3",        "r3",        "start",      "back",         "dpad_up",   "dpad_down",
    "dpad_left", "dpad_right", "move_forward", "move_back", "move_left", "move_right", "walk"};

// The actions a bare Shift, Ctrl or Alt can press (eatlead_kbm.shift / ctrl / alt).
Row Modifier(const char* id, const char* setting) {
  Row row = Toggle(Page::kControls, id, setting);
  row.control = Control::kChoice;
  row.help = "help.modifier";
  row.choices.push_back({"val.none", {{setting, "none"}}});
  for (const char* name : kBindingNames) {
    row.choices.push_back({std::string("action.") + name, {{setting, name}}});
  }
  return row;
}

std::vector<Row> Build() {
  std::vector<Row> rows;
  auto add = [&rows](Row row) { rows.push_back(std::move(row)); };

  // Display
  add(Pick(Page::kDisplay, "fps", "eatlead.fps", {{"=30", "30"}, {"=60", "60"}}));
  {
    Row row = Toggle(Page::kDisplay, "window", "ui.fullscreen");
    row.control = Control::kChoice;
    row.choices = {
        {"val.windowed", {{"ui.fullscreen", "false"}, {"ui.fullscreen_exclusive", "false"}}},
        {"val.borderless", {{"ui.fullscreen", "true"}, {"ui.fullscreen_exclusive", "false"}}},
        {"val.exclusive", {{"ui.fullscreen", "true"}, {"ui.fullscreen_exclusive", "true"}}},
    };
    add(row);
  }
  add(Pick(Page::kDisplay, "monitor", "ui.monitor", {{"=1", "0"}, {"=2", "1"}, {"=3", "2"}, {"=4", "3"}}));
  add(Pick(Page::kDisplay, "frame_limit", "gpu.frame_limit",
           {{"val.off", "0"}, {"=30", "30"}, {"=60", "60"}}));
  // Read when the swap chain is made (d3d12_presenter.cpp), so it needs a restart.
  add(WithApplies(Toggle(Page::kDisplay, "tearing", "gpu.d3d12.allow_tearing"), Applies::kRestart));
  add(Toggle(Page::kDisplay, "letterbox", "gpu.xenos.present_letterbox"));
  // The game's gamma: the next frame.
  add(GameOption(Slider(Page::kDisplay, "brightness", "eatlead_game.gamma", 0.0, 1.0, 0.05,
                        Number::kPercent)));
  // The display type the game's gamma ramp is converted for (SDK kernel.display_gamma_type): the
  // console's HDTV curve, or the sRGB one, which leaves the ramp as is. Applied the next frame by
  // eatlead_display_type.cpp. Hidden with an SDK that has no such setting.
  add(Pick(Page::kDisplay, "display_type", display_type::kSetting,
           {{"val.display_tv", display_type::kTv}, {"val.display_pc", display_type::kPcMonitor}}));
  add(Pick(Page::kDisplay, "cursor", "ui.cursor_timeout",
           {{"val.off", "0"}, {"=3 s", "3"}, {"=10 s", "10"}}));
  // Windows only (registered there): the shortcuts' and the window's icon.
  add(Toggle(Page::kDisplay, "disc_icon", "eatlead_icon.from_disc"));
  add(Button(Page::kDisplay, "reset_page", "", Action::kResetPage));

  // Graphics
  {
    Row row = Toggle(Page::kGraphics, "res_scale", "gpu.resolution_scale_x");
    row.control = Control::kChoice;
    for (const auto& [label, value] :
         Values{{"=1x (720p)", "1"}, {"=2x (1440p)", "2"}, {"=3x (2160p)", "3"}}) {
      row.choices.push_back(
          {label, {{"gpu.resolution_scale_x", value}, {"gpu.resolution_scale_y", value}}});
    }
    add(row);
  }
  add(Pick(Page::kGraphics, "aniso", "gpu.anisotropic_override",
           {{"val.game_choice", "-1"}, {"val.off", "0"}, {"=2x", "2"}, {"=4x", "3"}, {"=8x", "4"},
            {"=16x", "5"}}));
  add(Pick(Page::kGraphics, "upscaler", "gpu.xenos.present_effect",
           {{"val.bilinear", "bilinear"}, {"=FSR", "fsr"}, {"=CAS", "cas"}}));
  add(VisibleIf(Slider(Page::kGraphics, "sharpness", "gpu.xenos.present_cas_sharpness", 0.0, 1.0,
                       0.05, Number::kPercent),
                "gpu.xenos.present_effect", {"cas"}));
  {
    // FSR's RCAS takes a sharpness *reduction* in stops (0 is the sharpest), shown the other way.
    Row row = VisibleIf(Slider(Page::kGraphics, "sharpness", "gpu.xenos.present_fsr_sharpness_reduction",
                               0.0, 2.0, 0.1, Number::kPercent),
                        "gpu.xenos.present_effect", {"fsr"});
    row.invert = true;
    add(row);
  }
  add(Pick(Page::kGraphics, "fxaa", "gpu.xenos.swap_post_effect",
           {{"val.off", "none"}, {"=FXAA", "fxaa"}, {"val.fxaa_extreme", "fxaa_extreme"}}));
  add(Slider(Page::kGraphics, "fov", "eatlead.fov", 50, 110, 5, Number::kDegrees));
  add(Advanced(Page::kGraphics));
  add(AdvancedRow(VisibleIf(Slider(Page::kGraphics, "fsr_passes",
                                   "gpu.xenos.present_fsr_max_upsampling_passes", 1, 4, 1,
                                   Number::kInt),
                            "gpu.xenos.present_effect", {"fsr"})));
  add(AdvancedRow(Toggle(Page::kGraphics, "dither", "gpu.xenos.present_dither")));
  add(AdvancedRow(Pick(Page::kGraphics, "render_path", "gpu.d3d12.render_target_path",
                       {{"val.auto", ""}, {"=RTV", "rtv"}, {"=ROV", "rov"}})));
  add(AdvancedRow(VisibleIf(Toggle(Page::kGraphics, "depth_fix", "gpu.xenos.depth_bias_shader_offset"),
                            "gpu.d3d12.render_target_path", {"rtv", ""})));
  add(Button(Page::kGraphics, "reset_page", "", Action::kResetPage));

  // Audio: the game's four volume groups, applied by rerunning its own audio setup.
  for (const auto& [id, setting] : Values{{"effects_volume", "eatlead_game.effects_volume"},
                                          {"music_volume", "eatlead_game.music_volume"},
                                          {"voice_volume", "eatlead_game.voice_volume"},
                                          {"interface_volume", "eatlead_game.interface_volume"}}) {
    add(GameOption(Slider(Page::kAudio, id, setting, 0.0, 1.0, 0.05, Number::kPercent)));
  }
  add(Toggle(Page::kAudio, "mute_focus", "apu.mute_unfocused"));
  add(Button(Page::kAudio, "reset_page", "", Action::kResetPage));

  // Controls (keyboard and mouse)
  add(Pick(Page::kControls, "kbm_mode", "eatlead_kbm.mode",
           {{"val.auto", "auto"}, {"val.always", "kbm"}, {"val.off", "pad"}}));
  add(Pick(Page::kControls, "aim", "eatlead_kbm.aim",
           {{"val.aim_direct", "raw"}, {"val.aim_stick", "stick"}}));
  {
    Row row = Slider(Page::kControls, "sensitivity", "eatlead_kbm.sensitivity", 0.0005, 0.5, 1.1,
                     Number::kSensitivity);
    row.log_scale = true;
    add(row);
  }
  add(VisibleIf(Slider(Page::kControls, "zoom_sens", "eatlead_kbm.zoom_sensitivity", 0.05, 2.0,
                       0.05, Number::kTimes),
                "eatlead_kbm.aim", {"raw"}));
  add(VisibleIf(Slider(Page::kControls, "stick_rate", "eatlead_kbm.stick_turn_rate", 5, 2000, 5,
                       Number::kDegrees),
                "eatlead_kbm.aim", {"stick"}));
  // The controller's (the game's Invert Aim Pitch) and the mouse's, as one.
  add(GameOption(Toggle(Page::kControls, "invert_aim", "eatlead_game.invert_aim")));
  add(Toggle(Page::kControls, "aim_assist", "eatlead_kbm.aim_assist"));
  add(Slider(Page::kControls, "walk", "eatlead_kbm.walk_scale", 0.1, 1.0, 0.05, Number::kPercent));
  add(Modifier("shift", "eatlead_kbm.shift"));
  add(Modifier("ctrl", "eatlead_kbm.ctrl"));
  add(Modifier("alt", "eatlead_kbm.alt"));
  add(Toggle(Page::kControls, "prompt_icons", "eatlead_kbm.prompt_icons"));
  // The controller: the game's Aim Speed. (The game's Controller Layout screen is reached only
  // through its Options, which PC Settings replaces; a pad layout page of our own comes later.)
  add(GameOption(Slider(Page::kControls, "aim_speed", "eatlead_game.aim_speed", 0.25, 1.25, 0.05,
                        Number::kTimes)));
  // The SDK's pad settings, read on every poll.
  add(Toggle(Page::kControls, "vibration", "hid.vibration"));
  for (const auto& [id, setting] : Values{{"deadzone_l", "hid.left_stick_deadzone"},
                                          {"deadzone_r", "hid.right_stick_deadzone"}}) {
    Row row = Slider(Page::kControls, id, setting, 0.0, 0.5, 0.05, Number::kPercent);
    row.help = "help.deadzone";
    add(row);
  }
  add(Button(Page::kControls, "reset_page", "", Action::kResetPage));

  // Key bindings
  for (const char* name : kBindingNames) {
    Row row;
    row.page = Page::kKeys;
    row.label = std::string("action.") + name;
    row.help = "help.binding";
    row.control = Control::kBinding;
    row.setting = std::string("eatlead_keys.") + name;
    add(row);
  }
  add(Button(Page::kKeys, "reset_page", "", Action::kResetPage));

  // Game
  add(Pick(Page::kGameplay, "language", "kernel.user_language",
           {{"val.follow_system", "0"}, {"=English", "1"}, {"=Français", "4"}, {"=Deutsch", "3"},
            {"=Italiano", "6"}, {"=Español", "5"}}));
  add(Toggle(Page::kGameplay, "skip_intro", "eatlead.skip_intro"));
  add(Toggle(Page::kGameplay, "skippable", "eatlead.always_skippable_cutscenes"));
  add(Toggle(Page::kGameplay, "auto_skip", "eatlead.auto_skip_cutscenes"));
  add(Toggle(Page::kGameplay, "faster_loads", "eatlead.no_min_load_time"));
  add(Toggle(Page::kGameplay, "faster_saves", "eatlead.no_save_message_hold"));
  add(Toggle(Page::kGameplay, "pause_focus", "eatlead.pause_on_focus_loss"));
  // Only with the SDL input driver.
  add(Toggle(Page::kGameplay, "pad_focus", "hid.sdl.background_events"));
  // Read at start-up only; a restart now would resume at once, so it waits for the next start.
  add(WithApplies(Toggle(Page::kGameplay, "resume", "eatlead.resume_on_launch"), Applies::kNextStart));
  // The save picker shows before the title starts, so switching needs a restart; the menu offers
  // it, with the checkpoint warning in a level. The slot itself can never change while playing.
  add(WithApplies(Button(Page::kGameplay, "switch_save", "save_slots.choose_on_next_start", Action::kChooseSave),
                  Applies::kRestart));
  add(Toggle(Page::kGameplay, "quit_items", "eatlead_quit.menu_items"));
  add(Toggle(Page::kGameplay, "game_options_screen", kGameScreen));
  add(Button(Page::kGameplay, "reset_page", "", Action::kResetPage));
  add(Button(Page::kGameplay, "reset_all", "", Action::kResetAll));

  // Updates and game files: the launcher reads these before the game starts. Under Recomp Launcher
  // our updater is off: its rows give way to a note that the launcher updates the game.
  add(ForUpdater(Button(Page::kUpdates, "launcher_updates", "", Action::kNone), Updater::kRecompLauncher));
  add(ForUpdater(WithApplies(Toggle(Page::kUpdates, "check_updates", "updater.check_on_startup"), Applies::kNextStart),
                 Updater::kOurs));
  add(ForUpdater(WithApplies(Pick(Page::kUpdates, "channel", "updater.channel",
                                  {{"val.stable", "stable"}, {"val.beta", "beta"}}),
                             Applies::kNextStart),
                 Updater::kOurs));
  add(ForUpdater(WithApplies(Pick(Page::kUpdates, "interval", "updater.check_interval_hours",
                                  {{"=1 h", "1"}, {"=3 h", "3"}, {"=6 h", "6"}, {"=12 h", "12"},
                                   {"=24 h", "24"}, {"=72 h", "72"}, {"=168 h", "168"}}),
                             Applies::kNextStart),
                 Updater::kOurs));
  add(ForUpdater(WithApplies(Toggle(Page::kUpdates, "keep_previous", "updater.keep_previous_version"),
                             Applies::kNextStart),
                 Updater::kOurs));
  add(ForUpdater(Button(Page::kUpdates, "rollback", "updater.rollback_on_next_start", Action::kRollback),
                 Updater::kOurs));
  add(Button(Page::kUpdates, "verify", "installer.verify_on_next_start", Action::kVerify));
  add(Button(Page::kUpdates, "wizard", "installer.run_wizard", Action::kWizard));
  // Opens its own dialog: no setting.
  add(Button(Page::kUpdates, "report", "", Action::kReport));
  add(Button(Page::kUpdates, "reset_page", "", Action::kResetPage));
  return rows;
}

}  // namespace

std::vector<std::string> Row::Settings() const {
  std::vector<std::string> names;
  auto add = [&names](const std::string& name) {
    if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end()) {
      names.push_back(name);
    }
  };
  add(setting);
  for (const Choice& choice : choices) {
    for (const Assign& assign : choice.assigns) {
      add(assign.setting);
    }
  }
  return names;
}

const std::vector<Row>& Rows() {
  static const std::vector<Row> rows = Build();
  return rows;
}

}  // namespace eatlead::settings_menu

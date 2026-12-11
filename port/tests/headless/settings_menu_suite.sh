#!/bin/bash
# Headless checks for the PC Settings menu (notes/settings-menu.md). Needs the Linux Release build
# and the disc (see port/tests/README.md). The menu is opened by
# eatlead_settings_menu.debug_open_after_s and driven by autoplay pad presses, which pass through
# the pad filter chain like a real pad. The panel is not drawn headless; the log shows what it did.
# Usage: settings_menu_suite.sh [A I R L T]. Exit code = failures.
#   A  change, reset (to our defaults), close; the config file is written
#   I  input isolation: the game sees no input while the menu is open, and does again after it
#   R  restart now: a setting the game holds while it runs (the language) is written into the
#      config file and the new process starts with it
#   L  in a level, restart now asks first
#   T  the front end left idle with the menu open (attract movie, timeouts)
#   C  key capture on the Key bindings page: add a key, remove it, a capture that times out
#   O  the PC Settings row at the end of the game's Options, from the main menu: its op is
#      consumed, the A that opens and the B that closes the panel don't reach the game
#   P  the same from the pause menu in a level
#   N  with the quit items off (eatlead_quit.menu_items=false), PC Settings is still in Options
#   V  vibration off while the UI thread stalls (review SW3): the motor stop must not deadlock the game
#   K  vibration turned off and the panel closed by the keyboard in one UI frame (review SW4): the
#      motor stop still runs on the next poll, with the panel closed
#   E  Report a problem (Updates page): the dialog opens, a kind is picked, the text (debug: a pad
#      can't type) and the kind go into what-happened.txt exactly as typed, this run's own log is in
#      the zip up to the save, B leaves the dialog and then the menu, and the game goes on
#   F  the same with a "Desktop" that can't be written: saved in the fallback folder, said so
#   W  the rows added last (cursor hiding, vibration, stick dead zones, controller in the
#      background, resume on launch): each one changes, is written to the config file, and is what the next start loads
set -u
here=$(cd "$(dirname "$0")" && pwd)
# A folder of its own per run unless one is given, so runs at the same time (or a later run) never
# share a config file, a cache or a log. run_game.sh reads it from the environment.
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests/settings-$(date +%Y%m%d-%H%M%S)-$$}
export EATLEAD_TEST_OUT=$out
echo "output: $out"
fails=0
pass() { echo "PASS $1: $2"; }
fail() { echo "FAIL $1: $2"; fails=$((fails + 1)); }
# The game's lines: without autoplay's echo of its own wait_for patterns, which would match them.
game_lines() { grep -vE "autoplay: (wait_for '|line [0-9]+: wait_for)" "$1" 2>/dev/null; }
check() {  # check <desc> <run> <has|lacks> <extended regex> [file]
  local f=${5:-$out/$2/all.log} n
  n=$(game_lines "$f" | grep -cE -- "$4"); n=${n:-0}
  if { [ "$3" = has ] && [ "$n" -gt 0 ]; } || { [ "$3" = lacks ] && [ "$n" -eq 0 ]; }; then
    pass "$2" "$1"; else fail "$2" "$1 (matches=$n)"; fi
}
script() {  # script <run> <text>: writes the run's script, prints its path
  local f="$out/$1.autoplay.txt"; mkdir -p "$out"; printf '%s\n' "$2" > "$f"; echo "$f"
}
# Lines of a log between the first line matching $2 and the first later line matching $3.
between() {
  game_lines "$1" | awk -v a="$2" -v b="$3" '$0 ~ a && !s {s=1; next} s && $0 ~ b {exit} s {print}'
}
# Every test has its own config file: without one the launcher's per-user config would be written.
run() {  # run <label> <secs> <script> [args]
  local label=$1 secs=$2 f=$3; shift 3
  "$here/run_game.sh" "$label" "$secs" "--eatlead.autoplay=$f" \
    "--app.config_file=$out/$label.toml" "$@"
}
TO_MENU='wait_for eatlead: loading maps.ce314ea5f3f1f99e\.map 300
wait 8
press START
wait 4
press A'
# Into level 1 (New, then the difficulty and the Intro movie).
TO_LEVEL='wait_for eatlead: loading maps.ce314ea5f3f1f99e\.map 300
wait 5
press START
wait 4
press A
wait 5
press A
wait 5
press A
wait 5
press A'
press_n() { for _ in $(seq 1 "$2"); do printf 'press %s\nwait 0.4\n' "$1"; done; }

# Options: the eight game rows, then PC Settings. A is held: the press that opens the panel must
# not be taken inside it.
TO_PC_SETTINGS="press A
wait 4
marker in options
$(press_n DOWN 8)
marker on pc settings
hold A
wait 1
release A"
# B is held while the panel closes, so it must not reach the game: Options is still up with PC
# Settings focused, UP and A open Controller Layout, then B leaves it and B leaves Options.
CLOSE_PANEL="wait_for settings_menu: opened 20
wait 2
hold B
wait_for settings_menu: closed 10
wait 1
release B
wait 3
marker after close
press UP
wait 1
press A
wait 3
press B
wait 2
press B
wait 3"
# The checks O and P share: check_row <run>.
check_row() {
  local log=$out/$1/all.log n
  check "A on PC Settings opens the panel" "$1" has "settings_menu: opened \(Options row\)"
  check "the row's ShowDialog(DG_Options) is consumed" "$1" has "eatlead_dialog_ops: show op [0-9A-F]+ consumed"
  n=$(between "$log" "settings_menu: opened" "settings_menu: closed" | grep -c "settings_menu: accept")
  if [ "$n" -eq 0 ]; then pass "$1" "the held A that opened the panel is not taken inside it"; else
    fail "$1" "the held A that opened the panel is not taken inside it ($n accepts)"; fi
  check "B closes the panel" "$1" has "settings_menu: closed"
  n=$(between "$log" "MARKER after close" "autoplay: finished" | grep -c "Show( DG_ControllerLayout")
  if [ "$n" -gt 0 ]; then pass "$1" "the held B stays in the panel: Options is still up, PC Settings focused"; else
    fail "$1" "the held B stays in the panel: Options is still up, PC Settings focused (UP, A opened no Controller Layout)"; fi
  check "the script ran without failures" "$1" has "autoplay: finished, 0 failure"
  check "no crash" "$1" lacks "crash report|Unhandled"
}
# The Report a problem dialog: the Updates page (LB from Display), UP twice (past Reset page, which
# UP from the top wraps to), A; RIGHT picks the first kind (Crash), DOWN twice to Save, A.
TO_REPORT_SAVE="wait_for settings_menu: opened 120
wait 1
press LB
wait 0.5
press UP
wait 0.4
press UP
wait 0.4
press A
wait_for settings_menu: accept -> report dialog 10
wait 0.5
press RIGHT
wait 0.4
press DOWN
wait 0.4
press DOWN
wait 0.4
press A"
# The zip's files: zip_file <zip> <name>
zip_file() { unzip -p "$1" "$2" 2>/dev/null; }
# What-happened text: spaces at the ends, a blank line, and this machine's home folder, which the
# rest of the report scrubs but the tester's own words keep.
REPORT_TEXT="  It froze at the docks.  Saves in $HOME/x  "
for t in ${*:-A I R L T C O P N W V K E F}; do case $t in
  A) rm -f "$out/A.toml"
     f=$(script A "$TO_MENU
wait_for settings_menu: opened 120
wait 1
$(press_n LB 2)
$(press_n DOWN 5)
press A
wait 0.5
press Y
wait 0.5
$(press_n LB 2)
$(press_n DOWN 6)
press RIGHT
wait 0.5
press LB
wait 0.5
press DOWN
wait 0.5
press LEFT
wait 0.5
press Y
wait 0.5
press B
wait 3
quit")
     run A 200 "$f" --eatlead_settings_menu.debug_open_after_s=20
     check "opened by the debug setting" A has "settings_menu: opened \(debug\)"
     check "a toggle changes (faster saves off)" A has "accept -> eatlead.no_save_message_hold=false"
     check "Y resets it" A has "default -> reset eatlead.no_save_message_hold=true"
     check "a slider steps (walk speed 0.45 -> 0.5)" A has "right -> eatlead_kbm.walk_scale=0.5"
     check "a choice steps (16x -> 8x filtering)" A has "left -> gpu.anisotropic_override=4"
     check "Y resets to OUR default (16x = 5), not the SDK's (8x = 3)" A has "default -> reset gpu.anisotropic_override=5"
     check "B closes" A has "settings_menu: closed"
     check "the config file has the walk speed" A has "^walk_scale = 0.5" "$out/A.toml"
     check "a setting reset to the SDK default is not saved" A lacks "no_save_message_hold" "$out/A.toml"
     check "no crash" A lacks "crash report|Unhandled" ;;

  I) # The menu is open on the main menu. If the game saw the presses, DOWN and A would open a
     # dialog (logged by the glyphs' dialog-op listener with eatlead_kbm.debug_log). After B closes
     # the menu, A must reach the game again.
     rm -f "$out/I.toml"  # the run turns skippable cutscenes over: start from the defaults
     f=$(script I "$TO_MENU
wait_for settings_menu: opened 120
wait 1
$(press_n LB 2)
marker isolation presses
press DOWN
wait 0.5
press DOWN
wait 0.5
press A
wait 0.5
press X
wait 0.5
press RT
wait 0.5
press B
wait_for settings_menu: closed 10
wait 3
marker after close
press A
wait 4
quit")
     run I 200 "$f" --eatlead_settings_menu.debug_open_after_s=20 --eatlead_kbm.debug_log=true
     check "the menu took the presses" I has "settings_menu: accept -> eatlead.always_skippable_cutscenes"
     n=$(between "$out/I/all.log" "settings_menu: opened" "settings_menu: closed" | grep -c "eatlead_glyphs: show op")
     if [ "$n" -eq 0 ]; then pass I "the game sees no input while the menu is open"; else
       fail I "the game sees no input while the menu is open ($n dialogs opened behind it)"; fi
     n=$(between "$out/I/all.log" "MARKER after close" "autoplay: quit" | grep -c "eatlead_glyphs: show op")
     if [ "$n" -gt 0 ]; then pass I "A reaches the game again after the menu closes"; else
       fail I "A reaches the game again after the menu closes (no dialog opened)"; fi ;;

  R) rm -f "$out/R.toml"
     f=$(script R "$TO_MENU
wait_for settings_menu: opened 120
wait 1
$(press_n LB 2)
press RIGHT
wait 1
press X
wait 60")
     # Not run_game.sh: xvfb-run ends its X server when the first process exits, and the restarted
     # process needs it. The new process runs the same script and restarts again; give it time to
     # start, then stop every process of this run.
     rm -rf "$out/R"; mkdir -p "$out/R"
     exe_dir=${EATLEAD_EXE_DIR:-$here/../../out/build/linux-amd64/Release}
     game_root=${EATLEAD_GAME_ROOT:-$here/../../../game/disc}
     (cd "$exe_dir" && SDL_AUDIODRIVER=dummy timeout -k 20 240 xvfb-run -a -s '-screen 0 1280x720x24' bash -c \
       "./eatlead --title.game_root='$game_root' --gpu.driver=null --kernel.headless=true \
        --app.user_root='$out/R/user' --app.cache_root='$out/R/cache' --app.log_root='$out/R/logs' \
        --app.config_file='$out/R.toml' --eatlead.autoplay='$f' \
        --eatlead_settings_menu.debug_open_after_s=20 > '$out/R/stdout.txt' 2>&1; sleep 100") &
     until [ "$(ls "$out"/R/logs/*.log 2>/dev/null | wc -l)" -ge 2 ] || ! kill -0 $! 2>/dev/null; do sleep 5; done
     sleep 45
     pkill -INT -f "app.log_root=$out/R/logs" ; sleep 10; pkill -KILL -f "app.log_root=$out/R/logs"
     cat "$out"/R/logs/*.log > "$out/R/all.log" 2>/dev/null
     first=$(ls "$out"/R/logs/*.log | head -1); second=$(ls "$out"/R/logs/*.log | sed -n 2p)
     check "the language is kept for the next start" R has "right -> kernel.user_language=4" "$first"
     check "and written into the config for it" R has "settings_menu: kept for the next start: kernel.user_language=4" "$first"
     check "restart now with a pending change" R has "settings_menu: restarting the app \(1 pending" "$first"
     if [ -n "$second" ]; then pass R "a new process started"; else fail R "a new process started"; second=/dev/null; fi
     check "and runs in French" R has "settings_menu: ready, language fre" "$second"
     check "the config file keeps a language the menu set" R has "^user_language = [34]$" "$out/R.toml" ;;

  L) rm -f "$out/L.toml"  # the run steps the fps: start from the defaults
     f=$(script L "$TO_LEVEL
wait_for settings_menu: opened 300
wait 1
press RIGHT
wait 0.5
press X
wait 1
press B
wait 1
press X
wait 1
press B
wait 1
press B
wait 3
quit")
     run L 300 "$f" --eatlead_settings_menu.debug_open_after_s=60
     check "opened in a level" L has "eatlead: loading maps.342be9db1b25fc10"
     check "a pending change (fps)" L has "right -> eatlead.fps="
     check "restart now asks first in a level" L has "alt -> confirm restart"
     check "B declines and keeps playing" L has "back -> confirm declined"
     check "no restart" L lacks "settings_menu: restarting the app" ;;

  T) f=$(script T "$TO_MENU
wait_for settings_menu: opened 120
marker idle with the menu open
wait 240
press B
wait 3
quit")
     run T 400 "$f" --eatlead_settings_menu.debug_open_after_s=20
     n=$(between "$out/T/all.log" "MARKER idle with the menu open" "settings_menu: closed" | grep -cE "playing movie|loading maps")
     if [ "$n" -eq 0 ]; then pass T "4 minutes idle with the menu open: no movie, no map change"; else
       fail T "4 minutes idle with the menu open: no movie, no map change ($n)"; fi
     check "still open until B" T has "settings_menu: closed" ;;
  C) rm -f "$out/C.toml"  # the run restores its binding only if it finishes: start from the defaults
     f=$(script C "$TO_MENU
wait_for settings_menu: opened 120
wait 1
$(press_n LB 3)
$(press_n DOWN 7)
press A
wait_for settings_menu: capture started 20
wait 1
key K 0.3
wait_for settings_menu: capture -> 20
wait 1
press X
wait 1
press A
wait_for settings_menu: capture started 20
wait 13
press Y
wait 1
press B
wait 3
quit")
     run C 240 "$f" --eatlead_settings_menu.debug_open_after_s=20
     check "A on a binding starts a capture" C has "accept -> eatlead_keys.rt"
     check "a key pressed during the capture is added" C has "capture -> eatlead_keys.rt=LMB,K"
     check "X removes it" C has "alt -> eatlead_keys.rt=LMB$"
     check "a capture with no key ends after 10 s, changing nothing" C has "capture canceled -> capture canceled"
     check "Y restores the default keys" C has "default -> reset eatlead_keys.rt=LMB"
     check "the script ran without failures" C has "autoplay: finished, 0 failure" ;;
  O) f=$(script O "$TO_MENU
wait 4
press DOWN
wait 1
$TO_PC_SETTINGS
$CLOSE_PANEL
quit")
     run O 200 "$f"
     check "the row is served" O has "eatlead_quit: Options PC Settings item loaded"
     check_row O ;;
  P) f=$(script P "$TO_LEVEL
wait_for eatlead: loading maps.342be9db1b25fc10 300
wait 9
press START
wait 3
$TO_PC_SETTINGS
$CLOSE_PANEL
press B
wait 3
quit")
     run P 300 "$f"
     check "in a level" P has "eatlead: loading maps.342be9db1b25fc10"
     check_row P ;;
  N) f=$(script N "$TO_MENU
wait 4
press DOWN
wait 1
$TO_PC_SETTINGS
wait_for settings_menu: opened 20
wait 2
press B
wait 3
quit")
     run N 200 "$f" --eatlead_quit.menu_items=false
     check "the quit rows are off" N lacks "Quit Game item loaded|Quit to Desktop item loaded"
     if ls -d "$out"/N/cache/eatlead_patch/eatlead-quit-*-noquit >/dev/null 2>&1 &&
        ! ls "$out"/N/cache/eatlead_patch/eatlead-quit-*-noquit/Maps >/dev/null 2>&1; then
       pass N "the front end map is not patched (the disc's is served)"; else
       fail N "the front end map is not patched (the disc's is served)"; fi
     check "PC Settings is still served" N has "eatlead_quit: Options PC Settings item loaded"
     check "and opens the panel" N has "settings_menu: opened \(Options row\)"
     check "the script ran without failures" N has "autoplay: finished, 0 failure" ;;
  W) # Both boots run the same steps: Display (UP wraps to the bottom: the cursor), Controls
     # (vibration, the two dead zones), then Game (pad in the background, resume, then X: resume
     # waits for the next start, so X must not restart for it). The first boot changes each row
     # from its default; in the second each step starts from what the first wrote.
     rm -f "$out/W.toml"
     steps="wait_for settings_menu: opened 120
wait 1
$(press_n UP 2)
press RIGHT
wait 0.5
$(press_n RB 2)
$(press_n UP 4)
press A
wait 0.5
press DOWN
wait 0.5
$(press_n RIGHT 2)
press DOWN
wait 0.5
press RIGHT
wait 0.5
$(press_n RB 2)
$(press_n DOWN 8)
press A
wait 0.5
press DOWN
wait 0.5
press A
wait 0.5
press X
wait 2
press B
wait 3
quit"
     run W 200 "$(script W "$TO_MENU
$steps")" --eatlead_settings_menu.debug_open_after_s=20
     cp "$out/W.toml" "$out/W-first.toml" 2>/dev/null
     check "first boot: resume is off" W has "eatlead_resume: off"
     check "cursor hides after 3 s" W has "right -> ui.cursor_timeout=3$"
     check "vibration off" W has "accept -> hid.vibration=false"
     check "left dead zone 0 -> 10%" W has "right -> hid.left_stick_deadzone=0.1$"
     check "right dead zone 0 -> 5%" W has "right -> hid.right_stick_deadzone=0.05$"
     check "controller in the background on" W has "accept -> hid.sdl.background_events=true"
     check "resume on launch on" W has "accept -> eatlead.resume_on_launch=true"
     check "X after it: resume is not a restart change" W lacks "alt -> restart|restarting the app"
     check "vibration off stops a running rumble" W has "settings_menu: vibration off, motors stopped"
     # toml++ writes 0.1 as 0.10000000000000001, and indents [hid.sdl].
     for want in "^cursor_timeout = 3(\.0)?$" "^vibration = false" "^left_stick_deadzone = 0\.1(0*1)?$" \
                 "^right_stick_deadzone = 0\.05(0*3)?$" "^ *background_events = true" \
                 "^resume_on_launch = true"; do
       check "written: $want" W has "$want" "$out/W-first.toml"
     done
     mv "$out/W" "$out/W-first"
     run W 200 "$(script W "$TO_MENU
$steps")" --eatlead_settings_menu.debug_open_after_s=20
     check "next boot: resume reads it (no save here, so it stays on the menu)" W has "eatlead_resume: no save file, staying on the menu"
     check "cursor loaded 3 s (RIGHT: 10 s)" W has "right -> ui.cursor_timeout=10$"
     check "vibration loaded off (A turns it on)" W has "accept -> hid.vibration=true"
     check "left dead zone loaded 10% (RIGHT, RIGHT: 20%)" W has "right -> hid.left_stick_deadzone=0.2$"
     check "right dead zone loaded 5% (RIGHT: 10%)" W has "right -> hid.right_stick_deadzone=0.1$"
     check "controller in the background loaded on" W has "accept -> hid.sdl.background_events=false"
     check "resume loaded on" W has "accept -> eatlead.resume_on_launch=false"
     check "X after it: no restart" W lacks "alt -> restart|restarting the app"
     check "the script ran without failures" W has "autoplay: finished, 0 failure" ;;
  V) # The SDK's rule: the UI thread must never wait for the input system's lock, because a reader
     # holding it can wait for the UI thread (SDL's event pump). A motor stop sent from the UI thread
     # after a 200 ms UI stall hung the game for good on the first press. Off, on, off again; each
     # step waits for the last line its press logs (wait_for skips what came before its match).
     rm -f "$out/V.toml"  # each run toggles vibration and saves it: start from the default (on)
     f=$(script V "$TO_MENU
wait_for settings_menu: opened 120
$(press_n RB 2)
$(press_n UP 4)
press A
wait_for settings_menu: vibration off, motors stopped 20
press A
wait_for settings_menu: accept -> hid.vibration=true 20
press A
wait_for settings_menu: vibration off, motors stopped 20
press B
wait_for settings_menu: closed 20
quit")
     run V 200 "$f" --eatlead_settings_menu.debug_open_after_s=20 --eatlead_settings_menu.debug_ui_stall_ms=200
     n=$(game_lines "$out/V/all.log" | grep -c "settings_menu: vibration off, motors stopped")
     if [ "$n" -eq 2 ]; then pass V "both vibration-offs stop the motors"; else
       fail V "both vibration-offs stop the motors ($n)"; fi
     check "the game keeps reading the pad" V lacks "did not read the pad"
     check "B closes the panel" V has "settings_menu: closed"
     check "the script ran without failures" V has "autoplay: finished, 0 failure" ;;
  K) # The keyboard drives the panel from its Draw, which headless never runs, so
     # debug_ui_commands runs the same commands the same way: together on the UI thread, once the
     # pad has put the cursor on Vibration.
     rm -f "$out/K.toml"  # as V: the run saves vibration off
     f=$(script K "$TO_MENU
wait_for settings_menu: opened 120
$(press_n RB 2)
$(press_n UP 4)
wait_for settings_menu: vibration off, motors stopped 20
quit")
     run K 200 "$f" --eatlead_settings_menu.debug_open_after_s=20 \
       "--eatlead_settings_menu.debug_ui_commands=row.vibration:accept,back"
     check "the keyboard's commands ran on the UI thread" K has "settings_menu: debug: 2 command"
     check "vibration off" K has "accept -> hid.vibration=false"
     n=$(between "$out/K/all.log" "settings_menu: closed" "autoplay: quit" | grep -c "vibration off, motors stopped")
     if [ "$n" -eq 1 ]; then pass K "the motors stop after the panel closed"; else
       fail K "the motors stop after the panel closed ($n)"; fi
     check "the script ran without failures" K has "autoplay: finished, 0 failure" ;;
  E) rm -rf "$out/E-desktop"
     f=$(script E "$TO_MENU
$TO_REPORT_SAVE
wait_for settings_menu: report 1: saved 60
wait 1
press B
wait 1
press B
wait 3
marker after report
quit")
     run E 220 "$f" --eatlead_settings_menu.debug_open_after_s=20 \
       "--eatlead_settings_menu.debug_report_folder=$out/E-desktop" \
       "--eatlead_settings_menu.debug_report_text=$REPORT_TEXT"
     check "the row opens the dialog" E has "settings_menu: accept -> report dialog"
     check "RIGHT picks a kind" E has "settings_menu: right -> report kind crash"
     check "A on Save writes the report" E has "settings_menu: accept -> report save 1"
     check "saved where asked, not the fallback" E has "settings_menu: report 1: saved EatLead-problem-report-[0-9-]+\.zip$"
     check "the dialog shows it" E has "settings_menu: report writer -> report saved$"
     n=$(between "$out/E/all.log" "report 1: saving" "autoplay: finished" | grep -c "It froze at the docks")
     if [ "$n" -eq 0 ]; then pass E "the typed text stays out of the log"; else fail E "the typed text stays out of the log ($n)"; fi
     zip=$(ls "$out"/E-desktop/EatLead-problem-report-*.zip 2>/dev/null | head -1)
     if [ -n "$zip" ]; then pass E "the zip is in the folder asked for"; else fail E "the zip is in the folder asked for"; fi
     expected=$(printf 'Kind of problem: Crash\n\n%s' "$REPORT_TEXT")
     if [ -n "$zip" ] && [ "$(zip_file "$zip" what-happened.txt; printf x)" = "${expected}x" ]; then
       pass E "what-happened.txt: the kind, then the text exactly as typed (home folder kept)"; else
       fail E "what-happened.txt: the kind, then the text exactly as typed (got: $(zip_file "$zip" what-happened.txt | head -c 200))"; fi
     n=$( [ -n "$zip" ] && zip_file "$zip" 'logs/*' | grep -c "problem report from the game: writing")
     if [ "${n:-0}" -gt 0 ]; then pass E "this run's log is in the zip, flushed up to the save"; else
       fail E "this run's log is in the zip, flushed up to the save"; fi
     n=$( [ -n "$zip" ] && zip_file "$zip" system.txt | grep -c "What happened: see what-happened.txt")
     if [ "${n:-0}" -gt 0 ]; then pass E "system.txt points at the description"; else fail E "system.txt points at the description"; fi
     n=$( [ -n "$zip" ] && { zip_file "$zip" system.txt; zip_file "$zip" 'logs/*'; } | grep -cF "$HOME")
     if [ "${n:-1}" -eq 0 ]; then pass E "the collected files are scrubbed"; else fail E "the collected files are scrubbed ($n)"; fi
     check "B leaves the dialog, the menu stays" E has "settings_menu: back -> report closed"
     check "the second B closes the menu" E has "settings_menu: closed"
     n=$(between "$out/E/all.log" "settings_menu: opened" "settings_menu: closed" | grep -c "settings_menu: back -> closed")
     if [ "$n" -eq 1 ]; then pass E "one B per step"; else fail E "one B per step ($n)"; fi
     check "the script ran without failures" E has "autoplay: finished, 0 failure"
     check "no crash" E lacks "crash report|Unhandled" ;;
  F) mkdir -p "$out"; : > "$out/F-blocker"  # a file where the "Desktop" folder would have to be
     f=$(script F "$TO_MENU
$TO_REPORT_SAVE
wait_for settings_menu: report 1: saved 60
wait 1
press B
wait 1
press B
wait 3
quit")
     run F 220 "$f" --eatlead_settings_menu.debug_open_after_s=20 \
       "--eatlead_settings_menu.debug_report_folder=$out/F-blocker/Desktop" \
       "--eatlead_settings_menu.debug_report_text=fallback"
     check "the Desktop failed, the fallback folder took it" F has "settings_menu: report 1: saved EatLead-problem-report-[0-9-]+\.zip in the fallback folder"
     check "the dialog says so" F has "settings_menu: report writer -> report saved \(fallback folder\)"
     zip=$(ls "$out"/F/reports/EatLead-problem-report-*.zip 2>/dev/null | head -1)
     if [ -n "$zip" ] && [ "$(zip_file "$zip" what-happened.txt)" = "$(printf 'Kind of problem: Crash\n\nfallback')" ]; then
       pass F "the zip is in reports/, next to the logs, with the description"; else
       fail F "the zip is in reports/, next to the logs, with the description"; fi
     check "the script ran without failures" F has "autoplay: finished, 0 failure"
     check "no crash" F lacks "crash report|Unhandled" ;;
  *) echo "unknown test $t"; fails=$((fails + 1)) ;;
esac; done
echo "$fails failure(s)"
exit $fails

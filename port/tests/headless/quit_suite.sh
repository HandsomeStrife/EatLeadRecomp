#!/bin/bash
# Headless checks for Quit Game / Quit to Desktop (notes/menu-quit.md). Needs the Linux Release
# build and the disc (see port/tests/README.md). Input is eatlead_debug.pad_script, or an autoplay
# script (tests/autoplay/quit_*.txt) where B is involved: B on DG_YesNo is seen by a pad filter,
# which autoplay presses go through and pad_script presses bypass.
# Usage: quit_suite.sh [D E M N O K W X P Q R U C H F]. Exit code = failures.
#   D  debug quit: the game's own dashboard exit closes the app (exit 0)
#   E  debug relaunch (console op 1): the stock "Title exited" prompt, the app stays open
#   M  main menu Quit Game, Left to YES, A: exit 0        N  ... Left, Right to NO, A: keeps running
#   O  ... A straight away: the box opens on NO, so it answers NO and keeps running
#   K  ... the trap in notes/review-kbm-back-skip.md Q1: B on NO answers NO; B after Left (on YES)
#      moves to NO and answers NO; A on a third opening answers NO; no quit
#   W  keyboard: Return opens it, Left, Return quits (exit 0)
#   X  keyboard: K with E for B and Return for A
#   P  pause Quit to Desktop, YES: exit 0      Q  ... NO: keeps running
#   R  ... B on NO answers NO; then the pause menu's own Quit, Left to YES, B answers NO; still
#      paused in the level (B is not passed on to the pause menu), no quit
#   U  the pause menu's own Quit, YES: back to the main menu, no quit
#   C  pause > Options > Controller Layout (7 down from the top; PC Settings is the row after it), on
#      the game's own Options screen (eatlead_game.use_game_options_screen; by default Options opens
#      PC Settings, and the game's Controller Layout screen is not reachable from there)
#      still reaches the glyphs' dialog listener
#   H  the 7 served files match quit_outputs.sha256
#   F  a second start reuses the written files (no reading or patching)
set -u
here=$(cd "$(dirname "$0")" && pwd)
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}
fails=0
pass() { echo "PASS $1: $2"; }
fail() { echo "FAIL $1: $2"; fails=$((fails + 1)); }
game_log() {  # the run's log without autoplay's own lines (they echo the regexes they wait for)
  grep -v "autoplay: " "$out/$1/all.log"
}
check() {  # check <desc> <run> <has|lacks> <extended regex>
  local n; n=$(game_log "$2" | grep -cE -- "$4")
  if { [ "$3" = has ] && [ "$n" -gt 0 ]; } || { [ "$3" = lacks ] && [ "$n" -eq 0 ]; }; then
    pass "$2" "$1"; else fail "$2" "$1 (matches=$n)"; fi
}
exit_is() {  # exit_is <desc> <run> <code>: 0 = the app closed itself, 124 = still running at SIGINT
  local code; code=$(cat "$out/$2/exit_code")
  if [ "$code" = "$3" ]; then pass "$2" "$1 (exit $code)"; else fail "$2" "$1 (exit $code, want $3)"; fi
}
REQUESTED="eatlead_quit: quit to desktop requested"
BACK="eatlead_quit: back on DG_YesNo, answering NO"
MAIN_SHOWN="CurrentUI.Show\( DG_MainMenu"
LOG="--eatlead_debug.log_game_state=true --eatlead_resume.debug_log=true"
check_script() {  # check_script <run>: the autoplay script reached its end with no failed wait
  local n; n=$(grep -cE "autoplay: finished, 0 failure\(s\)$" "$out/$1/all.log")
  if [ "$n" -eq 1 ]; then pass "$1" "the script ran without failures"; else
    fail "$1" "the script ran without failures"; fi
}
back_checks() {  # back_checks <run>: quit_back_pad.txt and quit_kbm_back.txt
  count_is "B answered NO twice" "$1" 2 "$BACK"
  count_is "once from YES (Right, then A)" "$1" 1 "$BACK \(Right, then A\)"
  count_is "the box opened three times" "$1" 3 "main menu confirmation shown"
  count_is "all three closed as NO" "$1" 3 "confirmation answered NO"
  count_is "the focus moved twice (Left, then B's Right)" "$1" 2 "DG_YesNo focus on"
  check "no quit" "$1" lacks "$REQUESTED"
}
after() {  # after <run> <marker>: the log lines after an autoplay marker
  sed -n "/autoplay: MARKER $2\$/,\$p" "$out/$1/all.log"
}
count_is() {  # count_is <desc> <run> <n> <extended regex>
  local n; n=$(game_log "$2" | grep -cE -- "$4")
  if [ "$n" -eq "$3" ]; then pass "$2" "$1 ($n)"; else fail "$2" "$1 ($n, want $3)"; fi
}
CLOSE="title exit, reason 0 quit_requested true to_dashboard true -> close the app"
MENU="5:start,9:a,14:up,17:a"            # main menu: Up wraps to Quit Game, A opens the confirmation
LEVEL="5:start,9:a,14:a,19:a,24:a"       # New game into level 1
PAUSE_QTD="$LEVEL,34:start,38:up,41:a"   # pause: Up wraps to Quit to Desktop, A opens the confirmation
for t in ${*:-D E M N O K W X P Q R U C H F}; do case $t in
  D) "$here/run_game.sh" D 60 --eatlead_quit.debug_quit_after_s=5
     exit_is "debug quit closes the app" D 0
     check "through the dashboard route" D has "game exit, launch data 'XLNI_DASH_ARCADE'"
     check "and our close" D has "$CLOSE" ;;
  E) "$here/run_game.sh" E 45 --eatlead_quit.debug_relaunch_after_s=5
     exit_is "a relaunch keeps the app open" E 124
     check "the relaunch exit ran" E has "debug relaunch exit \(console op 1\)"
     check "it gets the stock prompt" E has "-> stock prompt"
     check "and is not closed by us" E lacks "close the app" ;;
  M) "$here/run_game.sh" M 60 "--eatlead_debug.pad_script=$MENU,20:left,23:a"
     exit_is "main menu YES quits" M 0
     check "from our confirmation" M has "$REQUESTED \(main menu Quit Game\)"
     check "and closes" M has "$CLOSE" ;;
  N) "$here/run_game.sh" N 45 "--eatlead_debug.pad_script=$MENU,20:left,23:right,26:a"
     exit_is "main menu NO keeps running" N 124
     check "the box opened" N has "main menu confirmation shown"
     check "NO is seen" N has "confirmation answered NO"
     check "no quit" N lacks "$REQUESTED" ;;
  O) "$here/run_game.sh" O 45 "--eatlead_debug.pad_script=$MENU,20:a"
     exit_is "main menu A at once keeps running" O 124
     check "the box opened" O has "main menu confirmation shown"
     check "A answers NO" O has "confirmation answered NO"
     check "no quit" O lacks "$REQUESTED" ;;
  K) "$here/run_game.sh" K 150 $LOG "--eatlead.autoplay=$here/../autoplay/quit_back_pad.txt"
     check_script K
     back_checks K ;;
  W) "$here/run_game.sh" W 120 $LOG "--eatlead.autoplay=$here/../autoplay/quit_kbm_yes.txt"
     exit_is "keyboard YES quits" W 0
     count_is "Left moved the focus to YES" W 1 "DG_YesNo focus on YES"
     check "from our confirmation" W has "$REQUESTED \(main menu Quit Game\)"
     check "and closes" W has "$CLOSE" ;;
  X) "$here/run_game.sh" X 150 $LOG "--eatlead.autoplay=$here/../autoplay/quit_kbm_back.txt"
     check_script X
     back_checks X ;;
  P) "$here/run_game.sh" P 80 "--eatlead_debug.pad_script=$PAUSE_QTD,45:left,48:a"
     exit_is "pause YES quits" P 0
     check "from our confirmation" P has "$REQUESTED \(pause Quit to Desktop\)" ;;
  Q) "$here/run_game.sh" Q 70 "--eatlead_debug.pad_script=$PAUSE_QTD,45:a"
     exit_is "pause NO keeps running" Q 124
     check "NO is seen" Q has "confirmation answered NO"
     check "no quit" Q lacks "$REQUESTED" ;;
  R) "$here/run_game.sh" R 240 $LOG "--eatlead.autoplay=$here/../autoplay/quit_back_pause.txt"
     check_script R
     count_is "B answered NO on both boxes" R 2 "$BACK"
     count_is "the second from YES (Right, then A)" R 1 "$BACK \(Right, then A\)"
     count_is "Quit to Desktop closed as NO" R 1 "eatlead_quit: confirmation answered NO"
     count_is "the pause menu's own Quit closed as NO" R 1 "pause menu's own confirmation answered NO"
     count_is "the focus moved twice (Left, then B's Right)" R 2 "DG_YesNo focus on"
     n=$(after R "quit to desktop" | grep -cE "game_state: unpaused|$MAIN_SHOWN")
     if [ "$n" -eq 0 ]; then pass R "still paused in the level"; else fail R "still paused in the level ($n)"; fi
     check "no quit" R lacks "$REQUESTED" ;;
  U) "$here/run_game.sh" U 90 $LOG "--eatlead_debug.pad_script=$LEVEL,34:start,38:up,41:up,44:a,48:left,51:a"
     exit_is "the pause menu's own Quit does not close the app" U 124
     check "no quit" U lacks "$REQUESTED"
     count_is "it goes back to the main menu (shown twice)" U 2 "$MAIN_SHOWN" ;;
  C) "$here/run_game.sh" C 85 "--eatlead_debug.pad_script=$LEVEL,34:start,38:a,43:down,45:down,47:down,49:down,51:down,53:down,55:down,60:a,66:b" \
       --eatlead_kbm.debug_log=true --eatlead_game.use_game_options_screen=true
     check "the Controller Layout show reaches the glyphs" C has "eatlead_glyphs: show op .*ControllerLayout"
     check "no crash" C lacks "crash report" ;;
  H) [ -d "$out/D/cache" ] || "$here/run_game.sh" D 60 --eatlead_quit.debug_quit_after_s=5
     dir=$(ls -d "$out"/D/cache/eatlead_patch/eatlead-quit-* | tail -1)
     if (cd "$dir" && grep -v '^#' "$here/quit_outputs.sha256" | sha256sum --check --quiet); then
       pass H "the 7 served files match quit_outputs.sha256"; else fail H "the 7 served files match quit_outputs.sha256"; fi ;;
  F) "$here/run_game.sh" F1 40 --eatlead_quit.debug_quit_after_s=3
     cache=$out/F1/cache
     "$here/run_game.sh" F 40 --eatlead_quit.debug_quit_after_s=3 "--app.cache_root=$cache"
     check "the first start writes the files" F1 has "eatlead_quit: wrote patched menu data"
     check "a second start reuses them" F has "eatlead_quit: patched menu data already written"
     check "and still serves them" F has "eatlead_quit: main menu Quit Game item loaded"
     exit_is "and quits" F 0 ;;
  *) echo "unknown test $t"; fails=$((fails + 1)) ;;
esac; done
echo "$fails failure(s)"
exit $fails

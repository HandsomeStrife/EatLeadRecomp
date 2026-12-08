#!/bin/bash
# Headless checks for Quit Game / Quit to Desktop (notes/menu-quit.md). Needs the Linux Release
# build and the disc (see port/tests/README.md). Input is eatlead_debug.pad_script.
# Usage: quit_suite.sh [D E M N K P Q U C H F]. Exit code = failures.
#   D  debug quit: the game's own dashboard exit closes the app (exit 0)
#   E  debug relaunch (console op 1): the stock "Title exited" prompt, the app stays open
#   M  main menu Quit Game, YES: exit 0        N  ... NO: keeps running       K  ... B: keeps running
#   P  pause Quit to Desktop, YES: exit 0      Q  ... NO: keeps running
#   U  the pause menu's own Quit, YES: back to the main menu, no quit
#   C  pause > Options > Controller Layout (7 down from the top; PC Settings is the row after it)
#      still reaches the glyphs' dialog listener
#   H  the 7 served files match quit_outputs.sha256
#   F  a second start reuses the written files (no reading or patching)
set -u
here=$(cd "$(dirname "$0")" && pwd)
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}
fails=0
pass() { echo "PASS $1: $2"; }
fail() { echo "FAIL $1: $2"; fails=$((fails + 1)); }
check() {  # check <desc> <run> <has|lacks> <extended regex>
  local n; n=$(grep -cE -- "$4" "$out/$2/all.log")
  if { [ "$3" = has ] && [ "$n" -gt 0 ]; } || { [ "$3" = lacks ] && [ "$n" -eq 0 ]; }; then
    pass "$2" "$1"; else fail "$2" "$1 (matches=$n)"; fi
}
exit_is() {  # exit_is <desc> <run> <code>: 0 = the app closed itself, 124 = still running at SIGINT
  local code; code=$(cat "$out/$2/exit_code")
  if [ "$code" = "$3" ]; then pass "$2" "$1 (exit $code)"; else fail "$2" "$1 (exit $code, want $3)"; fi
}
REQUESTED="eatlead_quit: quit to desktop requested"
CLOSE="title exit, reason 0 quit_requested true to_dashboard true -> close the app"
MENU="5:start,9:a,14:up,17:a"            # main menu: Up wraps to Quit Game, A opens the confirmation
LEVEL="5:start,9:a,14:a,19:a,24:a"       # New game into level 1
PAUSE_QTD="$LEVEL,34:start,38:up,41:a"   # pause: Up wraps to Quit to Desktop, A opens the confirmation
for t in ${*:-D E M N K P Q U C H F}; do case $t in
  D) "$here/run_game.sh" D 60 --eatlead_quit.debug_quit_after_s=5
     exit_is "debug quit closes the app" D 0
     check "through the dashboard route" D has "game exit, launch data 'XLNI_DASH_ARCADE'"
     check "and our close" D has "$CLOSE" ;;
  E) "$here/run_game.sh" E 45 --eatlead_quit.debug_relaunch_after_s=5
     exit_is "a relaunch keeps the app open" E 124
     check "the relaunch exit ran" E has "debug relaunch exit \(console op 1\)"
     check "it gets the stock prompt" E has "-> stock prompt"
     check "and is not closed by us" E lacks "close the app" ;;
  M) "$here/run_game.sh" M 60 "--eatlead_debug.pad_script=$MENU,20:a"
     exit_is "main menu YES quits" M 0
     check "from our confirmation" M has "$REQUESTED \(main menu Quit Game\)"
     check "and closes" M has "$CLOSE" ;;
  N) "$here/run_game.sh" N 45 "--eatlead_debug.pad_script=$MENU,20:right,23:a"
     exit_is "main menu NO keeps running" N 124
     check "NO is seen" N has "confirmation answered NO"
     check "no quit" N lacks "$REQUESTED" ;;
  K) "$here/run_game.sh" K 45 "--eatlead_debug.pad_script=$MENU,20:b"
     exit_is "main menu B keeps running" K 124
     check "no quit" K lacks "$REQUESTED" ;;
  P) "$here/run_game.sh" P 80 "--eatlead_debug.pad_script=$PAUSE_QTD,45:left,48:a"
     exit_is "pause YES quits" P 0
     check "from our confirmation" P has "$REQUESTED \(pause Quit to Desktop\)" ;;
  Q) "$here/run_game.sh" Q 70 "--eatlead_debug.pad_script=$PAUSE_QTD,45:a"
     exit_is "pause NO keeps running" Q 124
     check "NO is seen" Q has "confirmation answered NO"
     check "no quit" Q lacks "$REQUESTED" ;;
  U) "$here/run_game.sh" U 90 "--eatlead_debug.pad_script=$LEVEL,34:start,38:up,41:up,44:a,48:left,51:a"
     exit_is "the pause menu's own Quit does not close the app" U 124
     check "no quit" U lacks "$REQUESTED"
     n=$(grep -cE "eatlead: loading maps.ce314ea5f3f1f99e" "$out/U/all.log")
     if [ "$n" -ge 2 ]; then pass U "it goes back to the main menu (front end loads $n)"; else
       fail U "it goes back to the main menu (front end loads $n)"; fi ;;
  C) "$here/run_game.sh" C 85 "--eatlead_debug.pad_script=$LEVEL,34:start,38:a,43:down,45:down,47:down,49:down,51:down,53:down,55:down,60:a,66:b" \
       --eatlead_kbm.debug_log=true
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

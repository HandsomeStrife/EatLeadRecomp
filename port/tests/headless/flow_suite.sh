#!/bin/bash
# Headless checks for the flow features: load waits and pause on focus loss. Needs the Linux Release
# build and the disc (see port/tests/README.md). Usage: flow_suite.sh [L O F P T G]. Exit code =
# failures.
set -u
here=$(cd "$(dirname "$0")" && pwd)
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}
fails=0
check() {  # check <desc> <run> <has|lacks> <extended regex>
  local n; n=$(grep -cE "$4" "$out/$2/all.log")
  if { [ "$3" = has ] && [ "$n" -gt 0 ]; } || { [ "$3" = lacks ] && [ "$n" -eq 0 ]; }; then
    echo "PASS $2: $1"
  else
    echo "FAIL $2: $1 (matches=$n)"; fails=$((fails + 1))
  fi
}
# Seconds from the game opening the new-game map (3e7adf58) to the Intro movie starting: the load.
load_s() {
  python3 - "$out/$1/all.log" <<'PY'
import sys
def t(line):
    h, m, s = line.split()[1].split(':')
    return int(h) * 3600 + int(m) * 60 + float(s)
a = b = None
for line in open(sys.argv[1]):
    if a is None and 'game_state: map maps\\3e7adf58b645e78e.map' in line:
        a = t(line)
    if a is not None and b is None and 'eatlead: playing movie Intro' in line and 'autoplay:' not in line:
        b = t(line)
print(f"{b - a:.2f}" if a is not None and b is not None else "nan")
PY
}
checknum() {  # checknum <desc> <run> <value> <python comparison, e.g. "< 1.5">
  if python3 -c "import sys; v = float('$3'); sys.exit(0 if v $4 else 1)"; then
    echo "PASS $2: $1 ($3)"
  else
    echo "FAIL $2: $1 ($3)"; fails=$((fails + 1))
  fi
}
LOG=--eatlead_debug.log_game_state=true
# Each run is an autoplay script that waits for every step (new game, the Intro movie, the level's
# opening cutscene, the skip, the tutorial popups) and fakes the focus loss at its point with
# "set eatlead_focus.debug_fake_focus_loss_s 1". A wall-clock pad script and focus timer pressed
# into the wrong screens on a loaded machine (notes/bugs.md "Flaky under load").
scripts=$here/../autoplay
reached() {  # reached <run>: the script got through every wait_for, so the other checks mean something
  check "the script reached every step" "$1" "has" "autoplay: finished, 0 failure\(s\)"
}
for run in ${*:-L O F P T G}; do case $run in
  L) "$here/run_game.sh" L 400 $LOG "--eatlead.autoplay=$scripts/flow_L.txt"
     reached L
     check "min load time patched" L "has" "load_waits: LoadingMapMinTime .*[1-9] set from 2.0 to 0"
     checknum "new-game map loads in under 1.5 s" L "$(load_s L)" "< 1.5"
     check "save messages are not held" L "has" "save message held 0\.0"
     check "and never for half a second or more" L "lacks" "save message held (0\.[5-9]|[1-9])"
     check "focus lost in a level presses START" L "has" "focus: pressed START to pause \(maps.342be9db1b25fc10"
     if awk '/focus: pressed START/ {f=1} f && /game_state: paused/ {ok=1} END {exit !ok}' "$out/L/all.log"; then
       echo "PASS L: the game pauses after that START"; else
       echo "FAIL L: the game pauses after that START"; fails=$((fails + 1)); fi ;;
  O) "$here/run_game.sh" O 400 $LOG --eatlead.no_min_load_time=false --eatlead.no_save_message_hold=false \
       --eatlead.pause_on_focus_loss=false "--eatlead.autoplay=$scripts/flow_L.txt"
     reached O
     check "off: nothing patched" O "lacks" "load_waits: LoadingMapMinTime"
     checknum "off: new-game map takes over 2 s" O "$(load_s O)" "> 2.0"
     check "off: the 1 s save message hold is back" O "has" "save message held (0\.9|1\.)"
     check "off: focus loss logged without a pause" O "has" "focus: lost$"
     check "off: no START pressed" O "lacks" "pressed START to pause" ;;
  F) "$here/run_game.sh" F 400 $LOG "--eatlead.autoplay=$scripts/flow_F.txt"
     reached F
     check "front end: focus loss noticed" F "has" "focus: lost, pause pending"
     check "front end: no START pressed" F "lacks" "pressed START to pause" ;;
  P) "$here/run_game.sh" P 400 $LOG "--eatlead.autoplay=$scripts/flow_P.txt"
     reached P
     if awk '/MARKER player pauses/ {m=1} m && /game_state: paused/ {p=1} p && /MARKER focus lost while paused/ {ok=1} END {exit !ok}' "$out/P/all.log"; then
       echo "PASS P: player paused first"; else
       echo "FAIL P: player paused first"; fails=$((fails + 1)); fi
     check "already paused: no extra START" P "lacks" "pressed START to pause" ;;
  T) "$here/run_game.sh" T 400 $LOG "--eatlead.autoplay=$scripts/flow_T.txt"
     reached T
     check "the tutorial popup is up (game paused after the skip)" T "has" "skipping cinematic [0-9A-F]+"
     check "focus lost on the popup is noticed" T "has" "focus: lost, pause pending"
     check "no START on the tutorial popup" T "lacks" "pressed START to pause" ;;
  G) "$here/run_game.sh" G 480 $LOG "--eatlead.autoplay=$scripts/flow_G.txt"
     reached G
     check "the player camera runs in gameplay" G "has" "gameplay camera writes (5[0-9]|6[0-9])/s"
     check "focus lost in gameplay presses START" G "has" "focus: pressed START to pause \(maps.342be9db1b25fc10"
     if awk '/focus: pressed START/ {f=1} f && /game_state: paused/ {ok=1} END {exit !ok}' "$out/G/all.log"; then
       echo "PASS G: the game pauses after that START"; else
       echo "FAIL G: the game pauses after that START"; fails=$((fails + 1)); fi ;;
esac; done
echo "failures: $fails"
exit $fails

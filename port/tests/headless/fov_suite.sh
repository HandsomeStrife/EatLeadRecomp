#!/bin/bash
# Headless checks for the FOV slider (eatlead.fov). Needs the Linux Release build and the disc (see
# port/tests/README.md). Usage: fov_suite.sh [V D]. Exit code = failing checks.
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
# Front end, new game, the level-1 cutscene (paused with START at 28/33/37 while it runs), skipped
# with Y at 41, both tutorial popups dismissed, LT held 4 s (zoom), then the pause menu at 78.
SCRIPT="5:start,9:a,14:a,19:a,24:a,28:start,33:start,37:start,41:y,49:a,54:a,59:x,64:a,70:lt/240,78:start"
LOG=--eatlead_debug.log_game_state=true
for run in ${*:-V D}; do case $run in
  V) "$here/run_game.sh" V 90 $LOG --eatlead.fov=90 "--eatlead_debug.pad_script=$SCRIPT"
     check "the front end keeps its 75" V "has" "fov: game 75.0 -> 75.0 \(game's own\)"
     check "the front end is never scaled" V "lacks" "fov: game 75.0 -> [0-9.]+ \(scaled\)"
     check "the cutscene keeps its 70" V "has" "fov: game 70.0 -> 70.0 \(game's own\)"
     check "the cutscene is never scaled" V "lacks" "fov: game 70.0 -> [0-9.]+ \(scaled\)"
     check "gameplay 60 becomes 90" V "has" "fov: game 60.0 -> 90.0 \(scaled\)"
     check "zoom 48 keeps its magnification (75.3)" V "has" "fov: game 48.0 -> 75.3 \(scaled\)"
     n=$(awk '/pad_script t=78/ {f=1} f && /fov: game/ {print}' "$out/V/all.log" | grep -c "60.0 -> 90.0 (scaled)")
     if [ "$n" -gt 0 ]; then echo "PASS V: the pause menu keeps the scaled view"; else
       echo "FAIL V: the pause menu keeps the scaled view"; fails=$((fails + 1)); fi ;;
  D) "$here/run_game.sh" D 70 $LOG "--eatlead_debug.pad_script=$SCRIPT"
     check "default: gameplay stays 60" D "has" "fov: game 60.0 -> 60.0"
     check "default: nothing is scaled" D "lacks" "\(scaled\)" ;;
esac; done
echo "failures: $fails"
exit $fails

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
# Lines of run $1 between the first line matching $2 and the first later line matching $3. Fails
# (exit 3) when either is missing, so a window never silently runs to the end of the log.
between() {
  awk -v a="$2" -v b="$3" '$0 ~ a && !s {s=1; next} s && $0 ~ b {e=1; exit} s {print}
    END {if (!e) exit 3}' "$out/$1/all.log"
}
# count_between <desc> <run> <from> <to> <extended regex> <none|some>: the window must exist, and
# have no line (none) or at least one line (some) matching the regex.
count_between() {
  local lines n
  if ! lines=$(between "$2" "$3" "$4"); then
    echo "FAIL $2: $1 (no window: '$3' then '$4' not both in the log)"; fails=$((fails + 1)); return
  fi
  n=$(grep -cE "$5" <<<"$lines")
  if { [ "$6" = none ] && [ "$n" -eq 0 ]; } || { [ "$6" = some ] && [ "$n" -gt 0 ]; }; then
    echo "PASS $2: $1"
  else
    echo "FAIL $2: $1 ($n matching lines)"; fails=$((fails + 1))
  fi
}
# Both runs play port/tests/autoplay/fov.txt: front end, new game, the level-1 cutscene paused and
# skipped with Y, both tutorial popups, gameplay, LT held 4 s (zoom), then the pause menu. It waits
# for each screen, so a loaded machine only makes it slower.
PLAY=--eatlead.autoplay=$here/../autoplay/fov.txt
LOG=--eatlead_debug.log_game_state=true
for run in ${*:-V D}; do case $run in
  V) "$here/run_game.sh" V 300 $PLAY $LOG --eatlead.fov=90 --eatlead_debug.log_fov_every_call=true
     check "the script reached every step" V "has" "autoplay: finished, 0 failure\(s\)"
     check "the front end keeps its 75" V "has" "fov: game 75.0 -> 75.0 \(game's own\)"
     check "the front end is never scaled" V "lacks" "fov: game 75.0 -> [0-9.]+ \(scaled\)"
     check "the cutscene keeps its 70" V "has" "fov: game 70.0 -> 70.0 \(game's own\)"
     check "the cutscene is never scaled" V "lacks" "fov: game 70.0 -> [0-9.]+ \(scaled\)"
     count_between "the paused cutscene keeps its 70" V "MARKER fov cutscene paused" "skipping cinematic" \
       "fov: call [0-9A-F]+ game 70.0 -> 70.0" some
     check "gameplay 60 becomes 90" V "has" "fov: game 60.0 -> 90.0 \(scaled\)"
     check "zoom 48 keeps its magnification (75.3)" V "has" "fov: game 48.0 -> 75.3 \(scaled\)"
     # The slider sits in the projection builder, so every caller of it goes through the gate: the
     # per-frame update and the others (0x82135F38 rebuilds the main camera's at map changes;
     # 0x821726D0, op 1's own rebuild, didn't build it in this run). In gameplay none keeps the 60.
     check "the per-frame update is covered" V "has" "main camera projection built from 82172A4C"
     check "the other builders are covered" V "has" "main camera projection built from 82136078"
     check "other cameras are left alone" V "has" "other projections built from 82136078 \(left alone\)"
     count_between "zoom happened in the gameplay window" V "MARKER fov gameplay" "MARKER fov pause menu" \
       "fov: call [0-9A-F]+ game 48.0 -> 75.3" some
     count_between "no unscaled gameplay frame, zoom in and out included" V "MARKER fov gameplay" \
       "MARKER fov pause menu" "fov: call [0-9A-F]+ game [0-9.]+ -> (60|48|5[0-9])\.[0-9]$" none
     count_between "the pause menu keeps the scaled view" V "MARKER fov paused over gameplay" "MARKER fov end" \
       "fov: call [0-9A-F]+ game 60.0 -> 90.0" some ;;
  D) "$here/run_game.sh" D 300 $PLAY $LOG
     check "the script reached every step" D "has" "autoplay: finished, 0 failure\(s\)"
     check "default: gameplay stays 60" D "has" "fov: game 60.0 -> 60.0"
     check "default: nothing is scaled" D "lacks" "\(scaled\)" ;;
esac; done
echo "failures: $fails"
exit $fails

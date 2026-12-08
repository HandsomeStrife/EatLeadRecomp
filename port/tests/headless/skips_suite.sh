#!/bin/bash
# Headless checks for the intro skip and the cutscene skip. Needs the Linux Release build and the
# disc (see port/tests/README.md). Usage: skips_suite.sh [A B C D E]. Exit code = failing checks.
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
# Lines of run $1 between the first line matching $2 and the first later line matching $3.
between() {
  awk -v a="$2" -v b="$3" '$0 ~ a && !s {s=1; next} s && $0 ~ b {exit} s {print}' "$out/$1/all.log"
}
# New game, Intro movie skipped with A, into level 1, which opens with an in-engine cutscene.
LEVEL="5:start,9:a,14:a,19:a,24:a"
for run in ${*:-A B C D E}; do case $run in
  A) "$here/run_game.sh" A 100
     check "all four intro movies skipped" A "has" "skipped movie Dolby"
     check "Legal skipped" A "has" "skipped movie Legal"
     check "no intro movie plays" A "lacks" "playing movie (Legal|D3_Logo|VCS_VE_Logo|Dolby)$"
     check "Attract (not an intro movie) still plays" A "has" "playing movie Attract"
     check "world tick hook reached" A "has" "hooks world_tick [1-9]"
     check "pad poll hook reached" A "has" "pad_poll [1-9]" ;;
  B) "$here/run_game.sh" B 45 --eatlead.skip_intro=false
     check "skip_intro=false: nothing skipped" B "lacks" "skipped movie"
     check "skip_intro=false: Legal plays" B "has" "playing movie Legal"
     check "skip_intro=false: Legal plays to the end (returns 1)" B "has" "movie Legal returned 1"
     check "cutscenes on: unskippable Legal forced skippable" B "has" "skippable true \(retail false\)" ;;
  C) "$here/run_game.sh" C 45 --eatlead.skip_intro=false --eatlead.always_skippable_cutscenes=false
     check "cutscenes off: Legal keeps retail unskippable" C "has" "skippable false \(retail false\)"
     check "cutscenes off: nothing forced" C "lacks" "skippable true \(retail false\)" ;;
  D) "$here/run_game.sh" D 60 "--eatlead_debug.pad_script=$LEVEL,32:start,36:y"
     check "A skips the Intro movie" D "has" "movie Intro returned 2"
     check "the level's opening cutscene reaches CinematicSkip" D "has" "skippable_gate [1-9]"
     check "Y in the pause menu is taken" D "has" "Y in the pause menu"
     check "the menu closes" D "has" "pause menu closed"
     check "Y skips the cutscene with the game's own skip" D "has" "skipping cinematic [0-9A-F]+ \(Y\)"
     n=$(between D "pad_script t=3[0-9.]+s press 0010" "pad_script t=3[0-9.]+s press 8000" | grep -c "skipping cinematic")
     if [ "$n" -eq 0 ]; then echo "PASS D: START alone pauses and does not skip"; else
       echo "FAIL D: START alone pauses and does not skip (skips=$n)"; fails=$((fails + 1)); fi
     # This cutscene is not content-skippable, so CinematicSkip only gets past its skippable gate
     # (and counts skip_trigger) when we force it for a Y request. Forcing it at any other time is
     # the regression the review found: in a cutscene that does not pause on START, START would skip.
     n=$(between D "Intro returned" "pad_script t=3[0-9.]+s press 8000" | grep -cE "skip_trigger [1-9]")
     if [ "$n" -eq 0 ]; then echo "PASS D: the skippable gate stays shut until Y"; else
       echo "FAIL D: the skippable gate stays shut until Y (forced on $n log lines)"; fails=$((fails + 1)); fi ;;
  E) "$here/run_game.sh" E 50 "--eatlead_debug.pad_script=$LEVEL,33:y,36:a"
     check "Y without the pause menu is ignored" E "lacks" "Y in the pause menu"
     check "nothing skips the cutscene" E "lacks" "skipping cinematic"
     check "the skippable gate is never forced without Y" E "lacks" "skip_trigger [1-9]" ;;
esac; done
echo "failures: $fails"
exit $fails

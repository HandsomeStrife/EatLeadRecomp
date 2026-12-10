#!/bin/bash
# Headless checks for the intro skip and the cutscene skip. Needs the Linux Release build and the
# disc (see port/tests/README.md). Usage: skips_suite.sh [A B C D E K]. Exit code = failing checks.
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
# none_between <desc> <run> <from> <to> <extended regex>: passes when the window exists and has no
# line matching the regex.
none_between() {
  local lines
  if ! lines=$(between "$2" "$3" "$4"); then
    echo "FAIL $2: $1 (no window: '$3' then '$4' not both in the log)"; fails=$((fails + 1)); return
  fi
  local n; n=$(grep -cE "$5" <<<"$lines")
  if [ "$n" -eq 0 ]; then echo "PASS $2: $1"; else
    echo "FAIL $2: $1 ($n matching lines)"; fails=$((fails + 1)); fi
}
# D and E: new game, Intro movie skipped with A, into level 1, which opens with an in-engine
# cutscene, driven by autoplay scripts that wait for each step (a wall-clock pad script pressed into
# the wrong screen on a loaded machine, notes/bugs.md "Flaky under load: skips run D").
scripts=$here/../autoplay
for run in ${*:-A B C D E K}; do case $run in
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
  D) "$here/run_game.sh" D 400 --eatlead_debug.log_game_state=true "--eatlead.autoplay=$scripts/skips_D.txt"
     check "the script reached every step" D "has" "autoplay: finished, 0 failure\(s\)"
     check "A skips the Intro movie" D "has" "movie Intro returned 2"
     check "the level's opening cutscene reaches CinematicSkip" D "has" "skippable_gate [1-9]"
     check "Y in the pause menu is taken" D "has" "Y in the pause menu"
     check "the menu closes" D "has" "pause menu closed"
     check "Y skips the cutscene with the game's own skip" D "has" "skipping cinematic [0-9A-F]+ \(Y\)"
     check "on a pad the pause menu prompt names Y" D "has" 'prompt shows "Y  Skip cutscene"'
     none_between "START alone pauses and does not skip" D "MARKER D START alone" \
       "MARKER D Y in the pause menu" "skipping cinematic"
     # This cutscene is not content-skippable, so CinematicSkip only gets past its skippable gate
     # (and counts skip_trigger) when we force it for a Y request. Forcing it at any other time is
     # the regression the review found: in a cutscene that does not pause on START, START would skip.
     none_between "the skippable gate stays shut until Y" D "Intro returned" \
       "MARKER D Y in the pause menu" "skip_trigger [1-9]" ;;
  E) "$here/run_game.sh" E 400 --eatlead_debug.log_game_state=true "--eatlead.autoplay=$scripts/skips_E.txt"
     check "the script reached the cutscene and pressed Y in it" E "has" "autoplay: finished, 0 failure\(s\)"
     check "the level's opening cutscene reaches CinematicSkip" E "has" "skippable_gate [1-9]"
     check "Y without the pause menu is ignored" E "lacks" "Y in the pause menu"
     none_between "nothing skips the cutscene" E "MARKER E Y without pause" "MARKER E end" \
       "skipping cinematic"
     check "the skippable gate is never forced without Y" E "lacks" "skip_trigger [1-9]" ;;
  # K: run D on the keyboard only (headless has no controller). The prompts name the bound keys
  # (Dan, v0.1.0-playtest.1: the pause menu said Y while Y was Q on the keyboard).
  K) "$here/run_game.sh" K 400 --eatlead_debug.log_game_state=true "--eatlead.autoplay=$scripts/skips_K.txt"
     check "the script reached every step" K "has" "autoplay: finished, 0 failure\(s\)"
     check "the movie prompt names Space and Esc" K "has" 'prompt shows "Space / Esc  Skip"'
     check "the pause menu prompt names Q" K "has" 'prompt shows "Q  Skip cutscene"'
     check "no prompt names a pad button" K "lacks" 'prompt shows "(.* )?(A|B|X|Y|START)[ ,]'
     check "Q skips the cutscene with the game's own skip" K "has" "skipping cinematic [0-9A-F]+ \(Y\)" ;;
esac; done
echo "failures: $fails"
exit $fails

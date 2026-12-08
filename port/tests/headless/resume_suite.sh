#!/bin/bash
# Headless checks for "resume where you left off" (eatlead.resume_on_launch, notes/savestate.md
# section 3). Needs the Linux Release build and the disc (see port/tests/README.md), and a seeded
# user folder with a save in level 1: EATLEAD_RESUME_SEED (for example the user folder of a
# flow_suite.sh G run, which saves in level 1). Usage: resume_suite.sh [V O N C T P B S Y].
# Exit code = failures.
set -u
here=$(cd "$(dirname "$0")" && pwd)
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}
scripts=$here/../autoplay
seed=${EATLEAD_RESUME_SEED:-}
fails=0
pass() { echo "PASS $1: $2"; }
fail() { echo "FAIL $1: $2"; fails=$((fails + 1)); }
check() {  # check <desc> <run> <has|lacks> <extended regex>
  local n; n=$(grep -cE "$4" "$out/$2/all.log")
  if { [ "$3" = has ] && [ "$n" -gt 0 ]; } || { [ "$3" = lacks ] && [ "$n" -eq 0 ]; }; then
    pass "$2" "$1"; else fail "$2" "$1 (matches=$n)"; fi
}
no_level() {  # no_level <run>: no map but the front end was opened
  local n; n=$(grep -E "eatlead: loading maps" "$out/$1/all.log" | grep -vc "ce314ea5f3f1f99e")
  if [ "$n" -eq 0 ]; then pass "$1" "no level loads"; else fail "$1" "no level loads ($n map opens)"; fi
}
# A copy of the seed with its save file damaged: random bytes of the same size, or cut short.
damaged_seed() {  # damaged_seed <dir> <random|short>
  rm -rf "$1"; cp -a "$seed" "$1"
  local f; f=$(find "$1" -name 'Save*.sav' | head -1)
  if [ "$2" = random ]; then head -c "$(stat -c %s "$f")" /dev/urandom > "$f.new"; else head -c 100 "$f" > "$f.new"; fi
  mv "$f.new" "$f"
}
ON=--eatlead.resume_on_launch=true
LOG="--eatlead_resume.debug_log=true --eatlead_debug.log_game_state=true"
# Lines that only the walk's own presses produce.
WALKED="eatlead_resume: (title up, pressing START|main menu up)"
if [ -z "$seed" ] || ! find "$seed" -name 'Save*.sav' | grep -q .; then
  echo "EATLEAD_RESUME_SEED must name a user folder with a Save*.sav"; exit 1
fi
for run in ${*:-V O N C T P B S Y}; do case $run in
  # A save in level 1: the walk goes title, START, main menu, A, ops 13 and 3, A, YES, and the
  # saved level loads.
  V) EATLEAD_SEED_USER=$seed "$here/run_game.sh" V 200 $ON $LOG "--eatlead.autoplay=$scripts/resume_wait.txt"
     check "the walk ends resumed" V has "eatlead_resume: resumed"
     check "the saved level loads" V has "eatlead: loading maps.342be9db1b25fc10\.map"
     check "through the game's own Continue (profile check, load prompt)" V has "eatlead_resume: the load prompt is up"
     check "it never gives up" V lacks "eatlead_resume: gave up" ;;
  # Setting off (the default): nothing at all.
  O) EATLEAD_SEED_USER=$seed "$here/run_game.sh" O 200 $LOG "--eatlead.autoplay=$scripts/resume_wait.txt"
     check "off by default" O has "eatlead_resume: off"
     check "nothing pressed" O lacks "$WALKED"
     no_level O ;;
  # No save (a fresh user folder): stays on the menu; above all, no new game is started.
  N) "$here/run_game.sh" N 200 $ON $LOG "--eatlead.autoplay=$scripts/resume_wait.txt"
     check "no save file: it does not run" N has "eatlead_resume: no save file"
     check "nothing pressed" N lacks "$WALKED"
     check "no new game" N lacks "loading maps.3e7adf58b645e78e" ;;
  # A damaged save (random bytes / cut to 100 bytes): YES is taken, nothing loads, the walk gives
  # up, and the main menu still answers.
  C|T) kind=random; [ "$run" = T ] && kind=short
     damaged_seed "$out/$run-seed" $kind
     EATLEAD_SEED_USER=$out/$run-seed "$here/run_game.sh" $run 200 $ON $LOG "--eatlead.autoplay=$scripts/resume_damaged.txt"
     check "the walk reaches YES" $run has "eatlead_resume: the load prompt is up"
     check "and gives up when nothing loads" $run has "eatlead_resume: gave up: no map loaded after YES"
     no_level $run
     check "the main menu still answers (A asks again to load the save)" $run has "autoplay: finished, 0 failure\(s\)" ;;
  # The save is there but the profile file is not (notes/review-flow.md RL2): the game treats it as a
  # new profile (save op 14), whose next A would open New Game. The walk must stop there.
  P) rm -rf "$out/P-seed"; cp -a "$seed" "$out/P-seed"
     find "$out/P-seed" -name 'Profile1' -type f -delete
     EATLEAD_SEED_USER=$out/P-seed "$here/run_game.sh" P 200 $ON $LOG "--eatlead.autoplay=$scripts/resume_wait.txt"
     check "the walk reaches the first item" P has "eatlead_resume: main menu up"
     check "and stops at op 14 (a new profile)" P has "eatlead_resume: gave up: a new profile \(save op 14\)"
     check "New Game's difficulty screen never opens" P lacks "DG_Difficulty"
     no_level P ;;
  # A stick push on the load prompt (notes/review-flow.md RL1): the player's input, so the walk
  # stops and never answers the prompt itself.
  Y) EATLEAD_SEED_USER=$seed "$here/run_game.sh" Y 200 $ON $LOG "--eatlead.autoplay=$scripts/resume_stick.txt"
     check "the walk reaches the load prompt" Y has "eatlead_resume: the load prompt is up"
     check "a stick push cancels it" Y has "eatlead_resume: cancelled: the player pressed"
     check "the walk never answers the prompt (no op 6)" Y lacks "save op [0-9A-F]+ op 6 "
     no_level Y ;;
  # BACK or Shift held while the game starts: bypassed, nothing pressed.
  B) EATLEAD_SEED_USER=$seed "$here/run_game.sh" B 200 $ON $LOG "--eatlead.autoplay=$scripts/resume_back.txt"
     check "BACK at start-up bypasses" B has "eatlead_resume: bypassed"
     check "nothing pressed" B lacks "$WALKED"
     no_level B ;;
  S) EATLEAD_SEED_USER=$seed "$here/run_game.sh" S 200 $ON $LOG "--eatlead.autoplay=$scripts/resume_shift.txt"
     check "Shift at start-up bypasses" S has "eatlead_resume: bypassed"
     check "nothing pressed" S lacks "$WALKED"
     no_level S ;;
  *) echo "unknown run $run"; fails=$((fails + 1)) ;;
esac; done
echo "$fails failure(s)"
exit $fails

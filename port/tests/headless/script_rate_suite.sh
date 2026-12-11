#!/bin/bash
# Headless check that the game's scripts count real time at 30 and 60 fps (notes/60fps.md, "Script
# frame counts (QTE speed)"). Needs the Linux Release build and the disc (port/tests/README.md).
# Usage: script_rate_suite.sh [T S O]. Exit code = failing checks.
#
# The scripts turn seconds into updates with UPDATES_PER_SEC: a script countdown of N seconds
# lasts N * UPDATES_PER_SEC updates. Animations, and everything else the engine times, follow game
# time (ticks, 600 a second). So a script's countdown keeps pace with the game only when
# UPDATES_PER_SEC updates take one second of game time. Level 1's opening cutscene starts with a
# material fade (FX_ModMaterialVar) that reads the constant every update;
# eatlead_debug.log_script_rate logs each read with the game time, so the suite measures, over the
# fade's updates, script seconds (updates / UPDATES_PER_SEC) per second of game time: 1.0 on the
# console, 2.0 at 60 fps with the disc's 30 (the playtest report: boss button prompts run fast).
# Boss fights and slow motion use the same constant, but no level that has them can be reached
# headless. Wall-clock time is printed too; it depends on the machine's load.
set -u
here=$(cd "$(dirname "$0")" && pwd)
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}
fails=0
pass() { echo "PASS $1"; }
fail() { echo "FAIL $1"; fails=$((fails + 1)); }
check() {  # check <desc> <run> <has|lacks> <extended regex>
  local n; n=$(grep -cE "$4" "$out/$2/all.log")
  if { [ "$3" = has ] && [ "$n" -gt 0 ]; } || { [ "$3" = lacks ] && [ "$n" -eq 0 ]; }; then
    pass "$2: $1"; else fail "$2: $1 (matches=$n)"; fi
}
# "<UPDATES_PER_SEC> <updates> <script s per game s> <game ms> <wall ms>" for run $1, over the
# fade's reads; "nan nan nan nan nan" when the fade was not logged.
measure() {
  python3 - "$out/$1/all.log" <<'PY'
import re, sys
value = None; reads = []
for line in open(sys.argv[1], errors='replace'):
    m = re.search(r'script_rate: FX_ModMaterialVar reads UPDATES_PER_SEC = ([\d.]+)', line)
    if m and value is None: value = float(m.group(1))
    m = re.search(r'script_rate: FX_ModMaterialVar read \d+ at frame \d+ game (\d+) t ([\d.]+) ms', line)
    if m: reads.append((int(m.group(1)), float(m.group(2))))
if value is None or len(reads) < 10 or reads[-1][0] == reads[0][0]:
    print('nan nan nan nan nan'); sys.exit()
updates = len(reads) - 1
game_s = (reads[-1][0] - reads[0][0]) / 600.0
print(f'{value:g} {updates} {updates / value / game_s:.2f} {game_s * 1000:.0f} {reads[-1][1] - reads[0][1]:.0f}')
PY
}
# checkrange <desc> <run> <value> <low> <high>
checkrange() {
  if python3 -c "import sys; v = float('$3'); sys.exit(0 if $4 <= v <= $5 else 1)"; then
    pass "$2: $1 ($3)"; else fail "$2: $1 ($3, want $4..$5)"; fi
}
LOG="--eatlead_debug.log_game_state=true --eatlead_debug.log_script_rate=true"
script=--eatlead.autoplay=$here/../autoplay/script_rate.txt
for run in ${*:-T S O}; do
  case $run in
    T) "$here/run_game.sh" T 400 $LOG --eatlead.fps=30 "$script"; want=30 ;;
    S) "$here/run_game.sh" S 400 $LOG --eatlead.fps=60 "$script"; want=60 ;;
    # The disc's behaviour at 60 fps: shows the measurement sees the bug.
    O) "$here/run_game.sh" O 400 $LOG --eatlead.fps=60 --eatlead_debug.script_rate_fix=false "$script"; want=30 ;;
    *) continue ;;
  esac
  check "the script reached every step" $run "has" "autoplay: finished, 0 failure\(s\)"
  read -r value updates ratio game_ms wall_ms <<<"$(measure $run)"
  echo "     $run: UPDATES_PER_SEC $value; $updates updates took $game_ms ms of game time ($wall_ms ms wall)"
  checkrange "the fade's script is given UPDATES_PER_SEC $want" $run "$value" $want $want
  if [ "$run" = O ]; then
    checkrange "without the fix script time runs twice as fast as game time" $run "$ratio" 1.9 2.1
  else
    checkrange "script time runs at game time (+-5%)" $run "$ratio" 0.95 1.05
  fi
done
echo "failures: $fails"
exit $fails

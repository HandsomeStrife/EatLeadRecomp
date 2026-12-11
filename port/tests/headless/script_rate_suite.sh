#!/bin/bash
# Headless checks that the right script reads of UPDATES_PER_SEC get the real update rate at 30 and
# 60 fps, and the rest keep the disc's 30 (notes/60fps.md section 9, notes/review-qte-speed.md).
# Needs the Linux Release build and the disc (port/tests/README.md).
# Usage: script_rate_suite.sh [T S O]. Exit code = failing checks.
#
# What it measures, and what it does not:
# 1. The census (eatlead_debug.script_rate_census) logs every reference to the constant in memory
#    with its owner, expression and the value the hook would give it: at boot (the 25 in the .gam)
#    and in level 1 (plus that level's MGR_MusicFade). It checks the allow-list's split: 13 (14 in a
#    level) get the real rate and the 12 frames-to-seconds uses keep 30, among them CoverLeanStart's
#    "6 / UPS", the aim assist's deadstick check and all three of the camera's Reorient references,
#    which no headless route reaches.
# 2. The wiring: level 1's opening cutscene starts with a material fade (FX_ModMaterialVar) that
#    reads the constant every update; eatlead_debug.log_script_rate logs each read with the value and
#    the game time. The suite checks the value the fade gets, and reports updates / UPDATES_PER_SEC
#    per second of game time over the fade. Updates per game second is the frame rate, so this ratio
#    is fps / UPDATES_PER_SEC: 1.0 says the value given is the real rate and reaches the script
#    (2.0 at 60 fps with the disc's 30). It does not time a countdown, and the fade is a
#    seconds-to-updates use, so it cannot see a frames-to-seconds use going wrong; check 1 covers
#    that. Boss fights and slow motion can't be reached headless.
# Wall-clock time is printed too; it depends on the machine's load.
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
    m = re.search(r'script_rate: FX_ModMaterialVar \[x / UPS\] reads UPDATES_PER_SEC = ([\d.]+)', line)
    if m and value is None: value = float(m.group(1))
    m = re.search(r'script_rate: FX_ModMaterialVar \[x / UPS\] read \d+ = [\d.]+ at frame \d+ game (\d+) t ([\d.]+) ms', line)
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
LOG="--eatlead_debug.log_game_state=true --eatlead_debug.log_script_rate=true --eatlead_debug.script_rate_census=true"
front=maps.ce314ea5f3f1f99e\\.map
level=maps.342be9db1b25fc10\\.map
# census <run> <value the allow-listed get> <how many are allow-listed at boot>. The census runs at
# the first read (in the front end) and the first after each map change.
census() {
  local real=$2 n=$3
  check "boot census: 25 references, $n on the allow-list, the rest keep 30" $1 has \
    "script_rate: census in ($front|boot): 25 references, $n on the allow-list, $((25 - n)) keep 30"
  check "level 1 census: 26 references (its MGR_MusicFade too)" $1 has \
    "script_rate: census in $level: 26 references, $((n + 1)) on the allow-list, $((25 - n)) keep 30"
  check "CoverLeanStart (6 frames / UPS) gets 30" $1 has "census: CHAR_Biped\.CoverLeanStart \[6 / UPS\] gets 30 "
  check "and no cover reference gets anything else" $1 lacks "census: CHAR_Biped\.Cover.* gets [^3]"
  check "the aim assist's deadstick check (6 / UPS) gets 30" $1 has \
    "census: MGR_Camera\.UpdateAimAssist \[6 / UPS\] gets 30 "
  check "the camera's 3-frame pad gets 30" $1 has "census: MGR_Camera\.Reorient \[\(\+\) / UPS\] gets 30 "
  check "and the camera's Reorient frame count and turn rate get 30 too" $1 has \
    "census: MGR_Camera\.Reorient \[x \* UPS\] gets 30 "
  check "no Reorient reference gets anything else" $1 lacks "census: MGR_Camera\.Reorient .* gets [^3]"
  check "level 1's music fade gets $real (its owner path reads cleanly)" $1 has \
    "census: 01_JapaneseRestaurant1\.MGR_MusicFade\.Ready \[x \* UPS\] gets $real "
  check "the boss button-prompt meter gets $real" $1 has \
    "census: DG_BossMelee\.Main\.Group_FPrompt \[x \* UPS\] gets $real "
  check "slow motion gets $real" $1 has "census: MGR_GameTime\.Running \[x \* UPS\] gets $real "
  check "no reference the hook can't read" $1 lacks "census: .*\[\?\]|census: \? "
}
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
  case $run in
    T) census T 30 13 ;;
    S) census S 60 13 ;;
    O) census O 30 13 ;;
  esac
  read -r value updates ratio game_ms wall_ms <<<"$(measure $run)"
  echo "     $run: UPDATES_PER_SEC $value; $updates updates took $game_ms ms of game time ($wall_ms ms wall)"
  checkrange "the fade's script is given UPDATES_PER_SEC $want" $run "$value" $want $want
  if [ "$run" = O ]; then
    checkrange "without the fix the fade's script gets half the frame rate (fps / UPS = 2)" $run "$ratio" 1.9 2.1
  else
    checkrange "the fade's script gets the frame rate (fps / UPS = 1, +-5%)" $run "$ratio" 0.95 1.05
  fi
done
echo "failures: $fails"
exit $fails

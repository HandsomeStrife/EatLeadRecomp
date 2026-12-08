#!/bin/bash
# Headless checks for the autoplay harness at shutdown. Needs the Linux Release build and the disc
# (see port/tests/README.md). Usage: autoplay_suite.sh [S Q]. Exit code = failures.
set -u
here=$(cd "$(dirname "$0")" && pwd)
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}
fails=0
pass() { echo "PASS $1: $2"; }
fail() { echo "FAIL $1: $2"; fails=$((fails + 1)); }
check() {  # check <desc> <run> <has|lacks> <extended regex>
  local n; n=$(grep -cE "$4" "$out/$2/all.log")
  if { [ "$3" = has ] && [ "$n" -gt 0 ]; } || { [ "$3" = lacks ] && [ "$n" -eq 0 ]; }; then
    pass "$2" "$1"; else fail "$2" "$1 (matches=$n)"; fi
}
script() {  # script <run> <text>: writes the run's script, prints its path
  local f="$out/$1.autoplay.txt"; mkdir -p "$out"; printf '%s\n' "$2" > "$f"; echo "$f"
}
for run in ${*:-S Q}; do case $run in
  # notes/review-autoplay.md A1: SIGINT while a wait_for is pending. Without autoplay::Stop() in
  # OnShutdown the script thread held the app open until the wait ran out (here 10 minutes).
  S) f=$(script S "wait_for this-line-never-appears 600")
     start=$(date +%s)
     EATLEAD_KILL_AFTER_S=20 "$here/run_game.sh" S 25 "--eatlead.autoplay=$f"
     took=$(( $(date +%s) - start ))
     check "the script was waiting" S has "autoplay: wait_for 'this-line-never-appears'"
     code=$(cat "$out/S/exit_code")
     if [ "$code" != 137 ] && [ "$took" -lt 40 ]; then pass S "SIGINT closes the game while a wait_for is pending (exit $code, ${took} s)"
     else fail S "SIGINT closes the game while a wait_for is pending (exit $code, ${took} s, 137 = had to be killed)"; fi
     check "the script was stopped" S has "autoplay: finished, 0 failure\(s\) \(stopped\)" ;;
  # The script's own quit: the shutdown joins the script thread that asked for it.
  Q) f=$(script Q "wait 3
quit")
     EATLEAD_KILL_AFTER_S=20 "$here/run_game.sh" Q 60 "--eatlead.autoplay=$f"
     code=$(cat "$out/Q/exit_code")
     if [ "$code" = 0 ]; then pass Q "quit exits with 0"; else fail Q "quit exits with 0 (got $code)"; fi
     check "the script finished" Q has "autoplay: finished, 0 failure\(s\)" ;;
  *) echo "unknown run $run"; fails=$((fails + 1)) ;;
esac; done
echo "$fails failure(s)"
exit $fails

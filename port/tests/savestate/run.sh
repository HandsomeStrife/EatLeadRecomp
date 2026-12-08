#!/bin/bash
# Savestate spike: run one autoplay script headless with the dumper on.
# Usage: run.sh <label> <script name: baseline|capture|restore> <dump dir> [secs]
set -u
here=$(cd "$(dirname "$0")" && pwd)
label=$1; script=$2; dumps=$3; secs=${4:-420}
mkdir -p "$dumps"
"$here/../headless/run_game.sh" "$label" "$secs" \
  --eatlead.autoplay="$here/$script.full.txt" --eatlead_debug.log_game_state=true \
  --eatlead_savestate.dir="$dumps" --eatlead_savestate.probe_log=true ${SS_EXTRA:-}
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}/$label
grep -E "autoplay: (finished|wait_for.*timed|FAIL)|savestate:" "$out/all.log" | grep -v "probe t=" | tail -20
echo "exit $(cat "$out/exit_code")"

#!/bin/bash
# Savestate spike: like run.sh restore, but the game runs under gdb; the timeout's SIGINT stops it
# and gdb prints every thread's backtrace to <out>/gdb.txt.
set -u
here=$(cd "$(dirname "$0")" && pwd)
port=$(cd "$here/../.." && pwd)
label=$1; dumps=$2; secs=$3
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}/$label
rm -rf "$out"; mkdir -p "$out"
cd "$port/out/build/linux-amd64/Release"
SDL_AUDIODRIVER=dummy xvfb-run -a -s '-screen 0 1280x720x24' timeout -s INT -k 120 "$secs" \
  gdb -batch -ex "handle all nostop noprint pass" -ex "handle SIGINT stop print nopass" -ex run \
  -ex "thread apply all bt 30" -ex kill --args ./eatlead \
  --title.game_root="$port/../game/disc" --gpu.driver=null --kernel.headless=true \
  --app.user_root="$out/user" --app.cache_root="$out/cache" --app.log_root="$out/logs" \
  --eatlead.autoplay="$here/${SS_SCRIPT:-restore}.full.txt" --eatlead_debug.log_game_state=true \
  --eatlead_savestate.dir="$dumps" --eatlead_savestate.probe_log=true ${SS_EXTRA:-} \
  > "$out/gdb.txt" 2>&1
cat "$out"/logs/*.log > "$out/all.log" 2>/dev/null

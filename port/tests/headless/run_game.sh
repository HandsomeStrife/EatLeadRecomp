#!/bin/bash
# Boots the Linux Release build headless (Xvfb, null GPU, dummy audio) for a fixed time.
# Usage: run_game.sh <label> <seconds> [game args...]
# Output: $EATLEAD_TEST_OUT/<label>/all.log (default ${TMPDIR:-/tmp}/eatlead-tests).
# EATLEAD_GAME_ROOT: the disc folder (default <repo>/game/disc).
# EATLEAD_SEED_USER: a user folder (saves, profile) copied in before the boot.
# EATLEAD_EXE_DIR: the build to run (default the linux-amd64 Release build).
# A game still running EATLEAD_KILL_AFTER_S (default 60) after the SIGINT is killed; the exit code
# (124 after the SIGINT, 137 when killed) goes to <label>/exit_code.
set -u
label=$1; secs=$2; shift 2
here=$(cd "$(dirname "$0")" && pwd)
port=$(cd "$here/../.." && pwd)
game_root=${EATLEAD_GAME_ROOT:-$port/../game/disc}
exe_dir=${EATLEAD_EXE_DIR:-$port/out/build/linux-amd64/Release}
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}/$label
rm -rf "$out"; mkdir -p "$out"
if [ -n "${EATLEAD_SEED_USER:-}" ]; then cp -a "$EATLEAD_SEED_USER" "$out/user"; fi
cd "$exe_dir"
# The exit code is written inside xvfb-run: xvfb-run's own can be another one (5 when it could not
# remove its temporary folder, after the game has ended), which says nothing about the game.
SDL_AUDIODRIVER=dummy xvfb-run -a -s '-screen 0 1280x720x24' bash -c 'code=$1; shift; "$@"; echo $? > "$code"' \
  run_game "$out/exit_code" timeout -s INT -k "${EATLEAD_KILL_AFTER_S:-60}" "$secs" ./eatlead \
  --title.game_root="$game_root" --gpu.driver=null --kernel.headless=true \
  --eatlead_cutscenes.debug_log_hooks_s=2 \
  --app.user_root="$out/user" --app.cache_root="$out/cache" --app.log_root="$out/logs" "$@" \
  > "$out/stdout.txt" 2>&1
xvfb=$?
# No code: the game never started (no X server). xvfb-run's code then stands in for it.
[ -s "$out/exit_code" ] || echo "xvfb-run $xvfb" > "$out/exit_code"
cat "$out"/logs/*.log > "$out/all.log" 2>/dev/null

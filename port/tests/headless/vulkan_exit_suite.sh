#!/bin/bash
# A warm Vulkan start that creates stored pipelines must run and exit cleanly (notes/bugs.md, I1: a
# toml++ configuration mismatch aborted the game the moment the stored list was created, when the
# "Optimising shaders" runtime wrote warm.toml). Needs the Linux Release build, the disc, Xvfb and a
# Vulkan device (a GPU, or Mesa's lavapipe; VK_ICD_FILENAMES picks one). Usage: vulkan_exit_suite.sh.
# Exit code = failures. It prints the device it ran on: on lavapipe alone the game also aborts in its
# teardown after the quit, a separate open bug (notes/bugs.md, LP1). That abort, and only that one, is
# reported KNOWN and not counted: on lavapipe, after the logged quit, a glibc heap error, the crash
# stack in the SDK's Vulkan backend, and none of I1's signs.
#   R  record: a fresh cache, the game quits 5 s after the front end; the pipeline list is written
#   W  warm: the same cache, so the stored list is created at startup; then the same quit
set -u
here=$(cd "$(dirname "$0")" && pwd)
port=$(cd "$here/../.." && pwd)
game_root=${EATLEAD_GAME_ROOT:-$port/../game/disc}
exe_dir=${EATLEAD_EXE_DIR:-$port/out/build/linux-amd64/Release}
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}/vulkan_exit
fails=0; known=0
pass() { echo "PASS $1: $2"; }
fail() { echo "FAIL $1: $2"; fails=$((fails + 1)); }
device=
boot() {  # boot <run>: one Vulkan boot on the shared cache; the game's own exit code to <run>/exit_code
  local dir="$out/$1"; mkdir -p "$dir"
  # LIBC_FATAL_STDERR_: glibc writes a heap error to the terminal otherwise, not to stdout.txt.
  (cd "$exe_dir" && LIBC_FATAL_STDERR_=1 SDL_AUDIODRIVER=dummy xvfb-run -a -s '-screen 0 1280x720x24' timeout -s INT -k 30 120 ./eatlead \
    --title.game_root="$game_root" --gpu.driver=vulkan --eatlead_quit.debug_quit_after_s=5 \
    --app.user_root="$out/user" --app.cache_root="$out/cache" --app.log_root="$dir/logs" > "$dir/stdout.txt" 2>&1)
  echo $? > "$dir/exit_code"
  cat "$dir"/logs/*.log > "$dir/all.log" 2>/dev/null
}
# I1's signs: toml++'s formatter asked the allocator for 2^63 bytes ("host allocator: out of memory"),
# and the throw ended the game ("uncaught std::bad_alloc", or std::terminate).
i1_abort() { grep -qE "uncaught std::|std::terminate|terminate called|bad_alloc|out of memory" "$out/$1/all.log" "$out/$1/stdout.txt"; }
lavapipe_teardown() {  # lavapipe_teardown <run>: the run ended in LP1, and nothing else went wrong
  local dir="$out/$1" quit crash
  [[ $device == llvmpipe* ]] && [ "$(cat "$dir/exit_code")" = 134 ] || return 1
  grep -qE "double free or corruption|corrupted size vs\. prev_size|free\(\): invalid" "$dir/stdout.txt" || return 1
  grep -qE '^ +\[ *[0-9]+\] .*\(librexgpu-xenos-vulkan\.so\+' "$dir/stdout.txt" && ! i1_abort "$1" || return 1
  quit=$(grep -n "quit to desktop requested" "$dir/all.log" | head -1 | cut -d: -f1)
  crash=$(grep -n "crash report" "$dir/all.log" | head -1 | cut -d: -f1)
  [ -n "$quit" ] && [ -n "$crash" ] && [ "$crash" -gt "$quit" ]
}
known_lp1() { echo "KNOWN $1: $2 (lavapipe aborts in its teardown after the quit, notes/bugs.md LP1; not counted)"; known=$((known + 1)); }
exit_zero() {  # exit_zero <run> <desc>
  local code; code=$(cat "$out/$1/exit_code")
  if [ "$code" = 0 ]; then pass "$1" "$2 (exit 0)"
  elif lavapipe_teardown "$1"; then known_lp1 "$1" "$2"
  else fail "$1" "$2 (exit $code; 134 = abort, 124 = had to be stopped)"; fi
}

rm -rf "$out"; mkdir -p "$out"
boot R
device=$(grep -oE "Vulkan device '[^']+'" "$out/R/all.log" | head -1 | cut -d"'" -f2)
if [ -n "$device" ]; then
  echo "Vulkan device: $device"
  exit_zero R "a fresh cache records and quits cleanly"
  list=$(ls "$out"/cache/shaders/shareable/*.vk.xpso 2>/dev/null | head -1)
  size=$( [ -n "$list" ] && stat -c %s "$list" || echo 0)
  if [ "$size" -gt 12 ]; then pass R "the pipeline list was written ($size bytes)"; else fail R "no pipeline list was written"; fi

  rm -f "$out/cache/shaders/warm.toml"
  boot W
  created=$(grep -oE "precompile: [0-9]+ pipelines created" "$out/W/all.log" | grep -oE "[0-9]+" | head -1)
  if [ "${created:-0}" -gt 0 ]; then pass W "the stored list was created at startup ($created pipelines)"
  else fail W "the stored list was not created at startup"; fi
  exit_zero W "a warm start with stored pipelines runs and quits cleanly"
  if [ -f "$out/cache/shaders/warm.toml" ]; then pass W "warm.toml was written"; else fail W "warm.toml was not written"; fi
  if i1_abort W; then fail W "an abort was logged (I1's signs: bad_alloc, out of memory or terminate)"
  elif ! grep -qE "SIGABRT|double free" "$out/W/all.log" "$out/W/stdout.txt"; then pass W "no abort logged"
  elif lavapipe_teardown W; then known_lp1 W "an abort was logged"
  else fail W "an abort was logged"; fi
else
  echo "SKIP: no Vulkan device ($out/R/all.log)"
fi
echo "$fails failure(s)${device:+ on $device}$( [ "$known" -gt 0 ] && echo ", $known known (LP1)")"
exit $fails

#!/bin/bash
# Headless checks for PC Settings > Display > Display type (kernel.display_gamma_type, see
# notes/brightness.md): the presented title screen is brighter with PC monitor than with TV. Needs
# the Linux Release build built against an SDK with the setting, the disc, Xvfb, ImageMagick's
# import, python3 with Pillow, and Mesa's lavapipe: a GPU's present to Xvfb grabs as black, so the
# suite picks lavapipe (EATLEAD_VK_ICD to use another driver). Usage: display_type_suite.sh
# [S B]. Exit code = failing checks. Run it alone: one game at a time on a shared machine.
#   S  title screen: TV, then PC monitor, then TV again, switched live (autoplay/display_type.txt)
#   B  booted with PC monitor (autoplay/display_type_boot.txt)
# The autoplay screenshot is taken before the gamma ramp, so the suite grabs the real presented
# window instead (import -window root on its own Xvfb), 3 s after each "grab" marker, and compares
# mean luma (BT.709 weights on the 0-255 codes). notes/brightness.md measured 50.1 (TV) and 62.0
# (PC monitor) on this screen.
set -u
here=$(cd "$(dirname "$0")" && pwd)
port=$(cd "$here/../.." && pwd)
game_root=${EATLEAD_GAME_ROOT:-$port/../game/disc}
icd=${EATLEAD_VK_ICD:-/usr/share/vulkan/icd.d/lvp_icd.x86_64.json}
exe_dir=${EATLEAD_EXE_DIR:-$port/out/build/linux-amd64/Release}
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}/display_type
fails=0
pass() { echo "PASS $1: $2"; }
fail() { echo "FAIL $1: $2"; fails=$((fails + 1)); }

boot() {  # boot <run> <script> [game args...]: one Vulkan boot, grabbing the window at each marker
  local run=$1 script=$2; shift 2
  local dir="$out/$run" display=$((90 + RANDOM % 400)) game grabbed=" " name
  rm -rf "$dir"; mkdir -p "$dir"
  Xvfb ":$display" -screen 0 1280x720x24 -nolisten tcp > "$dir/xvfb.txt" 2>&1 &
  local xvfb=$!
  # A loaded machine can take seconds to start it.
  for _ in $(seq 300); do [ -e "/tmp/.X11-unix/X$display" ] && break; sleep 0.1; done
  if [ ! -e "/tmp/.X11-unix/X$display" ]; then
    echo "Xvfb :$display did not start in 30 s" > "$dir/all.log"; kill "$xvfb" 2>/dev/null; return
  fi
  (cd "$exe_dir" && DISPLAY=":$display" VK_ICD_FILENAMES="$icd" SDL_AUDIODRIVER=dummy timeout -s INT -k 30 600 ./eatlead \
    --title.game_root="$game_root" --gpu.driver=vulkan --kernel.headless=true \
    --eatlead.autoplay="$here/../autoplay/$script" \
    --app.user_root="$dir/user" --app.cache_root="$dir/cache" --app.log_root="$dir/logs" "$@" \
    > "$dir/stdout.txt" 2>&1) &
  game=$!
  while kill -0 "$game" 2>/dev/null; do
    for name in $(cat "$dir"/logs/*.log 2>/dev/null | sed -n 's/.*autoplay: MARKER grab \([a-z_]*\).*/\1/p'); do
      [[ $grabbed == *" $name "* ]] && continue
      grabbed+="$name "
      sleep 3
      DISPLAY=":$display" import -window root "$dir/$name.png" 2>> "$dir/import.txt"
    done
    sleep 0.5
  done
  wait "$game"; echo $? > "$dir/exit_code"
  kill "$xvfb" 2>/dev/null; wait "$xvfb" 2>/dev/null
  cat "$dir"/logs/*.log > "$dir/all.log" 2>/dev/null
}

luma() {  # luma <run> <name>: mean luma of the grab, or empty when there is none
  [ -f "$out/$1/$2.png" ] || return
  python3 -I -c 'import sys; from PIL import Image
im = Image.open(sys.argv[1]).convert("RGB"); px = im.getdata()
print(f"{sum(0.2126 * r + 0.7152 * g + 0.0722 * b for r, g, b in px) / len(px):.1f}")' "$out/$1/$2.png"
}
finished() {  # finished <run>: the script reached its end without a failed wait
  if grep -qE "autoplay: finished, 0 failure\(s\)" "$out/$1/all.log"; then pass "$1" "the script reached every step"
  else fail "$1" "the script did not finish cleanly ($out/$1/all.log)"; fi
}
within() {  # within <run> <desc> <value> <min> <max>
  if [ -n "$3" ] && python3 -I -c 'import sys; sys.exit(not float(sys.argv[2]) <= float(sys.argv[1]) <= float(sys.argv[3]))' "$3" "$4" "$5"; then
    pass "$1" "$2: $3 (expected $4 to $5)"
  else
    fail "$1" "$2: ${3:-no grab} (expected $4 to $5)"
  fi
}

mkdir -p "$out"
for run in ${*:-S B}; do case $run in
  S) boot S display_type.txt
     finished S
     tv=$(luma S tv); pc=$(luma S pc); tv_again=$(luma S tv_again)
     within S "TV (the console's HDTV curve), mean luma" "$tv" 45 55
     within S "PC monitor (sRGB) switched live, mean luma" "$pc" 57 67
     within S "PC monitor minus TV" "$( [ -n "$tv" ] && [ -n "$pc" ] && python3 -I -c "print(round($pc - $tv, 1))")" 8 16
     within S "back to TV, minus the first TV" "$( [ -n "$tv" ] && [ -n "$tv_again" ] && python3 -I -c "print(round($tv_again - $tv, 1))")" -2 2
     if grep -qE "display type 1: gamma ramp rebuild requested" "$out/S/all.log" &&
        grep -qE "display type 2: gamma ramp rebuild requested" "$out/S/all.log"; then
       pass S "each change asked the game to rebuild its ramp"
     else
       fail S "a change did not ask for a ramp rebuild"
     fi ;;
  B) boot B display_type_boot.txt --kernel.display_gamma_type=1
     finished B
     within B "PC monitor from the start, mean luma" "$(luma B pc_boot)" 57 67
     if grep -qE "gamma ramp rebuild requested" "$out/B/all.log"; then
       fail B "a ramp rebuild was requested with no change"
     else
       pass B "no ramp rebuild requested without a change"
     fi ;;
esac; done
echo "failures: $fails"
exit $fails

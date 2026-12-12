#!/bin/bash
# Headless checks for the mouse pointer (eatlead_cursor): it hides when the controller or a key is
# used and shows again when the mouse moves, and mouse look keeps it hidden. The controller is
# autoplay's pad presses (through the game's pad read, as a real pad); the mouse and the keys are
# real X input from xdotool, so they take SDL's own path. A driver waits for each MARKER line of
# the script and then moves the pointer or presses a key. The eatlead_cursor lines report what SDL
# shows after each change (SDL_CursorVisible).
# Needs the Linux Release build, the disc, Xvfb and xdotool (port/tests/README.md).
# Usage: cursor_suite.sh [F C D S G]. Exit code = failures.
#   F  front end: pad hides, a desk bump doesn't show, the mouse shows, a key hides, the mouse shows
#   C  front end: pad hides, a left click shows; pad hides again, the wheel shows
#   D  front end: a trigger pulled hides, the mouse shows, the trigger held down doesn't hide it
#      again, letting go does
#   S  PC Settings open (debug_open_after_s): pad hides, the mouse shows, pad hides again
#   G  level 1 gameplay: the pad hides, the mouse takes over and mouse look locks the pointer (it
#      stays hidden, also after a key and the mouse again), Escape pauses and the pointer stays
#      hidden after the SDK frees it
set -u
here=$(cd "$(dirname "$0")" && pwd)
port=$(cd "$here/../.." && pwd)
game_root=${EATLEAD_GAME_ROOT:-$port/../game/disc}
exe_dir=${EATLEAD_EXE_DIR:-$port/out/build/linux-amd64/Release}
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests/cursor-$(date +%Y%m%d-%H%M%S)-$$}
echo "output: $out"
fails=0
pass() { echo "PASS $1: $2"; }
fail() { echo "FAIL $1: $2"; fails=$((fails + 1)); }
# The game's lines: without autoplay's echo of its own wait_for patterns, which would match them.
game_lines() { grep -vE "autoplay: (wait_for '|line [0-9]+: wait_for)" "$1" 2>/dev/null; }
check() {  # check <desc> <run> <has|lacks> <extended regex>
  local n; n=$(game_lines "$out/$2/all.log" | grep -cE -- "$4")
  if { [ "$3" = has ] && [ "$n" -gt 0 ]; } || { [ "$3" = lacks ] && [ "$n" -eq 0 ]; }; then
    pass "$2" "$1"; else fail "$2" "$1 (matches=$n)"; fi
}
# Lines between the first line matching $2 and the first later line matching $3.
between() {
  game_lines "$out/$1/all.log" | awk -v a="$2" -v b="$3" '$0 ~ a && !s {s=1; next} s && $0 ~ b {exit} s {print}'
}
window_has() {  # window_has <desc> <run> <from> <to> <regex>
  if between "$2" "$3" "$4" | grep -qE -- "$5"; then pass "$2" "$1"; else fail "$2" "$1"; fi
}
window_lacks() {  # window_lacks <desc> <run> <from> <to> <regex>
  local n; n=$(between "$2" "$3" "$4" | grep -cE -- "$5")
  if [ "$n" -eq 0 ]; then pass "$2" "$1"; else fail "$2" "$1 (matches=$n)"; fi
}

mkdir -p "$out"
# A display of our own (as slots_suite.sh), so xdotool can reach it: Xvfb picks a free one and
# writes its number once it accepts connections.
displayfile=$out/xvfb-display
: > "$displayfile"
Xvfb -displayfd 5 -screen 0 1280x720x24 -nolisten tcp 5>"$displayfile" >/dev/null 2>&1 &
xvfb=$!
trap 'kill $xvfb 2>/dev/null' EXIT
for _ in $(seq 100); do
  [ -s "$displayfile" ] && break
  kill -0 $xvfb 2>/dev/null || break
  sleep 0.1
done
display=$(tr -dc 0-9 < "$displayfile")
if [ -z "$display" ] || ! kill -0 $xvfb 2>/dev/null; then echo "Xvfb didn't start"; exit 1; fi
xd() { DISPLAY=":$display" timeout 10 xdotool "$@"; }

# await <run> <regex> <seconds>: until the run's live log has a game line matching regex.
await() {
  local until=$((SECONDS + $3))
  while [ $SECONDS -lt $until ]; do
    cat "$out/$1"/logs/*.log 2>/dev/null | grep -vE "autoplay: (wait_for '|line [0-9]+: wait_for)" |
      grep -qE -- "$2" && return 0
    sleep 0.2
  done
  echo "driver $1: no '$2' in $3 s"; return 1
}
# The game's window, focused, with the pointer over its middle (no window manager: focus is ours).
focus() {
  local pid win
  pid=$(pgrep -f -- "^\./eatlead .*--app.log_root=$out/$1/logs" | head -1)  # not timeout's
  win=$(xd search --sync --onlyvisible --pid "$pid" | head -1)
  [ -n "$win" ] || { echo "driver $1: no window"; return 1; }
  xd windowfocus --sync "$win"
  xd mousemove --window "$win" 400 300
}
move() { xd mousemove_relative -- 40 0; sleep 0.2; xd mousemove_relative -- 0 30; }  # a real move
bump() { xd mousemove_relative -- 1 0; sleep 0.2; xd mousemove_relative -- 1 0; sleep 0.2; xd mousemove_relative -- 0 1; }

boot() {  # boot <run> <seconds> <script> [args]: the game, until the script quits or time is up
  local run=$1 secs=$2 f=$3; shift 3
  local dir=$out/$run
  rm -rf "$dir"; mkdir -p "$dir"
  (cd "$exe_dir" && DISPLAY=":$display" SDL_AUDIODRIVER=dummy timeout -s INT -k 30 "$secs" ./eatlead \
     --title.game_root="$game_root" --gpu.driver=null --kernel.headless=true \
     --eatlead_cutscenes.debug_log_hooks_s=2 --app.user_root="$dir/user" --app.cache_root="$dir/cache" --app.log_root="$dir/logs" \
     "--app.config_file=$dir/config.toml" --eatlead_kbm.debug_log=true \
     --eatlead_debug.log_game_state=true "--eatlead.autoplay=$f" "$@" > "$dir/stdout.txt" 2>&1
   echo $? > "$dir/exit_code")
  cat "$dir"/logs/*.log > "$dir/all.log" 2>/dev/null
}
script() {  # script <run> <text>: writes the run's script, prints its path
  local f="$out/$1.autoplay.txt"; printf '%s\n' "$2" > "$f"; echo "$f"
}

HIDDEN_PAD="eatlead_cursor: controller used, pointer hidden$"
HIDDEN_KEY="eatlead_cursor: keyboard used, pointer hidden"
SHOWN="eatlead_cursor: mouse used, pointer shown$"
TITLE='wait_for eatlead: loading maps.ce314ea5f3f1f99e\.map 180
wait_for FullscreenUI.Show\( DG_Splash 60
wait 3'

for run in ${*:-F C D S G}; do case $run in
  F) f=$(script F "$TITLE
marker mouse first
wait 3
marker pad
press START
wait_for $HIDDEN_PAD 10
wait 1
marker bump
wait 3
marker mouse
wait_for $SHOWN 10
wait 1
marker key
wait_for $HIDDEN_KEY 10
wait 1
marker mouse again
wait_for $SHOWN 10
wait 1
marker end
quit")
     ( await F "MARKER mouse first" 300 && focus F && move
       await F "MARKER bump" 60 && bump
       await F "MARKER mouse$" 60 && move
       await F "MARKER key" 60 && xd key Down
       await F "MARKER mouse again" 60 && move ) > "$out/F.driver.txt" 2>&1 &
     driver=$!
     boot F 360 "$f"; wait $driver
     check "the script ran without failures" F has "autoplay: finished, 0 failure\(s\)"
     window_lacks "before any input the pointer shows: moving the mouse changes nothing" F "MARKER mouse first" "MARKER pad" "eatlead_cursor:"
     window_has "the controller hides it (SDL: hidden)" F "MARKER pad" "MARKER bump" "$HIDDEN_PAD"
     window_lacks "a desk bump of two pixels doesn't show it" F "MARKER bump" "MARKER mouse$" "eatlead_cursor:"
     window_has "moving the mouse shows it (SDL: shown)" F "MARKER mouse$" "MARKER key" "$SHOWN"
     window_has "a key hides it" F "MARKER key" "MARKER mouse again" "$HIDDEN_KEY"
     window_has "and the mouse shows it again" F "MARKER mouse again" "MARKER end" "$SHOWN"
     check "it never had to be hidden again behind the SDK's back" F lacks "hidden again" ;;
  C) f=$(script C "$TITLE
marker mouse first
wait 3
marker pad
press START
wait_for $HIDDEN_PAD 10
wait 1
marker click
wait_for $SHOWN 10
wait 1
marker pad again
press START
wait_for $HIDDEN_PAD 10
wait 1
marker wheel
wait_for $SHOWN 10
wait 1
marker end
quit")
     ( await C "MARKER mouse first" 300 && focus C && move
       await C "MARKER click" 60 && xd click 1
       await C "MARKER wheel" 60 && xd click 5 ) > "$out/C.driver.txt" 2>&1 &
     driver=$!
     boot C 360 "$f"; wait $driver
     check "the script ran without failures" C has "autoplay: finished, 0 failure\(s\)"
     window_has "a click shows it" C "MARKER click" "MARKER pad again" "$SHOWN"
     window_has "the wheel shows it" C "MARKER wheel" "MARKER end" "$SHOWN" ;;
  # A trigger left down: a pad that reads "in use" at rest (a drifting stick, a stuck trigger).
  D) f=$(script D "$TITLE
marker mouse first
wait 3
marker trigger
hold RT
wait_for $HIDDEN_PAD 10
wait 1
marker mouse
wait_for $SHOWN 10
wait 3
marker let go
release RT
wait_for $HIDDEN_PAD 10
wait 1
marker end
quit")
     ( await D "MARKER mouse first" 300 && focus D && move
       await D "MARKER mouse$" 60 && move ) > "$out/D.driver.txt" 2>&1 &
     driver=$!
     boot D 360 "$f"; wait $driver
     check "the script ran without failures" D has "autoplay: finished, 0 failure\(s\)"
     window_has "pulling the trigger hides it" D "MARKER trigger" "MARKER mouse$" "$HIDDEN_PAD"
     window_has "the mouse shows it with the trigger still down" D "MARKER mouse$" "MARKER let go" "$SHOWN"
     window_lacks "the trigger held still doesn't hide it again" D "MARKER mouse$" "MARKER let go" "$HIDDEN_PAD"
     window_has "letting go is a change: hidden" D "MARKER let go" "MARKER end" "$HIDDEN_PAD" ;;
  S) f=$(script S "$TITLE
wait_for settings_menu: opened 60
wait 2
marker mouse first
wait 3
marker pad
press DOWN
wait_for $HIDDEN_PAD 10
wait 1
marker mouse
wait_for $SHOWN 10
wait 1
marker pad again
press DOWN
wait_for $HIDDEN_PAD 10
wait 1
marker end
quit")
     ( await S "MARKER mouse first" 300 && focus S && move
       await S "MARKER mouse$" 60 && move ) > "$out/S.driver.txt" 2>&1 &
     driver=$!
     boot S 360 "$f" --eatlead_settings_menu.debug_open_after_s=5; wait $driver
     check "the script ran without failures" S has "autoplay: finished, 0 failure\(s\)"
     check "PC Settings is open" S has "settings_menu: opened"
     window_has "the pad hides the pointer over PC Settings" S "MARKER pad" "MARKER mouse$" "$HIDDEN_PAD"
     window_has "the mouse shows it over the menu" S "MARKER mouse$" "MARKER pad again" "$SHOWN"
     window_has "the pad hides it again" S "MARKER pad again" "MARKER end" "$HIDDEN_PAD" ;;
  # fov.txt's way into gameplay: new game, Intro skipped, the cutscene skipped from the pause menu,
  # both tutorial popups closed.
  G) f=$(script G 'wait_for eatlead: loading maps.ce314ea5f3f1f99e\.map 180
wait 4
press START
wait 4
press A
wait 5
press A
wait 5
press A
wait_for eatlead: loading maps.3e7adf58b645e78e\.map 60
wait_for eatlead: playing movie Intro 120
wait 2
press A
wait_for eatlead: movie Intro returned 30
wait_for skippable_gate [1-9] 120
wait 2
press START
wait_for game_state: paused 15
wait 4
press Y
wait_for cutscenes: skipping cinematic 15
wait_for game_state: paused 60
wait 5
press A
wait 5
press A
wait_for game_state: unpaused 30
wait_for game_state: paused 60
wait 1
press X
wait 5
press A
wait_for game_state: unpaused 30
wait 3
marker gameplay on the pad
wait 2
marker mouse
wait_for eatlead_kbm: keyboard\+mouse \(pointer locked\) 15
wait 2
marker mouse look
wait 3
marker key in mouse look
wait_for eatlead_cursor: keyboard used, pointer hidden \(mouse look\) 10
wait 1
marker mouse in mouse look
wait_for eatlead_cursor: mouse used, pointer 10
wait 2
marker escape
wait_for game_state: paused 15
wait 3
marker end
quit')
     ( await G "MARKER mouse$" 600 && focus G && move
       await G "MARKER mouse look" 60 && move && sleep 0.5 && move
       await G "MARKER key in mouse look" 60 && xd key Scroll_Lock  # bound to nothing
       await G "MARKER mouse in mouse look" 60 && move
       await G "MARKER escape" 60 && xd key Escape ) > "$out/G.driver.txt" 2>&1 &
     driver=$!
     boot G 600 "$f"; wait $driver
     check "the script ran without failures" G has "autoplay: finished, 0 failure\(s\)"
     l=$(game_lines "$out/G/all.log" | awk '/MARKER mouse$/ { exit } /eatlead_cursor:/ { last = $0 } END { print last }')
     if echo "$l" | grep -qE "$HIDDEN_PAD"; then pass G "in gameplay on the pad the pointer is hidden"
     else fail G "in gameplay on the pad the pointer is hidden (last: ${l:-none})"; fi
     # Shown, or hidden by mouse look when the keyboard and mouse took over first (a race either way).
     window_has "the mouse shows it (or mouse look took it first)" G "MARKER mouse$" "MARKER mouse look" "eatlead_cursor: mouse used, pointer (shown$|hidden [(]mouse look[)])"
     window_lacks "mouse look: the mouse never shows it" G "MARKER mouse look" "MARKER escape" "mouse used, pointer shown"
     window_has "a key in mouse look: hidden" G "MARKER key in mouse look" "MARKER mouse in mouse look" "$HIDDEN_KEY \(mouse look\)"
     window_has "the mouse in mouse look: the rule shows it, SDL keeps it hidden" G "MARKER mouse in mouse look" "MARKER escape" "eatlead_cursor: mouse used, pointer hidden \(mouse look\)"
     window_has "Escape (a key) in mouse look: hidden" G "MARKER escape" "MARKER end" "$HIDDEN_KEY \(mouse look\)"
     window_has "the pause frees the pointer" G "MARKER escape" "MARKER end" "eatlead_kbm: .*\(pointer free\)"
     window_has "the SDK showed it and it is hidden again" G "eatlead_kbm: .*[(]pointer free[)]" "MARKER end" "eatlead_cursor: pointer shown meanwhile, hidden again \(keyboard used last\)" ;;
  *) echo "unknown run $run"; fails=$((fails + 1)) ;;
esac; done
echo "$fails failure(s)"
exit $fails

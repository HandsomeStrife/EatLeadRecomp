#!/bin/bash
# Headless checks for the keyboard and mouse button prompts (notes/kbm.md 7) and Enter on the title
# screen, driven by tests/autoplay/prompts*.txt. Needs the Linux Release build and the disc (see
# port/tests/README.md). Usage: prompts_suite.sh [K R O P E M X]. Exit code = failures.
set -u
here=$(cd "$(dirname "$0")" && pwd)
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}
script=$here/../autoplay/prompts.txt
fails=0
pass() { echo "PASS $1: $2"; }
fail() { echo "FAIL $1: $2"; fails=$((fails + 1)); }
check() {  # check <desc> <run> <has|lacks> <extended regex>
  local n; n=$(grep -cE "$4" "$out/$2/all.log")
  if { [ "$3" = has ] && [ "$n" -gt 0 ]; } || { [ "$3" = lacks ] && [ "$n" -eq 0 ]; }; then
    pass "$2" "$1"; else fail "$2" "$1 (matches=$n)"; fi
}
count() {  # count <desc> <run> <n> <extended regex>
  local n; n=$(grep -cE "$4" "$out/$2/all.log")
  if [ "$n" -eq "$3" ]; then pass "$2" "$1"; else fail "$2" "$1 (matches=$n, want $3)"; fi
}
before() {  # before <desc> <run> <regex A> <regex B>: A's first line comes before B's
  local a b; a=$(grep -nE "$3" "$out/$2/all.log" | head -1 | cut -d: -f1)
  b=$(grep -nE "$4" "$out/$2/all.log" | head -1 | cut -d: -f1)
  if [ -n "$a" ] && [ -n "$b" ] && [ "$a" -lt "$b" ]; then pass "$2" "$1"
  else fail "$2" "$1 (lines ${a:-none} and ${b:-none})"; fi
}
since() {  # since <run> <marker regex> <regex>: the lines matching regex after the marker's first line
  awk -v m="$2" -v r="$3" 'seen && $0 ~ r { print } !seen && $0 ~ m { seen = 1 }' "$out/$1/all.log"
}
count_since() {  # count_since <desc> <run> <n> <marker regex> <regex>
  local n; n=$(since "$2" "$4" "$5" | wc -l)
  if [ "$n" -eq "$3" ]; then pass "$2" "$1"; else fail "$2" "$1 (matches=$n, want $3)"; fi
}
has_since() {  # has_since <desc> <run> <marker regex> <regex>: at least one line after the marker
  local n; n=$(since "$2" "$3" "$4" | wc -l)
  if [ "$n" -gt 0 ]; then pass "$2" "$1"; else fail "$2" "$1 (none after the marker)"; fi
}
last_before() {  # last_before <desc> <run> <marker regex> <regex> <expected regex>: of the lines
  # matching regex before the marker, the last one matches expected
  local l; l=$(awk -v m="$3" -v r="$4" '$0 ~ m { exit } $0 ~ r { last = $0 } END { print last }' "$out/$2/all.log")
  if [ -n "$l" ] && echo "$l" | grep -qE "$5"; then pass "$2" "$1"; else fail "$2" "$1 (last: ${l:-none})"; fi
}
window() {  # window <run> <from regex> <to regex>: the lines between the first match of from and the next of to
  awk -v a="$2" -v b="$3" 's && $0 ~ b { exit } s { print } !s && $0 ~ a { s = 1 }' "$out/$1/all.log"
}
png_size() { python3 -c "import struct,sys; d=open(sys.argv[1],'rb').read(24); print(*struct.unpack('>II', d[16:24]))" "$1" 2>/dev/null; }
LOG="--eatlead_kbm.debug_log=true --eatlead_debug.log_game_state=true --eatlead_resume.debug_log=true"
KBM_SHEET="eatlead_glyphs: fetch constant at [0-9A-F]+ now shows the keyboard and mouse sheet"
ANY_SHEET="eatlead_glyphs: fetch constant at [0-9A-F]+ now shows"
TITLE="MARKER title, no input yet"
TITLE_START="eatlead_kbm: title screen: the A keys press START"
for run in ${*:-K R O P E M X}; do case $run in
  # Default bindings, no controller (headless has none).
  K) "$here/run_game.sh" K 240 $LOG "--eatlead.autoplay=$script" "--eatlead_kbm.debug_dump_prompts=$out/K-dump"
     check "the script ran without failures" K has "autoplay: finished, 0 failure\(s\)"
     check "the game's sheet is found through the asset table" K has "eatlead_glyphs: button sheet at [0-9A-F]+, fetch constant at"
     count "the port's 512x512 sheet is allocated once" K 1 "keyboard and mouse sheet \(512x512\) at [0-9A-F]+"
     check "drawn from the bindings" K has "drawing the keyboard and mouse sheet: A=SPACE X=F B=E Y=Q BACK=BKSP START=ESC LS=WASD RS=mousemove LB=SHIFT"
     check "no controller is seen" K has "eatlead_kbm: no controller connected"
     check "and the game never thinks one is" K lacks "eatlead_kbm: a controller is connected"
     # With keys from the start, the sheet the game loads at boot is swapped too, and the front end
     # reloads it ("no longer holds the sheet", then found again): before the title, timing dependent.
     last_before "the prompts show keys on the title before any input" K "$TITLE" "$ANY_SHEET" "keyboard and mouse sheet"
     count "Enter on the title presses START, once" K 1 "$TITLE_START"
     before "and the title takes it" K "$TITLE" "game_state: unpaused"
     count_since "from the title on: pad, keyboard, pad, key at once: the fetch constant switches to ours twice" K 2 "$TITLE" "$KBM_SHEET"
     count "and back to the game's twice" K 2 "eatlead_glyphs: fetch constant at [0-9A-F]+ now shows the game's sheet"
     before "Enter on the main menu takes the first item (A)" K "MARKER enter on the main menu" "Show\( DG_MemCardWait"
     count_since "from the title on it never finds the fetch constant holding something else" K 0 "$TITLE" "no longer holds the sheet"
     check "it can always write" K lacks "cannot write"
     f=$(ls "$out"/K-dump/prompts-*.png 2>/dev/null | head -1)
     if [ -n "$f" ] && [ "$(png_size "$f")" = "512 512" ]; then pass K "the sheet as the GPU gets it is 512x512 ($f)"
     else fail K "the sheet as the GPU gets it is 512x512 (${f:-no dump})"; fi ;;
  # Rebound: A on G (and Enter, for the title), the walk-forward key on I. The sheet follows.
  R) "$here/run_game.sh" R 240 $LOG "--eatlead.autoplay=$script" "--eatlead_kbm.debug_dump_prompts=$out/R-dump" \
       --eatlead_keys.a=G,Return --eatlead_keys.move_forward=I
     check "the script ran without failures" R has "autoplay: finished, 0 failure\(s\)"
     check "the sheet shows the rebound keys" R has "drawing the keyboard and mouse sheet: A=G .* LS=IASD"
     a=$(ls "$out"/R-dump/prompts-*.png 2>/dev/null | head -1); b=$(ls "$out"/K-dump/prompts-*.png 2>/dev/null | head -1)
     if [ -n "$a" ] && [ -n "$b" ] && ! cmp -s "$a" "$b"; then pass R "the rebound sheet differs from the default one"
     else fail R "the rebound sheet differs from the default one (dumps: ${a:-none} ${b:-none})"; fi ;;
  # Prompts setting off: keys still work, the fetch constant is never touched.
  O) "$here/run_game.sh" O 240 $LOG "--eatlead.autoplay=$script" --eatlead_kbm.prompt_icons=false
     check "the fetch constant is never changed" O lacks "eatlead_glyphs: fetch constant at [0-9A-F]+ now shows"
     check "nothing is allocated" O lacks "keyboard and mouse sheet \(512x512\)" ;;
  # A controller connected (faked): the prompts stay on the game's sheet until a key, as before.
  P) "$here/run_game.sh" P 180 $LOG "--eatlead.autoplay=$here/../autoplay/prompts_pad.txt" --eatlead_kbm.debug_fake_pad=true
     check "the script ran without failures" P has "autoplay: finished, 0 failure\(s\)"
     check "the controller is seen" P has "eatlead_kbm: a controller is connected"
     check "and never lost" P lacks "eatlead_kbm: no controller connected"
     before "the prompts stay on the pad until the first key" P "$TITLE" "$KBM_SHEET"
     count "Enter on the title presses START with a controller too" P 1 "$TITLE_START" ;;
  # Enter moved off A (to X), A left on Space: Enter keeps the player's binding on the title.
  E) "$here/run_game.sh" E 180 $LOG "--eatlead.autoplay=$here/../autoplay/prompts_enter_rebound.txt" \
       --eatlead_keys.a=Space --eatlead_keys.x=Return
     check "the script ran without failures" E has "autoplay: finished, 0 failure\(s\)"
     before "Enter (now X) does not leave the title" E "MARKER space on the title" "game_state: unpaused"
     before "Space (A) does" E "MARKER space on the title" "$TITLE_START" ;;
  # Enter on the pause menu, paused like the title: A, not START (review T1). Through level 1's
  # opening cutscene, so it takes about 30 s longer than the others.
  M) "$here/run_game.sh" M 300 $LOG "--eatlead.autoplay=$here/../autoplay/prompts_pause.txt"
     check "the script ran without failures" M has "autoplay: finished, 0 failure\(s\)"
     has_since "the pause menu is up (paused)" M "MARKER pause menu" "game_state: paused$"
     count_since "Enter on the pause menu does not press START" M 0 "MARKER enter on the pause menu" "$TITLE_START"
     has_since "Enter on the pause menu takes its first item (A)" M "MARKER enter on the pause menu" "Show[(] DG_Options"
     count_since "and the pause menu stays (no unpause from START)" M 0 "MARKER enter on the pause menu" "game_state: unpaused" ;;
  # Escape (START's key) on the keyboard: START on the title, back (B) on the front end's Options,
  # START again in level 1, where it pauses the opening cutscene and Q skips it.
  X) "$here/run_game.sh" X 300 $LOG "--eatlead.autoplay=$here/../autoplay/prompts_back.txt"
     FRONT_BACK="eatlead_kbm: front end: the START keys press B"
     check "the script ran without failures" X has "autoplay: finished, 0 failure\(s\)"
     has_since "Escape on the title opens the main menu" X "MARKER escape on the title" "CurrentUI.Show[(] DG_MainMenu"
     n=$(window X "MARKER escape on the title" "MARKER escape on options" | grep -cE "$FRONT_BACK")
     if [ "$n" -eq 0 ]; then pass X "and is not turned into B there"; else fail X "and is not turned into B there ($n)"; fi
     n=$(window X "MARKER escape on options" "MARKER back on the main menu" | grep -cE "$FRONT_BACK")
     if [ "$n" -eq 1 ]; then pass X "Escape on Options presses B, once"; else fail X "Escape on Options presses B, once ($n)"; fi
     n=$(window X "MARKER escape on options" "MARKER back on the main menu" | grep -cE "eatlead_resume: hide '")
     # (a real hide line, not autoplay's echo of its own wait_for)
     if [ "$n" -gt 0 ]; then pass X "and Options closes"; else fail X "and Options closes (no hide)"; fi
     has_since "back on the main menu: New Game opens the difficulty" X "MARKER new game" "Show[(] DG_Difficulty"
     count_since "in the level Escape is never B" X 0 "loading maps.3e7adf58b645e78e" "$FRONT_BACK"
     has_since "Escape pauses the level's cutscene" X "MARKER escape in the level" "game_state: paused$"
     has_since "and Q skips it" X "MARKER q in the pause menu" "skipping cinematic [0-9A-F]+ [0-9A-F]+ [(]Y[)]" ;;
  *) echo "unknown run $run"; fails=$((fails + 1)) ;;
esac; done
echo "$fails failure(s)"
exit $fails

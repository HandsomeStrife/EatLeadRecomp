#!/bin/bash
# Headless checks for the keyboard and mouse button prompts (notes/kbm.md 7), driven by
# tests/autoplay/prompts.txt. Needs the Linux Release build and the disc (see port/tests/README.md).
# Usage: prompts_suite.sh [K R O]. Exit code = failures.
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
png_size() { python3 -c "import struct,sys; d=open(sys.argv[1],'rb').read(24); print(*struct.unpack('>II', d[16:24]))" "$1" 2>/dev/null; }
LOG="--eatlead_kbm.debug_log=true --eatlead_debug.log_game_state=true"
for run in ${*:-K R O}; do case $run in
  # Default bindings.
  K) "$here/run_game.sh" K 240 $LOG "--eatlead.autoplay=$script" "--eatlead_kbm.debug_dump_prompts=$out/K-dump"
     check "the script ran without failures" K has "autoplay: finished, 0 failure\(s\)"
     check "the game's sheet is found through the asset table" K has "eatlead_glyphs: button sheet at [0-9A-F]+, fetch constant at"
     count "the port's 512x512 sheet is allocated once" K 1 "keyboard and mouse sheet \(512x512\) at A[0-9A-F]+"
     check "drawn from the bindings" K has "drawing the keyboard and mouse sheet: A=SPACE X=F B=E Y=Q BACK=BKSP START=ESC LS=WASD RS=mousemove LB=SHIFT"
     count "keyboard, pad, keyboard, pad, key at once: the fetch constant switches to ours three times" K 3 "eatlead_glyphs: fetch constant at [0-9A-F]+ now shows the keyboard and mouse sheet"
     count "and back to the game's twice" K 2 "eatlead_glyphs: fetch constant at [0-9A-F]+ now shows the game's sheet"
     check "it never finds the fetch constant holding something else" K lacks "no longer holds the sheet|cannot write"
     f=$(ls "$out"/K-dump/prompts-*.png 2>/dev/null | head -1)
     if [ -n "$f" ] && [ "$(png_size "$f")" = "512 512" ]; then pass K "the sheet as the GPU gets it is 512x512 ($f)"
     else fail K "the sheet as the GPU gets it is 512x512 (${f:-no dump})"; fi ;;
  # Rebound: A on G, the walk-forward key on I. The sheet follows.
  R) "$here/run_game.sh" R 240 $LOG "--eatlead.autoplay=$script" "--eatlead_kbm.debug_dump_prompts=$out/R-dump" \
       --eatlead_keys.a=G --eatlead_keys.move_forward=I
     check "the script ran without failures" R has "autoplay: finished, 0 failure\(s\)"
     check "the sheet shows the rebound keys" R has "drawing the keyboard and mouse sheet: A=G .* LS=IASD"
     a=$(ls "$out"/R-dump/prompts-*.png 2>/dev/null | head -1); b=$(ls "$out"/K-dump/prompts-*.png 2>/dev/null | head -1)
     if [ -n "$a" ] && [ -n "$b" ] && ! cmp -s "$a" "$b"; then pass R "the rebound sheet differs from the default one"
     else fail R "the rebound sheet differs from the default one (dumps: ${a:-none} ${b:-none})"; fi ;;
  # Prompts setting off: keys still work, the fetch constant is never touched.
  O) "$here/run_game.sh" O 240 $LOG "--eatlead.autoplay=$script" --eatlead_kbm.prompt_icons=false
     check "the fetch constant is never changed" O lacks "eatlead_glyphs: fetch constant at [0-9A-F]+ now shows"
     check "nothing is allocated" O lacks "keyboard and mouse sheet \(512x512\)" ;;
  *) echo "unknown run $run"; fails=$((fails + 1)) ;;
esac; done
echo "$fails failure(s)"
exit $fails

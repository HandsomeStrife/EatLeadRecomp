#!/bin/bash
# Headless checks for save slots (notes/save-slots.md): the launcher settles the slot before the
# title, in a player's real folder layout (XDG_CONFIG_HOME, no --app.user_root), restarts into a
# slot picked in the save picker (answered by --save_slots.debug_pick), and resume follows the slot.
# Needs the Linux Release build, the disc and Xvfb (port/tests/README.md), and EATLEAD_RESUME_SEED: a
# user folder with a level 1 save, standing in for the player's existing save (as resume_suite.sh).
# The runs build on each other in one player folder: K N B, then D and L on their own.
# Usage: slots_suite.sh [K N B D L]. Exit code = failures.
set -u
here=$(cd "$(dirname "$0")" && pwd)
port=$(cd "$here/../.." && pwd)
game_root=${EATLEAD_GAME_ROOT:-$port/../game/disc}
exe_dir=${EATLEAD_EXE_DIR:-$port/out/build/linux-amd64/Release}
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}/slots
scripts=$here/../autoplay
seed=${EATLEAD_RESUME_SEED:-}
home=$out/home  # XDG_CONFIG_HOME/XDG_CACHE_HOME parent: one player's folders, kept across runs
cfg=$home/config/EatLeadRecomp
save_rel="B13EBABEBABEBABE/445007EB/00000001/Eat Lead/Profile1/Save1.sav"
fails=0
pass() { echo "PASS $1: $2"; }
fail() { echo "FAIL $1: $2"; fails=$((fails + 1)); }
check() {  # check <desc> <run> <has|lacks> <extended regex>
  local n; n=$(grep -cE "$4" "$out/$2/all.log")
  if { [ "$3" = has ] && [ "$n" -gt 0 ]; } || { [ "$3" = lacks ] && [ "$n" -eq 0 ]; }; then
    pass "$2" "$1"; else fail "$2" "$1 (matches=$n)"; fi
}
ok() {  # ok <run> <desc> <command...>
  local run=$1 desc=$2; shift 2
  if "$@"; then pass "$run" "$desc"; else fail "$run" "$desc"; fi
}
sum() { sha256sum "$1" 2>/dev/null | cut -d' ' -f1; }
map_id() { xxd -p -s 8 -l 8 "$1" 2>/dev/null; }

if [ -z "$seed" ] || [ ! -f "$seed/$save_rel" ]; then
  echo "EATLEAD_RESUME_SEED must name a user folder with $save_rel"; exit 1
fi
# A display of our own: the program restarts itself, and xvfb-run's server would go with the first copy.
display=$((100 + RANDOM % 400))
Xvfb ":$display" -screen 0 1280x720x24 >/dev/null 2>&1 &
xvfb=$!
trap 'kill $xvfb 2>/dev/null' EXIT
sleep 2

# boot <run> <seconds> [args]: the game with the player's folders, and any copy it restarts itself
# into (same arguments, so the same log folder), until both are done or the time is up.
boot() {
  local run=$1 secs=$2; shift 2
  local dir=$out/$run
  rm -rf "$dir"; mkdir -p "$dir"
  (cd "$exe_dir" && DISPLAY=":$display" XDG_CONFIG_HOME="$home/config" XDG_CACHE_HOME="$home/cache" \
     SDL_AUDIODRIVER=dummy timeout -s INT -k 30 "$secs" ./eatlead --title.game_root="$game_root" \
     --gpu.driver=null --kernel.headless=true --app.log_root="$dir/logs" "$@" > "$dir/stdout.txt" 2>&1
   echo $? > "$dir/exit_code")
  local until=$((SECONDS + secs))
  while pgrep -f -- "--app.log_root=$dir/logs" > /dev/null && [ $SECONDS -lt $until ]; do sleep 2; done
  pkill -INT -f -- "--app.log_root=$dir/logs"; sleep 5; pkill -KILL -f -- "--app.log_root=$dir/logs"
  cat "$dir"/logs/*.log > "$dir/all.log" 2>/dev/null
}
ON="--eatlead.resume_on_launch=true --eatlead_resume.debug_log=true --eatlead_debug.log_game_state=true"
NEW_PROFILE="eatlead_resume: save op [0-9A-F]+ op 14 "   # the first item read New
LEVEL1="eatlead: loading maps.342be9db1b25fc10\.map"

for run in ${*:-K N B D L}; do case $run in
  # The player's existing save, from before slots: one slot, so no picker; slot 1 is user\ where it
  # always was; resume continues it; the launcher backs it up.
  K) rm -rf "$home"; mkdir -p "$cfg"; cp -a "$seed" "$cfg/user"
     boot K 200 $ON "--eatlead.autoplay=$scripts/resume_wait.txt"
     check "slot 1, the only one" K has "launcher: slots: slot 1 of 1$"
     check "no picker, no restart" K lacks "launcher: slots: (slot [0-9]+ chosen|restarting)"
     check "the game reads user\\ in place" K has "eatlead_resume: looking for a save in $cfg/user$"
     check "resume continues the existing save" K has "eatlead_resume: resumed"
     check "its level loads" K has "$LEVEL1"
     check "the save is backed up" K has "launcher: slots: playing slot 1 in .*: save backed up"
     ok K "backup 1 is the existing save, byte for byte" [ "$(sum "$cfg/user/save-backups/1/$save_rel")" = "$(sum "$seed/$save_rel")" ]
     ok K "the save is still in user\\ (never moved)" [ "$(map_id "$cfg/user/$save_rel")" = 342be9db1b25fc10 ]
     ok K "no other slot was made" [ ! -e "$cfg/user-slots" ] ;;
  # The player asks to switch and makes a new slot: an empty folder, the program restarts into it,
  # resume finds nothing, and the game's first item reads New (a new profile, save op 14).
  N) before=$(sum "$cfg/user/$save_rel")
     boot N 200 $ON --save_slots.choose_on_next_start=true --save_slots.debug_pick=new \
       "--eatlead.autoplay=$scripts/slots_menu.txt"
     check "the picker made slot 2, empty" N has "launcher: slots: slot 2 created \(empty\)"
     check "and restarted into it" N has "launcher: slots: restarting into slot 2"
     check "the new copy keeps slot 2 without asking" N has "launcher: slots: slot 2 of 2, kept from a restart$"
     check "resume looks in slot 2" N has "eatlead_resume: looking for a save in $cfg/user-slots/2$"
     check "and finds no save" N has "eatlead_resume: no save file"
     check "the first item reads New" N has "$NEW_PROFILE"
     check "no level loads" N lacks "$LEVEL1"
     ok N "slot 1's save untouched" [ "$(sum "$cfg/user/$save_rel")" = "$before" ]
     ok N "slot 2 is remembered as the last one" grep -q "^last = 2" "$cfg/slots.toml" ;;
  # Back to slot 1: the last slot is 2, the player picks 1, the program restarts into it, and the
  # game continues slot 1's save (resume's walk: the load prompt, then the level).
  B) before=$(find "$cfg/user-slots/2" -type f -not -path '*/save-backups/*' -exec sha256sum {} + | sort)
     boot B 200 $ON --save_slots.choose_on_next_start=true --save_slots.debug_pick=1 \
       "--eatlead.autoplay=$scripts/resume_wait.txt"
     check "the picker opened on slot 2" B has "launcher: slots: slot 2 of 2, the player asked to choose"
     check "slot 1 chosen, restarted into it" B has "launcher: slots: restarting into slot 1"
     check "the new copy plays slot 1" B has "launcher: slots: slot 1 of 2, kept from a restart$"
     check "resume looks in user\\" B has "eatlead_resume: looking for a save in $cfg/user$"
     check "Continue: the game's load prompt" B has "eatlead_resume: the load prompt is up"
     check "slot 1's level loads" B has "$LEVEL1"
     check "never a new profile" B lacks "$NEW_PROFILE"
     ok B "slot 2 untouched" [ "$(find "$cfg/user-slots/2" -type f -not -path '*/save-backups/*' -exec sha256sum {} + | sort)" = "$before" ] ;;
  # Dev mode: --app.user_root on the command line. No picker even when asked, nothing in the
  # player's folders changes, and resume reads the given folder.
  D) [ -d "$cfg" ] || { mkdir -p "$cfg/user-slots/2"; cp -a "$seed" "$cfg/user"; }
     state=$(cd "$cfg" && find . -path ./save-backups -prune -o -type f -print -o -type d -print | sort; sum slots.toml)
     rm -rf "$out/D-user"
     boot D 120 $ON --app.user_root="$out/D-user" --save_slots.choose_on_next_start=true \
       --save_slots.debug_pick=2 "--eatlead.autoplay=$scripts/resume_wait.txt"
     check "the command line's folder wins" D has "launcher: slots: the user folder is set outside the launcher"
     check "no picker, no restart" D lacks "launcher: slots: (slot [0-9]+ (chosen|of)|restarting)"
     check "resume reads the given folder" D has "eatlead_resume: looking for a save in $out/D-user$"
     ok D "the player's folders unchanged" [ "$(cd "$cfg" && find . -path ./save-backups -prune -o -type f -print -o -type d -print | sort; sum slots.toml)" = "$state" ] ;;
  # Two copies on one slot: the second finds it in use, the picker refuses to play it, nothing loads.
  # One slot only, so the lock is the only reason the second copy shows the picker at all.
  L) rm -rf "$home"; mkdir -p "$cfg"; cp -a "$seed" "$cfg/user"
     boot L1 150 &
     first=$!
     for _ in $(seq 60); do grep -qs "launcher: slots: playing slot 1" "$out/L1"/logs/*.log && break; sleep 2; done
     boot L 60 --save_slots.debug_pick=1
     check "the slot is in use" L has "launcher: slots: slot 1 of [0-9]+, in use by another copy"
     check "playing it is refused" L has "launcher: slots: debug pick 1 refused"
     check "the second copy never starts the game" L lacks "eatlead: loading maps"
     pkill -INT -f -- "--app.log_root=$out/L1/logs"; wait $first
     check "the first copy played on" L1 has "launcher: slots: playing slot 1" ;;
  *) echo "unknown run $run"; fails=$((fails + 1)) ;;
esac; done
echo "$fails failure(s)"
exit $fails

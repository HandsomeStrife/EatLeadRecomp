#!/bin/bash
# Headless checks for running under Recomp Launcher (notes/recomp-launcher.md): RECOMPLAUNCHER=1 turns
# our updater off, RECOMPLAUNCHER_DATA holds all the writable data, a bad RECOMPLAUNCHER_DATA is
# refused without writing anything, and without the variables nothing changes. Each run is an
# installed copy (install.toml, no --title.game_root), so the launcher's startup runs as a player's
# does, with a copy of the build as the program folder (the updater keeps its state beside the exe)
# and an update feed on disk that a check would read.
# Needs the Linux Release build, the disc and Xvfb (port/tests/README.md).
# Usage: recomp_launcher_suite.sh [N L B P R M F]. Exit code = failures.
#   N  no variables: our updater checks the feed, data in the usual (XDG) folders
#   L  RECOMPLAUNCHER=1 and RECOMPLAUNCHER_DATA (with portable.txt next to the exe, which it beats), a
#      pending update and a failed-boot rollback planted: no prompt, no check, .update untouched,
#      everything written under the data folder and nothing anywhere else
#   B  RECOMPLAUNCHER=1 alone (no recomplauncher.json): the usual folders, updater still off
#   P  the same with portable.txt beside the exe, as the release zip ships it (what the launcher
#      installs today): portable mode, everything in the program folder, updater off, no .update
#   R  RECOMPLAUNCHER_DATA relative: refused with exit 78 and a message, nothing written
#   M  RECOMPLAUNCHER_DATA missing: the same, and the folder isn't made
#   F  RECOMPLAUNCHER_DATA an existing file: the same
set -u
here=$(cd "$(dirname "$0")" && pwd)
port=$(cd "$here/../.." && pwd)
game_root=${EATLEAD_GAME_ROOT:-$port/../game/disc}
game_root=$(cd "$game_root" && pwd)
exe_dir=${EATLEAD_EXE_DIR:-$port/out/build/linux-amd64/Release}
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}/recomp-launcher
runs=${*:-N L B P R M F}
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
# Every file under a folder, with its checksum: the "before" and "after" of a run.
listing() { (cd "$1" 2>/dev/null && find . -type f -print0 | sort -z | xargs -0 -r sha256sum); }

rm -rf "$out"; mkdir -p "$out"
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

# A feed a check would read: not signed, so a check fails, but only after reading it.
feed=$out/feed
mkdir -p "$feed"
printf 'version = "99.0.0"\n' > "$feed/update.toml"
printf 'not a signature\n' > "$feed/update.toml.minisig"
script=$out/quit.txt
printf 'wait 25\nquit\n' > "$script"

# install_record <folder>: install.toml for the disc folder used where it is.
install_record() {
  mkdir -p "$1"
  printf '[install]\nversion = 1\nkind = "folder"\ngame_path = "%s"\nsource = "%s"\nmanifest_id = ""\n' \
    "$game_root" "$game_root" > "$1/install.toml"
}

# boot <run> <seconds> [env assignments...] -- [args]: a fresh program folder (a copy of the build)
# and a fresh home, then the game with that environment, until it quits or the time is up.
boot() {
  local run=$1 secs=$2; shift 2
  local envs=()
  while [ $# -gt 0 ] && [ "$1" != "--" ]; do envs+=("$1"); shift; done
  [ "${1:-}" = "--" ] && shift
  local dir=$out/$run
  (cd "$dir/program" && env -u RECOMPLAUNCHER -u RECOMPLAUNCHER_DATA DISPLAY=":$display" \
     XDG_CONFIG_HOME="$dir/home/config" XDG_CACHE_HOME="$dir/home/cache" SDL_AUDIODRIVER=dummy "${envs[@]}" \
     timeout -s INT -k 30 "$secs" ./eatlead --gpu.driver=null --kernel.headless=true \
     --updater.feed_url="file://$feed/" "--eatlead.autoplay=$script" "$@" > "$dir/stdout.txt" 2>&1
   echo $? > "$dir/exit_code")
  cat "$dir"/home/cache/EatLeadRecomp/logs/*.log "$dir"/program/recompdata/logs/*.log "$dir"/program/logs/*.log \
    > "$dir/all.log" 2>/dev/null
}
prepare() {  # prepare <run>: the program folder and an empty run folder
  local dir=$out/$1
  rm -rf "$dir"; mkdir -p "$dir"
  cp -a "$exe_dir" "$dir/program"
  rm -f "$dir/program/toml_binary_check.stamp"
}
STARTED="launcher: version "
TITLE="launcher: slots: playing slot 1 in "

for run in $runs; do
  dir=$out/$run
  case $run in
    N)
      prepare N
      install_record "$dir/home/config/EatLeadRecomp"
      boot N 90
      check "the launcher started" N has "$STARTED"
      check "the title started" N has "$TITLE"
      check "our updater ran at startup" N has "updater: version .*pending state"
      check "the background check read the feed" N has "updater: check (failed|done)"
      check "no Recomp Launcher line" N lacks "Recomp Launcher"
      ok N "the check was saved beside the exe" test -f "$dir/program/.update/check.toml"
      ok N "logs in the usual cache folder" compgen -G "$dir/home/cache/EatLeadRecomp/logs/*.log" > /dev/null
      # A short run on the front end saves nothing yet: the slot's folder is named in the log, its lock is made.
      check "the save slot in the usual config folder" N has "$TITLE$dir/home/config/EatLeadRecomp/user"
      ok N "the slot lock in the usual config folder" test -f "$dir/home/config/EatLeadRecomp/slot-locks/1.lock"
      ok N "exit code 0" test "$(cat "$dir/exit_code")" = 0
      sed -n 's/.*launcher: version \([^,]*\),.*/\1/p' "$dir/all.log" | head -1 > "$out/version"
      ;;
    L)
      prepare L
      version=$(cat "$out/version" 2>/dev/null)
      [ -n "$version" ] || { fail L "run N first (it reads the version)"; continue; }
      data=$dir/program/recompdata
      install_record "$data"
      touch "$dir/program/portable.txt"
      # The next boot of a version that failed twice would offer a rollback, and a cached check offers
      # an update: with our updater on, a dialog would hold the title.
      mkdir -p "$dir/program/.update/backup"
      printf 'state = "verifying"\nfrom = "0.0.1"\nto = "%s"\nboots = 2\nstep = [ { kind = "replace", path = "eatlead" } ]\n' \
        "$version" > "$dir/program/.update/journal.toml"
      cp "$dir/program/eatlead" "$dir/program/.update/backup/eatlead"
      printf 'checked_at = 1\navailable = true\nversion = "99.0.0"\nnotes = ""\n' > "$dir/program/.update/check.toml"
      listing "$dir/program" | grep -v ' ./recompdata/' > "$dir/program-before.txt"
      boot L 90 RECOMPLAUNCHER=1 "RECOMPLAUNCHER_DATA=$data"
      check "the launcher started" L has "$STARTED"
      check "the title started (no dialog held it)" L has "$TITLE"
      check "says it runs under the launcher with its data folder" L has \
        "started by Recomp Launcher: yes.*data folder holds"
      check "our updater is off" L has "updater: off, Recomp Launcher updates this copy"
      check "no pending-state check, rollback or offer" L lacks "updater: (version|rolled back|rollback failed)"
      check "no background check" L lacks "updater: check"
      check "the slot is in the data folder" L has "$TITLE$data/user"
      listing "$dir/program" | grep -v ' ./recompdata/' > "$dir/program-after.txt"
      ok L "nothing in the program folder changed (.update untouched)" cmp -s "$dir/program-before.txt" "$dir/program-after.txt"
      ok L "no usual folders made" test ! -e "$dir/home"
      ok L "logs in the data folder" compgen -G "$data/logs/*.log" > /dev/null
      ok L "the slot lock in the data folder" test -f "$data/slot-locks/1.lock"
      ok L "the cache in the data folder" test -d "$data/cache"
      ok L "exit code 0" test "$(cat "$dir/exit_code")" = 0
      ;;
    B)
      prepare B
      install_record "$dir/home/config/EatLeadRecomp"
      listing "$dir/program" > "$dir/program-before.txt"
      boot B 90 RECOMPLAUNCHER=1
      check "the title started" B has "$TITLE"
      check "no data folder: the usual ones" B has "started by Recomp Launcher: yes.*no data folder given"
      check "our updater is off" B has "updater: off"
      check "no background check" B lacks "updater: check"
      listing "$dir/program" > "$dir/program-after.txt"
      ok B "nothing in the program folder changed" cmp -s "$dir/program-before.txt" "$dir/program-after.txt"
      ok B "logs in the usual cache folder" compgen -G "$dir/home/cache/EatLeadRecomp/logs/*.log" > /dev/null
      check "the save slot in the usual config folder" B has "$TITLE$dir/home/config/EatLeadRecomp/user"
      ;;
    P)
      prepare P
      install_record "$dir/program"
      touch "$dir/program/portable.txt"
      boot P 90 RECOMPLAUNCHER=1
      check "the title started" P has "$TITLE$dir/program/user"
      check "our updater is off" P has "updater: off"
      check "no background check" P lacks "updater: check"
      ok P "no .update made" test ! -e "$dir/program/.update"
      ok P "no usual folders made" test ! -e "$dir/home"
      ok P "logs in the program folder" compgen -G "$dir/program/logs/*.log" > /dev/null
      ok P "exit code 0" test "$(cat "$dir/exit_code")" = 0
      ;;
    R | M | F)
      prepare $run
      case $run in
        R) value=recompdata; what="not a full path" ;;
        M) value=$dir/program/recompdata; what="doesn't exist" ;;
        F) value=$dir/program/eatlead; what="isn't a folder" ;;
      esac
      listing "$dir/program" > "$dir/program-before.txt"
      boot $run 60 RECOMPLAUNCHER=1 "RECOMPLAUNCHER_DATA=$value"
      ok $run "refused with exit code 78" test "$(cat "$dir/exit_code")" = 78
      ok $run "says why ($what)" grep -q "can't start: RECOMPLAUNCHER_DATA .*$what" "$dir/stdout.txt"
      listing "$dir/program" > "$dir/program-after.txt"
      ok $run "nothing written in the program folder" cmp -s "$dir/program-before.txt" "$dir/program-after.txt"
      ok $run "no usual folders made" test ! -e "$dir/home"
      ok $run "no data folder made" test ! -e "$dir/program/recompdata"
      ;;
    *) echo "unknown run $run"; fails=$((fails + 1)) ;;
  esac
done
echo "recomp_launcher_suite: $fails failure(s)"
exit $fails

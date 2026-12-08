#!/bin/bash
# Configures port/CMakeLists.txt against fake SDK prefixes that report different versions, and checks
# which ones the patched-SDK check accepts (cmake/EatleadSdkVersion.cmake). Needs CMake 3.25+ and a C++
# compiler, no SDK and no game data. CMake is taken from, in order: $CMAKE, <repo>/tools/cmake-venv/bin/cmake
# (skipped when EATLEAD_TEST_NO_VENV=1), cmake on PATH; the first one that is 3.25+ wins. With none, the test
# prints SKIP and exits 0. Exit code = failing cases.
set -u
here=$(cd "$(dirname "$0")" && pwd)
port=$here/..
repo=$(cd "$here/../.." && pwd)

cmake_ok() { # <cmake>: is it runnable and 3.25 or newer?
  "$1" --version 2>/dev/null | awk 'NR == 1 { split($3, v, "."); exit !(v[1] > 3 || (v[1] == 3 && v[2] >= 25)) }'
}
cmake=
candidates=()
[ -n "${CMAKE:-}" ] && candidates+=("$CMAKE")
[ -z "${EATLEAD_TEST_NO_VENV:-}" ] && [ -x "$repo/tools/cmake-venv/bin/cmake" ] && candidates+=("$repo/tools/cmake-venv/bin/cmake")
candidates+=(cmake)
for c in "${candidates[@]}"; do
  if cmake_ok "$c"; then cmake=$c; break; fi
done
if [ -z "$cmake" ]; then
  echo "SKIP: no CMake 3.25+ found (tried: ${candidates[*]}); set CMAKE=... or create tools/cmake-venv"
  exit 0
fi
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}/sdk-version
rm -rf "$out"; mkdir -p "$out"

base=$(sed -n 's/^set(EATLEAD_SDK_BASE_VERSION \(.*\))$/\1/p' "$port/cmake/EatleadSdkVersion.cmake")
need=$(sed -n 's/^set(EATLEAD_SDK_MIN_PATCHES \(.*\))$/\1/p' "$port/cmake/EatleadSdkVersion.cmake")
if [ -z "$base" ] || [ -z "$need" ]; then echo "FAIL: can't read the base version or patch count"; exit 1; fi
IFS=. read -r major minor patch <<<"$base"

fake_sdk() { # <dir> <version>: a package that reports <version> and stops the configure right after the check
  mkdir -p "$1/lib/cmake/rexglue"
  echo "set(PACKAGE_VERSION \"$2\")
set(PACKAGE_VERSION_COMPATIBLE TRUE)" >"$1/lib/cmake/rexglue/rexglueConfigVersion.cmake"
  echo 'function(rexglue_project)
  message(FATAL_ERROR "FAKE SDK REACHED")
endfunction()' >"$1/lib/cmake/rexglue/rexglueConfig.cmake"
}

fails=0
src=$port
check() { # <expect accept|refuse|warn> <version> [extra cmake args]
  local expect=$1 version=$2; shift 2
  local dir=$out/$(basename "$(cd "$src" && pwd)")-$version$*; dir=${dir// /_}
  fake_sdk "$dir/sdk" "$version"
  "$cmake" -S "$src" -B "$dir/build" -DEATLEAD_REXGLUE_PREFIX="$dir/sdk" "$@" >"$dir/log" 2>&1
  local got
  if grep -q "this port needs version" "$dir/log"; then
    if grep -q "FAKE SDK REACHED" "$dir/log" && grep -q "CMake Warning" "$dir/log"; then got=warn; else got=refuse; fi
  elif grep -q "FAKE SDK REACHED" "$dir/log"; then got=accept
  else got="no result (see $dir/log)"; fi
  if [ "$got" = "$expect" ]; then echo "ok   $version $* -> $got"
  else echo "FAIL $version $* -> $got, expected $expect"; fails=$((fails + 1)); fi
}

check accept "$base.$need"                     # the pinned SDK
check accept "$base.$((need + 1))"             # more patches than we need
check accept "$base.$need-dev.g65a50da1"       # a version with a suffix
check refuse "$base"                           # the plain release
check refuse "$base.0"
check refuse "$major.$minor.$((patch + 1))"    # a later plain release
check refuse "$major.$((minor + 1)).0"
check refuse "$((major + 1)).0.0"
check refuse "$major.$((minor + 1)).0.$need"   # our count on a different base means nothing
check refuse "$major.$minor.0.0"               # built from a copy without git
check refuse "garbage"
check warn "$base" -DEATLEAD_ALLOW_UNPATCHED_SDK=ON
check warn "$major.$((minor + 1)).0" -DEATLEAD_ALLOW_UNPATCHED_SDK=ON

# The patch count is compared, not just checked for being above 0: a copy of the port that needs
# two more patches than this one.
src=$out/needs-more
mkdir -p "$src/cmake"
cp "$port/CMakeLists.txt" "$src/"
sed "s/^set(EATLEAD_SDK_MIN_PATCHES .*)$/set(EATLEAD_SDK_MIN_PATCHES $((need + 2)))/" \
  "$port/cmake/EatleadSdkVersion.cmake" >"$src/cmake/EatleadSdkVersion.cmake"
check refuse "$base.$need"
check refuse "$base.$((need + 1))"
check accept "$base.$((need + 2))"
exit $fails

#!/bin/bash
# Builds and runs the unit tests and the *_test.sh scripts (no SDK build, no game data).
# Exit code = failing tests.
# A test that needs port sources besides headers lists them on a "// test-sources: a.cpp b.cpp"
# line; "// test-needs: imgui" adds the ImGui folder of the SDK checkout (for imstb_truetype.h),
# EATLEAD_IMGUI_DIR or third_party/rexglue-sdk/thirdparty/imgui.
set -u
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../src
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}/unit
mkdir -p "$out"
fails=0
for test in "$here"/*_test.cpp; do
  name=$(basename "$test" .cpp)
  sources=()
  for s in $(sed -n 's|^// test-sources: ||p' "$test"); do sources+=("$src/$s"); done
  includes=()
  if grep -q '^// test-needs: imgui' "$test"; then
    includes+=(-I "${EATLEAD_IMGUI_DIR:-$here/../../third_party/rexglue-sdk/thirdparty/imgui}")
  fi
  if ! ${CXX:-c++} -std=c++20 -O1 -Wall -Wextra -I "$src" "${includes[@]}" "$test" "${sources[@]}" -o "$out/$name"; then
    echo "BUILD FAILED: $name"; fails=$((fails + 1)); continue
  fi
  "$out/$name" || fails=$((fails + 1))
done
for test in "$here"/*_test.sh; do
  "$test" || { echo "FAILED: $(basename "$test")"; fails=$((fails + 1)); }
done
exit $fails

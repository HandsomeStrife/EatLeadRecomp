#!/bin/bash
# Builds and runs the header-only unit tests and the *_test.sh scripts (no SDK, no game data).
# Exit code = failing tests.
set -u
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../src
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}/unit
mkdir -p "$out"
fails=0
for test in "$here"/*_test.cpp; do
  name=$(basename "$test" .cpp)
  if ! ${CXX:-c++} -std=c++20 -Wall -Wextra -I "$src" "$test" -o "$out/$name"; then
    echo "BUILD FAILED: $name"; fails=$((fails + 1)); continue
  fi
  "$out/$name" || fails=$((fails + 1))
done
for test in "$here"/*_test.sh; do
  "$test" || { echo "FAILED: $(basename "$test")"; fails=$((fails + 1)); }
done
exit $fails

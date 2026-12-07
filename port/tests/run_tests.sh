#!/bin/sh
# Builds and runs the port's host-only tests (no SDK build, no game data needed).
#   port/tests/run_tests.sh [OUT_DIR]
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../src"
out=${1:-$(mktemp -d)}
cxx=${CXX:-c++}

$cxx -std=c++20 -O1 -Wall -Wextra -I "$src" "$here/autoplay_script_test.cpp" \
  "$src/eatlead_autoplay_script.cpp" -o "$out/autoplay_script_test"
"$out/autoplay_script_test"

$cxx -std=c++20 -O1 -Wall -Wextra -I "$src" "$here/frame_capture_test.cpp" \
  "$src/eatlead_frame_capture.cpp" -o "$out/frame_capture_test"
"$out/frame_capture_test" "$out/frame_capture_test.png"

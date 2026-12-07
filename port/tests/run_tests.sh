#!/bin/sh
# Builds and runs the port's host-only tests (no SDK build, no game data needed).
#   port/tests/run_tests.sh [OUT_DIR]
# Needs a C++20 compiler and the SDK checkout for imstb_truetype.h (REXSDK_DIR, default
# tools/rexglue-sdk next to the project).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src="$here/../src"
sdk=${REXSDK_DIR:-"$here/../../tools/rexglue-sdk"}
out=${1:-$(mktemp -d)}
cxx=${CXX:-c++}
font=""
for f in /usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf /usr/share/fonts/TTF/DejaVuSans-Bold.ttf; do
  [ -f "$f" ] && font=$f && break
done

$cxx -std=c++20 -O1 -Wall -Wextra -I "$src" "$here/kbm_logic_test.cpp" -o "$out/kbm_logic_test"
"$out/kbm_logic_test"

$cxx -std=c++20 -O2 -Wall -Wextra -I "$src" -I "$sdk/thirdparty/imgui" \
  "$here/glyph_sheet_test.cpp" "$src/eatlead_glyph_sheet.cpp" -o "$out/glyph_sheet_test"
if [ -n "$font" ]; then
  "$out/glyph_sheet_test" --font "$font"
else
  "$out/glyph_sheet_test"
fi

$cxx -std=c++20 -O1 -Wall -Wextra -I "$src" "$here/autoplay_script_test.cpp" \
  "$src/eatlead_autoplay_script.cpp" -o "$out/autoplay_script_test"
"$out/autoplay_script_test"

$cxx -std=c++20 -O1 -Wall -Wextra -I "$src" "$here/frame_capture_test.cpp" \
  "$src/eatlead_frame_capture.cpp" -o "$out/frame_capture_test"
"$out/frame_capture_test" "$out/frame_capture_test.png"

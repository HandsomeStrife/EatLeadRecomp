#!/bin/bash
# The disc icon's Windows code (core/shortcut_icon.cpp, core/window_icon.cpp) against Wine's shell
# link object and a real window: builds shortcut_icon_wine_test.cpp with MinGW and runs it under
# 64-bit Wine. Skips (exit 0) without x86_64-w64-mingw32-g++, wine or python3. Exit code = failures.
# Wine is not Windows: it proves the calls and the guard work end to end, not what Explorer shows.
# The window checks skip where Wine can't make a window (this project's server: no explorer).
set -u
here=$(cd "$(dirname "$0")" && pwd)
out=${EATLEAD_TEST_OUT:-${TMPDIR:-/tmp}/eatlead-tests}/shortcut-icon-wine
for tool in x86_64-w64-mingw32-g++ wine python3; do
  command -v "$tool" >/dev/null || { echo "SKIP: no $tool"; exit 0; }
done
rm -rf "$out"; mkdir -p "$out"
# A real 32x32 RGBA PNG (stored deflate), made up here.
python3 -I - "$out/test.png" <<'EOF'
import struct, sys, zlib
w = h = 32
rows = b"".join(b"\0" + b"".join(bytes((x * 8, y * 8, 128, 255)) for x in range(w)) for y in range(h))
def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
       chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
open(sys.argv[1], "wb").write(png)
EOF
core=$here/../core
# Windows 10 APIs (GetDpiForWindow): the Windows SDK defaults to them, MinGW does not. The SDK's
# rpcndr.h also does "#define small char", which MinGW does only for resources: emulate it, so a
# variable named small fails here as it does in the real Windows build (PR #40 review).
if ! x86_64-w64-mingw32-g++ -std=c++17 -O1 -Wall -Wextra -D_WIN32_WINNT=0x0A00 -Dsmall=char -I "$here/.." \
    "$here/shortcut_icon_wine_test.cpp" "$core/shortcut_icon.cpp" "$core/window_icon.cpp" \
    -o "$out/shortcut_icon_wine_test.exe" -static -lole32 -lshell32 -luuid -luser32 2>"$out/build.txt"; then
  cat "$out/build.txt"; echo "BUILD FAILED"; exit 1
fi
run=(); [ -z "${DISPLAY:-}" ] && command -v xvfb-run >/dev/null && run=(xvfb-run -a)
# No menu builder: Wine would make Linux desktop entries from the test's shortcuts.
WINEDEBUG=-all WINEDLLOVERRIDES=winemenubuilder.exe=d "${run[@]}" timeout -k 10 120 wine "$out/shortcut_icon_wine_test.exe" "$(winepath -w "$out/test.png" 2>/dev/null)" \
  2>"$out/wine.txt" | tr -d '\r'
code=${PIPESTATUS[0]}
rm -rf "$out"
exit "$code"

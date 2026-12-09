#!/bin/bash
# toml++ is header only, so every file that includes it must see the same configuration: one file
# built with exceptions next to files built with TOML_EXCEPTIONS 0 lets the linker mix inline code
# for two layouts. That corrupted warm.toml writes and aborted the game on every warm start
# (notes/bugs.md, I1). Three guards, and this tests each:
#   1. eatlead_toml.h (next to toml.hpp) is the only way in, and doesn't compile unless the build
#      defines TOML_EXCEPTIONS=0. Checked here: no port file includes toml.hpp any other way, no
#      source sets a TOML_ macro, no CMake file sets one other than TOML_EXCEPTIONS=0, and the header
#      really refuses the other modes.
#   2. toml_binary_check.sh reads the built binaries (run after every Linux build,
#      port/cmake/EatleadTomlCheck.cmake). Tested here on small programs it must refuse.
# Needs a C++ compiler (CXX, default c++), nm (NM, default nm), ldd and strip. Exit code = failures.
set -u
here=$(cd "$(dirname "$0")" && pwd)
port=$(cd "$here/.." && pwd)
toml_dir="$port/thirdparty/tomlplusplus"
cxx=${CXX:-c++}
fails=0
fail() { echo "FAIL: $1"; fails=$((fails + 1)); }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT

# The port's own sources and CMake files (not the build output, the generated code or toml++ itself).
sources() {
  find "$port" \( -path "$port/out" -o -path "$port/generated" \) -prune -o -type f \
       \( -name '*.c' -o -name '*.cc' -o -name '*.cpp' -o -name '*.cxx' -o -name '*.h' -o -name '*.hh' \
          -o -name '*.hpp' -o -name '*.hxx' -o -name '*.inl' -o -name '*.ipp' \) \
       ! -path "$toml_dir/toml.hpp" -print
}
cmake_files() {
  find "$port" \( -path "$port/out" -o -path "$port/generated" \) -prune -o -type f \
       \( -name CMakeLists.txt -o -name '*.cmake' \) -print
}

# 1a. toml.hpp (or toml++/...) is included only by eatlead_toml.h.
while IFS= read -r line; do
  fail "include toml++ through eatlead_toml.h, not directly: ${line#$port/}"
done < <(sources | grep -v "^$toml_dir/eatlead_toml.h$" | tr '\n' '\0' |
         xargs -0 grep -nE '^\s*#\s*include\s*[<"](([^>"]*/)?toml\.(hpp|h)|toml\+\+/[^>"]*)[>"]' 2>/dev/null)

# 1b. No source defines or undefines any toml++ configuration macro (T5: one file's
# TOML_ENABLE_FORMATTERS 0 is as much a second layout as another exception mode).
while IFS= read -r line; do
  fail "toml++ is configured by the build, not in a file: ${line#$port/}"
done < <(sources | tr '\n' '\0' | xargs -0 grep -nE '^\s*#\s*(define|undef)\s+TOML_' 2>/dev/null)

# 1c. The only toml++ setting a CMake file may name is TOML_EXCEPTIONS=0 (comments ignored).
while IFS= read -r file; do
  while IFS= read -r hit; do
    fail "${file#$port/}: the only toml++ setting allowed is TOML_EXCEPTIONS=0, found '$hit'"
  done < <(sed 's/#.*//' "$file" | grep -oE '(^|[^A-Za-z0-9_])TOML_[A-Z0-9_]+(=[^ )">;]*)?' | sed -E 's/^[^T]//' |
           grep -vx 'TOML_EXCEPTIONS=0')
done < <(cmake_files)

# 1d. The header compiles only with TOML_EXCEPTIONS=0.
echo '#include "eatlead_toml.h"' > "$tmp/use.cpp"
header() { "$cxx" -std=c++17 -fsyntax-only -I"$toml_dir" "$@" "$tmp/use.cpp" > "$tmp/header.txt" 2>&1; }
header -DTOML_EXCEPTIONS=0 || fail "eatlead_toml.h doesn't compile with TOML_EXCEPTIONS=0: $(head -3 "$tmp/header.txt")"
for mode in none 1 empty; do
  case $mode in none) flags=() ;; 1) flags=(-DTOML_EXCEPTIONS=1) ;; empty) flags=(-DTOML_EXCEPTIONS=) ;; esac
  if header "${flags[@]}"; then fail "eatlead_toml.h compiles without TOML_EXCEPTIONS=0 (TOML_EXCEPTIONS $mode)"
  elif ! grep -q 'TOML_EXCEPTIONS' "$tmp/header.txt"; then
    fail "eatlead_toml.h refuses TOML_EXCEPTIONS $mode, but not with its message: $(head -2 "$tmp/header.txt")"
  fi
done

# 2. toml_binary_check.sh refuses what it must, on small programs built both ways.
check="$here/toml_binary_check.sh"
cat > "$tmp/noex.cpp" <<'EOF'
#include "toml.hpp"
int use_noex() { auto parsed = toml::parse("a = 1"); return parsed ? 1 : 0; }
EOF
cat > "$tmp/ex.cpp" <<'EOF'
#include "toml.hpp"
int use_ex() { try { auto table = toml::parse("a = 1"); return 1; } catch (const toml::parse_error&) { return 0; } }
EOF
echo 'int use_noex(); int main() { return use_noex() - 1; }' > "$tmp/main_noex.cpp"
echo 'int use_noex(); int use_ex(); int main() { return use_noex() + use_ex() - 2; }' > "$tmp/main_mixed.cpp"
echo 'int main() { return 0; }' > "$tmp/main_none.cpp"
build() { "$cxx" -std=c++17 -O0 -I"$toml_dir" "$@" >> "$tmp/build.txt" 2>&1; }
if build -c -DTOML_EXCEPTIONS=0 -fPIC "$tmp/noex.cpp" -o "$tmp/noex.o" &&
   build -c -DTOML_EXCEPTIONS=1 "$tmp/ex.cpp" -o "$tmp/ex.o" &&
   build "$tmp/main_noex.cpp" "$tmp/noex.o" -o "$tmp/pure" &&
   build "$tmp/main_mixed.cpp" "$tmp/noex.o" "$tmp/ex.o" -o "$tmp/mixed" &&
   build "$tmp/main_none.cpp" -o "$tmp/none" &&
   build -shared "$tmp/noex.o" -o "$tmp/libexports.so" &&
   build "$tmp/main_noex.cpp" -L"$tmp" -lexports -Wl,-rpath,"$tmp" -o "$tmp/loads"; then
  strip -o "$tmp/stripped" "$tmp/pure"
  expect() {  # expect <pass|fail> <what> <args...>
    local want=$1 what=$2; shift 2
    if bash "$check" "$@" > "$tmp/check.txt" 2>&1; then got=pass; else got=fail; fi
    [ "$got" = "$want" ] || fail "toml_binary_check.sh should $want $what: $(head -2 "$tmp/check.txt")"
  }
  expect pass "a program built with TOML_EXCEPTIONS 0 only" --uses-toml "$tmp/pure"
  expect pass "a program without toml++" "$tmp/none"
  expect fail "a program mixing both modes" "$tmp/mixed"
  expect fail "a program mixing both modes, after a pure one" --uses-toml "$tmp/pure" "$tmp/mixed"
  expect fail "a stripped program (no symbols to check)" "$tmp/stripped"
  expect fail "a program said to use toml++ in which it finds none" --uses-toml "$tmp/none"
  expect fail "a program loading a library that exports toml++" "$tmp/loads"
  NM="$tmp/no-such-nm" expect fail "anything when NM names no program (it must use NM)" --uses-toml "$tmp/pure"
else
  fail "couldn't build the programs for toml_binary_check.sh: $(grep -m3 -i error "$tmp/build.txt")"
fi

if [ "$fails" -eq 0 ]; then echo "toml_config_test: all passed"; fi
exit $fails

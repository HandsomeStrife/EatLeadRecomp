#!/bin/bash
# toml++ is header only, so every file that includes it must see the same configuration: one file
# built with exceptions next to files built with TOML_EXCEPTIONS 0 lets the linker mix inline code
# for two layouts. That corrupted warm.toml writes and aborted the game on every warm start
# (notes/bugs.md, I1). Checks that each CMake target given the toml++ headers defines
# TOML_EXCEPTIONS=0, and that no source file defines it otherwise. Exit code = failures.
set -u
here=$(cd "$(dirname "$0")" && pwd)
port=$(cd "$here/.." && pwd)
fails=0
fail() { echo "FAIL: $1"; fails=$((fails + 1)); }

for cmake in "$port/CMakeLists.txt" "$port/launcher/CMakeLists.txt"; do
  # Targets whose include directories name tomlplusplus (the call may span lines).
  targets=$(tr '\n' ' ' < "$cmake" | grep -oE 'target_include_directories\( *[A-Za-z0-9_-]+[^)]*tomlplusplus' |
            sed -E 's/target_include_directories\( *([A-Za-z0-9_-]+).*/\1/' | sort -u)
  for target in $targets; do
    if ! tr '\n' ' ' < "$cmake" |
         grep -qE "target_compile_definitions\( *$target [^)]*TOML_EXCEPTIONS=0"; then
      fail "${cmake#$port/}: $target gets the toml++ headers but doesn't define TOML_EXCEPTIONS=0"
    fi
  done
  [ -n "$targets" ] || fail "${cmake#$port/}: no target found with the toml++ headers (has the layout changed?)"
done

# A file may repeat the shared value (#define TOML_EXCEPTIONS 0), never change it: any other define,
# an empty one or an #undef fails.
while IFS= read -r line; do
  fail "a source file sets another toml++ exception mode: $line"
done < <(grep -rnE '^\s*#\s*(define|undef)\s+TOML_EXCEPTIONS\b' "$port/src" "$port/launcher" \
           --include='*.cpp' --include='*.cc' --include='*.h' --include='*.hpp' 2>/dev/null |
         grep -vE ':\s*#\s*define\s+TOML_EXCEPTIONS\s+0\s*(//.*|/\*.*)?$')

if [ "$fails" -eq 0 ]; then echo "toml_config_test: all passed"; fi
exit $fails

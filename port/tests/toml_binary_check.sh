#!/bin/bash
# Checks built binaries for toml++'s exception mode, which toml++ 3.x puts in its ABI namespace:
# toml::vN::ex:: when built with exceptions, toml::vN::noex:: with TOML_EXCEPTIONS 0. toml++ is header
# only, so a binary holding both mixed inline code built for two layouts; that corrupted warm.toml
# writes and aborted the game (notes/bugs.md, I1). The port builds it with TOML_EXCEPTIONS=0 only.
# Fails when a binary:
#   - has any toml::vN::ex:: symbol
#   - has no symbol table to check (stripped), or, after --uses-toml, no toml::vN::noex:: symbol (a
#     binary known to use toml++ in which the check sees none can't vouch for anything)
#   - loads a shared library that exports toml++ symbols (the SDK builds its own copy with exceptions
#     and keeps it inside its libraries; exported, it could replace the port's inline code)
# Run after every build by port/cmake/EatleadTomlCheck.cmake (Linux); toml_config_test.sh tests it.
# NM names the nm to use (GNU or llvm-nm; the build passes CMake's CMAKE_NM), default nm.
# Usage: toml_binary_check.sh [--uses-toml] <binary> [[--uses-toml] <binary>]...  Exit code = failures.
set -u
nm=${NM:-nm}
fails=0
fail() { echo "toml_binary_check: FAIL: $1"; fails=$((fails + 1)); }
if ! command -v "$nm" > /dev/null; then
  echo "toml_binary_check: FAIL: no nm to read the symbols with ('$nm' not found; set NM to GNU nm or llvm-nm)"
  exit 1
fi
uses=0; count=0
for arg in "$@"; do
  if [ "$arg" = --uses-toml ]; then uses=1; continue; fi
  bin=$arg; expect=$uses; uses=0; count=$((count + 1))
  if ! syms=$("$nm" -C "$bin" 2>&1) || grep -q 'no symbols' <<< "$syms"; then
    fail "$bin: no symbol table to check ($(head -1 <<< "$syms"))"
    continue
  fi
  ex=$(grep -cE 'toml::v[0-9]+::ex::' <<< "$syms")
  noex=$(grep -cE 'toml::v[0-9]+::noex::' <<< "$syms")
  if [ "$ex" -gt 0 ]; then
    fail "$bin has $ex toml++ symbols built with exceptions (toml::vN::ex::) and $noex without: every file that includes toml++ must do it through eatlead_toml.h, with TOML_EXCEPTIONS=0 (notes/bugs.md, I1)"
  elif [ "$expect" = 1 ] && [ "$noex" -eq 0 ]; then
    fail "$bin uses toml++ but no toml::vN::noex:: symbol was found, so its mode can't be checked (did toml++ rename its ABI namespaces?)"
  fi
  while read -r lib; do
    n=$("$nm" -DC --defined-only "$lib" 2>/dev/null | grep -c 'toml::')
    if [ "$n" -gt 0 ]; then fail "$bin loads $lib, which exports $n toml++ symbols"; fi
  done < <(ldd "$bin" 2>/dev/null | awk '$2 == "=>" && $3 ~ /^\// { print $3 }')
done
if [ "$fails" -eq 0 ]; then echo "toml_binary_check: $count binaries, one toml++ mode (TOML_EXCEPTIONS 0)"; fi
exit $fails

#!/usr/bin/env bash
# Builds the pinned ReXGlue SDK submodule (third_party/rexglue-sdk) and installs it to
# third_party/rexglue-sdk/out/install/<preset>, the prefix port/CMakeLists.txt looks in.
#
# Usage: scripts/build-sdk.sh            (Release, preset linux-amd64)
# Environment: REXGLUE_PRESET (default linux-amd64), JOBS (default nproc), CC / CXX (default
# clang-20 / clang++-20), REXGLUE_GCC_INSTALL_DIR (libstdc++ location, if clang needs telling).
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
sdk=$root/third_party/rexglue-sdk
preset=${REXGLUE_PRESET:-linux-amd64}
jobs=${JOBS:-$(nproc)}

git -C "$root" submodule update --init --recursive third_party/rexglue-sdk

args=(-DCMAKE_C_COMPILER="${CC:-clang-20}" -DCMAKE_CXX_COMPILER="${CXX:-clang++-20}")
if [[ -n "${REXGLUE_GCC_INSTALL_DIR:-}" ]]; then
  args+=(-DREXGLUE_GCC_INSTALL_DIR="$REXGLUE_GCC_INSTALL_DIR")
fi
(cd "$sdk" && cmake --preset "$preset" "${args[@]}")
cmake --build "$sdk/out/build/$preset" --config Release --target install -j "$jobs"

# The SDK install registers its prefix in the CMake user package registry. The port never reads the
# registry, so remove the entry instead of leaving another SDK for unrelated builds to pick up.
prefix=$(realpath "$sdk/out/install/$preset")
for entry in "$HOME"/.cmake/packages/rexglue/*; do
  if [[ -f "$entry" && "$(realpath -m "$(cat "$entry")")" == "$prefix" ]]; then
    rm -f "$entry"
    echo "Removed the CMake package registry entry for $prefix"
  fi
done
echo "ReXGlue SDK $(git -C "$sdk" describe --tags --long) installed to $prefix"

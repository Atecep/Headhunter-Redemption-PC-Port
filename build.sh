#!/usr/bin/env bash
set -euo pipefail
title=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
build="$title/build/native"
portable=OFF
target=HeadhunterRedemption
if [[ ${1:-} == --portable ]]; then
    shift
    build="$title/build/portable"
    portable=ON
    target=HeadhunterRedemption_compiler
fi
cmake -S "$title" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
    -DXBE_LINUX_PORTABLE_EXPERIMENT="$portable" "$@"
cmake --build "$build" --target "$target"

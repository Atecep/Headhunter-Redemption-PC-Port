#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "$0")/../.." && pwd)
output=${1:?Usage: build_portable_jammy.sh /absolute/output [CMake options]}
shift

if [[ $(getconf GNU_LIBC_VERSION) != "glibc 2.35" || $(uname -m) != x86_64 ]]; then
    echo "Run this script inside the Jammy amd64 build image." >&2
    exit 1
fi
mkdir -p "$output"
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -S "$source_dir" -B "$output/build" "$@" \
    -DXBE_LINUX_PORTABLE_EXPERIMENT=ON -DXBE_SHADER_BACKEND=glslang \
    -DCMAKE_C_FLAGS=-march=x86-64-v2 -DCMAKE_CXX_FLAGS=-march=x86-64-v2 \
    -DBUILD_TESTING=ON
cmake --build "$output/build" --target HeadhunterRedemption_compiler hh_world_timing hh_display_input --parallel "${BUILD_JOBS:-6}"
ctest --test-dir "$output/build" --output-on-failure
python3 "$source_dir/tools/verify_public.py" "$output/build"
python3 "$source_dir/tools/linux/package_portable.py" "$output/build" "$output/HeadhunterRedemption-linux-x86_64.tar.xz" \
    --shader-notices /opt/shader-notices
probe=$(mktemp -d)
trap 'rm -rf -- "$probe"' EXIT
tar -xJf "$output/HeadhunterRedemption-linux-x86_64.tar.xz" -C "$probe" HeadhunterRedemption/compiler
python3 "$source_dir/tools/ci/check_bridge.py" "$probe/HeadhunterRedemption"

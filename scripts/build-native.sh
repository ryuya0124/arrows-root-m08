#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd "$(dirname "$0")/.." && pwd)"
ndk_dir="${ANDROID_NDK_HOME:-${HOME}/Library/Android/sdk/ndk/30.0.16248370}"
toolchain="${ndk_dir}/toolchains/llvm/prebuilt/darwin-x86_64/bin"
assets="${project_dir}/app/src/main/assets"
"${toolchain}/aarch64-linux-android30-clang" -static -O2 -o "${assets}/timer" "${project_dir}/native/timer.c"
"${toolchain}/aarch64-linux-android30-clang" -static -O2 -Wall -Wextra -o "${assets}/m08_ko_patch" "${project_dir}/native/m08_ko_patch.c"
"${toolchain}/aarch64-linux-android30-clang" -static -O2 -Wall -Wextra -o "${assets}/m08_manager_select" "${project_dir}/native/m08_manager_select.c"
"${toolchain}/llvm-strip" "${assets}/timer" "${assets}/m08_ko_patch" "${assets}/m08_manager_select"
python3 "${project_dir}/scripts/make-symbols.py"
shasum -a 256 "${assets}/timer" "${assets}/m08_ko_patch" "${assets}/m08_manager_select" "${assets}/syms.txt" \
    "${assets}/kernelsu-ksu-original.ko" "${assets}/kernelsu-next-original.ko" \
    "${assets}/ksud-ksu" "${assets}/ksud-next" \
    "${assets}/kernelsu-next7-original.ko" "${assets}/ksud-next7" \
    "${assets}/susfs-guard-original.ko" "${assets}/disable_modules.sh"

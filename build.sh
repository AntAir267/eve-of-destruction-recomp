#!/usr/bin/env bash
# Configure (first time, or after a pin move) and build the Linux binary into
# bin/, against AntBox beside this checkout: ../antbox-pinned-<pin> (pin from
# ANTBOX_PIN) if there is one, else ../antbox checked out at ANTBOX_PIN;
# XBOXRECOMP_DIR overrides.
# SDL2, glslang and the other development files come from /usr, or from an
# unpacked sysroot named by EOD_SYSROOT.
# Usage: ./build.sh [ninja args...]     JOBS=N sets the job count (default 6)
set -euo pipefail
EOD="$(cd "$(dirname "$0")" && pwd)"
PIN="$(cut -c1-8 "$EOD/ANTBOX_PIN")"
TK="${XBOXRECOMP_DIR:-$EOD/../antbox-pinned-$PIN}"
[[ -n "${XBOXRECOMP_DIR:-}" || -d "$TK" ]] || TK="$(cd "$EOD/.." && pwd)/antbox"
S="${EOD_SYSROOT:-$EOD/../doublesteal2-recomp/work/sysroot/usr}"
[[ -d "$S" ]] || S=/usr
B="${EOD_BUILD_DIR:-$EOD/build/linux}"
# Reconfigure when the toolkit tree changed (a pin move), so the build never
# keeps the old runtime (Maximum Chase's lesson, ANTBOX.md).
if [[ -f "$B/CMakeCache.txt" ]] && ! grep -qx "XBOXRECOMP_DIR:PATH=$TK" "$B/CMakeCache.txt"; then
    rm -rf "$B"
fi
if [[ ! -f "$B/build.ninja" ]]; then
    SYS=()
    if [[ "$S" != /usr ]]; then
        SYS=(-DSDL2_DIR="$S/lib/x86_64-linux-gnu/cmake/SDL2"
             -Dglslang_DIR="$S/lib/x86_64-linux-gnu/cmake/glslang"
             -DCMAKE_PREFIX_PATH="$S"
             -DCMAKE_C_FLAGS="-isystem $S/include/x86_64-linux-gnu"
             -DCMAKE_CXX_FLAGS="-isystem $S/include/x86_64-linux-gnu")
    fi
    cmake -S "$EOD" -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        -DXBOXRECOMP_DIR="$TK" -DEOD_BIN_DIR="${EOD_BIN_DIR:-$EOD/bin}" \
        -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20 \
        -DCMAKE_EXE_LINKER_FLAGS=--ld-path=/usr/lib/llvm-20/bin/ld.lld \
        "${SYS[@]}"
fi
nice ninja -C "$B" -j"${JOBS:-6}" "$@"

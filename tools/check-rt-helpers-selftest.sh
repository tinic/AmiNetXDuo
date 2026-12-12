#!/usr/bin/env bash
# Verify both stock 68000 calls and projects with the dispatched runtime.
# SPDX-License-Identifier: MIT
set -euo pipefail
gate="$(dirname "$0")/check-rt-helpers.sh"
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
mkdir -p "$d/src/tools"
img="$d/src/tools/Example"
printf '\000\000\003\363' > "$img"
check() {
    local rc=0
    printf '%s\n' "${@:2}" > "$img.map"
    "$gate" "$d" > "$d/log" || rc=$?
    if [ "$rc" != "$1" ]; then cat "$d/log"; exit 1; fi
}
rt='LOAD ../common/libaminetxduo_m68k_rt.a'
mul='libgcc.a(_mulsi3.o)'
check 0 "$mul"
check 0 "$rt" 'libgcc.a(_amigaos_udivmodsi4.o)'
check 1 "$rt" "$mul"
check 1 "$rt" 'libgcc.a(_amigaos_divsi3.o)'
check 1 'libgcc.a(_udivdi3.o)'
check 1 "$mul" 'libgcc.a(_divmoddi4.o)'
echo "runtime helper gate: 6 cases passed"

#!/usr/bin/env bash
#
# THE TRAINING RUN of an AMINETXDUO_PGO=GENERATE build, every leg, unattended:
# what a build job runs between the GENERATE build and the USE build.
#
#   tests/tools/run-pgo-train-all.sh -b BUILDDIR -T TOOLSBUILD -o OUTDIR
#                                    [-l "MODEL:BOARD ..."] [-k KBYTES]
#                                    [-s TLSKBYTES] [-t SECONDS]
#
# NO REAL MACHINE IS INVOLVED.  The profile a release is built from has to
# come out of a build host, so it comes out of Amiberry: each leg boots one
# machine model with one emulated card on SLIRP and runs the fixed workload of
# tests/tools/run-pgo-train.sh (read its header).  The legs' <image>.pgo files
# are kept in OUTDIR.raw/<leg>/ and tools/pgo-summary.py adds them up into the
# .gcda files in OUTDIR, which is -DAMINETXDUO_PGO_DIR of the USE build.
#
# The legs, unless -l names them: the A2065, the X-Surf-100 and the PCMCIA
# NE2000 on an A1200, and for a build that a 68000 can run (AMINETXDUO_CPU
# any or 68000) the A2065 on an A600 as well.  anxnet.device drives all of
# them.  anxgenet.device, anxzz9000.device and anxwifipi.device have no
# emulated card: they get no profile, and a USE build compiles them as a build
# without PGO does.
#
# It needs what tools/amiberry-run.sh needs: Amiberry, the Kickstart ROMs of
# the models (AMINETXDUO_KICKSTART, AMINETXDUO_KICKSTART_A600), python3 and
# openssl.  Legs run one after the other.
#
# Output: one key=value line per leg, then one for the whole.  Exit 0 only
# when every leg ran and wrote a profile.
#
# SPDX-License-Identifier: MIT

set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
cd "$ROOT"
T_START=$(date +%s)

BUILD=""; TBUILD=""; OUT=""; LEGS=""; KB=2048; TLSKB=""; TIMEOUT=900
while getopts "b:T:o:l:k:s:t:" opt; do
    case "$opt" in
        b) BUILD="$OPTARG" ;;
        T) TBUILD="$OPTARG" ;;
        o) OUT="$OPTARG" ;;
        l) LEGS="$OPTARG" ;;
        k) KB="$OPTARG" ;;
        s) TLSKB="$OPTARG" ;;
        t) TIMEOUT="$OPTARG" ;;
        *) sed -n '3,8p' "$0" >&2; exit 2 ;;
    esac
done
[ -n "$BUILD" ] && [ -n "$TBUILD" ] && [ -n "$OUT" ] || { sed -n '3,8p' "$0" >&2; exit 2; }
case "$BUILD" in /*) BUILDDIR="$BUILD" ;; *) BUILDDIR="$ROOT/${BUILD#./}" ;; esac

if [ -z "$LEGS" ]; then
    LEGS="A1200:a2065 A1200:xsurf100z2 A1200:ne2000_pcmcia"
    cpu=$(sed -n 's/^AMINETXDUO_CPU:STRING=//p' "$BUILDDIR/CMakeCache.txt")
    case "${cpu:-any}" in any|68000) LEGS="$LEGS A600:a2065" ;; esac
fi

TAG="${AMINETXDUO_RUN_TAG:-pgotrain}"
rm -rf "$OUT" "$OUT.raw"
mkdir -p "$OUT.raw"
failed=0; ran=0
for leg in $LEGS; do
    model=${leg%%:*}; board=${leg##*:}
    ran=$((ran + 1))
    # A 68000 at 7 MHz moves a few hundred bytes of instrumented AES-GCM a
    # second and takes a minute over the handshake: a sixteenth of the other
    # legs' TLS volume there, which is still hundreds of GHASH blocks.
    tls=${TLSKB:-$((KB / 8))}
    case "$model" in A600|A500|A500_|A1000|A2000|CDTV) tls=$((tls / 16)); [ "$tls" -ge 1 ] || tls=1 ;; esac
    AMINETXDUO_RUN_TAG="$TAG-$model-$board" "$ROOT/tests/tools/run-pgo-train.sh" \
        -m "$model" -N "$board" -b "$BUILD" -T "$TBUILD" -k "$KB" -s "$tls" \
        -t "$TIMEOUT" -o "$OUT.raw/$model-$board.gcda" -r "$OUT.raw/$model-$board" \
        > "$OUT.raw/$model-$board.log" 2>&1 || failed=$((failed + 1))
    grep '^leg=' "$OUT.raw/$model-$board.log" ||
        echo "leg=$leg result=FAIL reason=no_result_line log=$OUT.raw/$model-$board.log"
    rm -rf "$OUT.raw/$model-$board.gcda"
done

gcda=0
raws=$(find "$OUT.raw" -mindepth 1 -maxdepth 1 -type d | sort)
if [ -n "$raws" ]; then
    # shellcheck disable=SC2086
    python3 "$ROOT/tools/pgo-summary.py" $raws "$OUT" > "$OUT.raw/summary.out"
    gcda=$(find "$OUT" -name '*.gcda' | wc -l | tr -d ' ')
fi
printf 'pgo_train legs=%s failed=%s gcda=%s out=%s wall_s=%s result=%s\n' \
       "$ran" "$failed" "$gcda" "$OUT" $(($(date +%s) - T_START)) \
       "$([ "$failed" -eq 0 ] && [ "$gcda" -gt 0 ] && echo ok || echo FAIL)"
[ "$failed" -eq 0 ] && [ "$gcda" -gt 0 ]

#!/usr/bin/env bash
#
# THE TRAINING RUN of a flavour's profile, every leg, unattended.
#
#   tests/tools/run-pgo-train-all.sh -p PRESET [-o OUTDIR]
#                                    [-b GENBUILD -T TOOLSBUILD]
#                                    [-l "MODEL:BOARD ..."] [-k KBYTES]
#                                    [-s TLSKBYTES] [-t SECONDS]
#
# NO REAL MACHINE IS INVOLVED.  The profile a release is built from has to
# come out of a build host, so it comes out of Amiberry: each leg boots one
# machine model with one emulated card on SLIRP and runs the fixed workload of
# tests/tools/run-pgo-train.sh (read its header).
#
# PRESET is the flavour (CMakePresets.json).  Without -b and -T this builds
# it twice: build/pgo-train-PRESET-gen with -DAMINETXDUO_PGO=GENERATE, the
# images that count, and build/pgo-train-PRESET-tools with
# -DAMINETXDUO_PGO=OFF, the commands the guest runs.  -b and -T name trees
# that are built already.
#
# OUTDIR, pgo/PRESET by default, gets what an AMINETXDUO_PGO=USE build of the
# flavour reads (pgo/README.md):
#
#   profile.pgo  every leg's counts added up, one stream
#                (tools/pgo-summary.py --stream)
#   profile.txt  the compiler, the images, the legs and the source commit
#
# The legs' own <image>.pgo files and logs stay in build/pgo-train-PRESET.raw.
#
# The legs, unless -l names them: the A2065, the X-Surf-100 and the PCMCIA
# NE2000 on an A1200, and for a build that a 68000 can run (AMINETXDUO_CPU
# any or 68000) the A2065 on an A600 as well.  anxnet.device drives all of
# them.  The first leg also trains httpd (run-pgo-train.sh -H), which needs
# Xvfb and the Picasso96 files of AMINETXDUO_P96_DIR.  anxgenet.device, anxzz9000.device and anxwifipi.device have no
# emulated card: they get no profile, and a USE build compiles them as a build
# without PGO does.
#
# It needs what tools/amiberry-run.sh needs: Amiberry, the Kickstart ROMs of
# the models (AMINETXDUO_KICKSTART, AMINETXDUO_KICKSTART_A600), python3 and
# openssl.  Legs run one after the other.  The fat flavour takes about
# 18 minutes on the lab host, the build included; the httpd load is 10.
#
# Output: one key=value line per leg, then one for the whole.  Exit 0 only
# when every leg ran and wrote a profile.
#
# SPDX-License-Identifier: MIT

set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
cd "$ROOT"
T_START=$(date +%s)

usage() { sed -n '3,8p' "$0" >&2; exit 2; }
PRESET=""; BUILD=""; TBUILD=""; OUT=""; LEGS=""; KB=2048; TLSKB=""; TIMEOUT=900
while getopts "p:b:T:o:l:k:s:t:" opt; do
    case "$opt" in
        p) PRESET="$OPTARG" ;;
        b) BUILD="$OPTARG" ;;
        T) TBUILD="$OPTARG" ;;
        o) OUT="$OPTARG" ;;
        l) LEGS="$OPTARG" ;;
        k) KB="$OPTARG" ;;
        s) TLSKB="$OPTARG" ;;
        t) TIMEOUT="$OPTARG" ;;
        *) usage ;;
    esac
done
[ -n "$PRESET" ] || usage
# -b and -T together or neither.
[ "${BUILD:+b}" = "${TBUILD:+b}" ] || usage
OUT="${OUT:-pgo/$PRESET}"
case "$OUT" in /*) ;; *) OUT="$ROOT/$OUT" ;; esac
RAWDIR="$ROOT/build/pgo-train-$PRESET.raw"

if [ -z "$BUILD" ]; then
    BUILD="build/pgo-train-$PRESET-gen"
    TBUILD="build/pgo-train-$PRESET-tools"
    log="$ROOT/build/pgo-train-$PRESET-build.log"
    mkdir -p "$ROOT/build"
    jobs="${AMINETXDUO_CI_JOBS:-$(nproc 2>/dev/null || echo 4)}"
    {
        rm -rf "${BUILD:?}" "${TBUILD:?}"
        cmake --preset "$PRESET" -B "$BUILD" \
            -DAMINETXDUO_PGO=GENERATE -DAMINETXDUO_PGO_OUT=SYS:anxpgo
        targets="bsdsocket_library anxnet_device tool_httpd"
        grep -q '^AMINETXDUO_TLS:BOOL=ON$' "$BUILD/CMakeCache.txt" &&
            targets="$targets tls_library"
        # shellcheck disable=SC2086
        cmake --build "$BUILD" --parallel "$jobs" --target $targets
        cmake --preset "$PRESET" -B "$TBUILD" -DAMINETXDUO_PGO=OFF \
            -DAMINETXDUO_TESTS=ON
        cmake --build "$TBUILD" --parallel "$jobs" --target tools tool_smoke \
            fbchurn rtgmodes
    } > "$log" 2>&1 || {
        tail -30 "$log"
        echo "pgo_train preset=$PRESET result=FAIL reason=build log=$log"
        exit 1
    }
fi
case "$BUILD" in /*) BUILDDIR="$BUILD" ;; *) BUILDDIR="$ROOT/${BUILD#./}" ;; esac

if [ -z "$LEGS" ]; then
    LEGS="A1200:a2065 A1200:xsurf100z2 A1200:ne2000_pcmcia"
    cpu=$(sed -n 's/^AMINETXDUO_CPU:STRING=//p' "$BUILDDIR/CMakeCache.txt")
    case "${cpu:-any}" in any|68000) LEGS="$LEGS A600:a2065" ;; esac
fi

TAG="${AMINETXDUO_RUN_TAG:-pgotrain}"
rm -rf "$RAWDIR"
mkdir -p "$RAWDIR"
failed=0; ran=0; raws=""
for leg in $LEGS; do
    model=${leg%%:*}; board=${leg##*:}
    ran=$((ran + 1))
    # httpd once, on the first leg: its code does not depend on the card.
    web=()
    [ "$ran" -gt 1 ] || web=(-H)
    # A 68000 at 7 MHz moves a few hundred bytes of instrumented AES-GCM a
    # second and takes a minute over the handshake: a sixteenth of the other
    # legs' TLS volume there, which is still hundreds of GHASH blocks.
    tls=${TLSKB:-$((KB / 8))}
    case "$model" in A600|A500|A500_|A1000|A2000|CDTV) tls=$((tls / 16)); [ "$tls" -ge 1 ] || tls=1 ;; esac
    AMINETXDUO_RUN_TAG="$TAG-$model-$board" "$ROOT/tests/tools/run-pgo-train.sh" \
        -m "$model" -N "$board" -b "$BUILD" -T "$TBUILD" -k "$KB" -s "$tls" \
        -t "$TIMEOUT" -r "$RAWDIR/$model-$board" ${web[@]+"${web[@]}"} \
        > "$RAWDIR/$model-$board.log" 2>&1 || failed=$((failed + 1))
    grep '^leg=' "$RAWDIR/$model-$board.log" ||
        echo "leg=$leg result=FAIL reason=no_result_line log=$RAWDIR/$model-$board.log"
    [ ! -d "$RAWDIR/$model-$board" ] || raws="$raws $RAWDIR/$model-$board"
done

objects=0
if [ "$failed" -eq 0 ] && [ -n "$raws" ]; then
    mkdir -p "$OUT"
    # The toolchain file sets the compiler, so it is not in CMakeCache.txt.
    cc=$(sed -n 's/^set(CMAKE_C_COMPILER "\(.*\)")$/\1/p' \
         "$BUILDDIR"/CMakeFiles/*/CMakeCCompiler.cmake | head -1)
    src=$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "$BUILDDIR/CMakeCache.txt")
    bld=$(sed -n 's/^CMAKE_CACHEFILE_DIR:INTERNAL=//p' "$BUILDDIR/CMakeCache.txt")
    # With each function's source file and line from the build's .gcno
    # notes, its directories named S, B and T (tools/pgo-summary.py, PATHS).
    # shellcheck disable=SC2086
    python3 "$ROOT/tools/pgo-summary.py" --stream "$OUT/profile.pgo" \
        --notes "$BUILDDIR" --root "S=$src" --root "B=$bld" \
        --root "T=$(dirname "$(dirname "$cc")")" $raws > "$RAWDIR/summary.out" || {
        echo "pgo_train preset=$PRESET result=FAIL reason=summary"; exit 1; }
    objects=$(sed -n 's/^objects=\([0-9]*\) .*/\1/p' "$RAWDIR/summary.out")
    images=$(for d in $raws; do ls "$d"; done | sed 's/\.pgo$//' | sort -u |
             tr '\n' ',' | sed 's/,$//')
    {
        echo "# The training run of pgo/$PRESET/profile.pgo, written by"
        echo "# tests/tools/run-pgo-train-all.sh.  tools/check-pgo.py reads it."
        echo "flavour=$PRESET"
        echo "compiler=$("$cc" --version | head -1)"
        echo "images=$images"
        echo "legs=$LEGS"
        echo "source=$(git -C "$ROOT" rev-parse --short=12 HEAD 2>/dev/null || echo unknown)"
        echo "kbytes=$KB"
        tail -1 "$RAWDIR/summary.out" | sed 's/ out=.*//; s/ /\n/g' |
            grep -E '^(objects|functions_executed)='
    } > "$OUT/profile.txt"
fi
ok=no
[ "$failed" -eq 0 ] && [ "${objects:-0}" -gt 0 ] && ok=yes
printf 'pgo_train preset=%s legs=%s failed=%s objects=%s out=%s wall_s=%s result=%s\n' \
       "$PRESET" "$ran" "$failed" "${objects:-0}" "$OUT" $(($(date +%s) - T_START)) \
       "$([ "$ok" = yes ] && echo ok || echo FAIL)"
[ "$ok" = yes ]

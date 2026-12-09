#!/usr/bin/env bash
#
# ONE LEG of the training run of an AMINETXDUO_PGO=GENERATE build: one
# machine model and one emulated network card.
#
#   tests/tools/run-pgo-train.sh [-m MODEL] [-N BOARD] [-t SECONDS]
#                                [-b BUILDDIR] [-T TOOLSBUILD] [-k KBYTES]
#                                [-s TLSKBYTES] [-n ROUNDS] [-o OUTDIR]
#                                [-r RAWDIR] [-W]
#
# tests/tools/run-pgo-train-all.sh runs every leg and merges them; that is the
# command a build job runs.  This one is the leg.
#
# Boots the guest under Amiberry with BOARD on SLIRP, moves FIXED amounts of
# data, and shuts the stack down.  The build must be configured with
# -DAMINETXDUO_PGO=GENERATE -DAMINETXDUO_PGO_OUT=SYS:anxpgo, so that the
# profile lands on the emulated hard drive, which is a host directory: each
# profiled image writes SYS:anxpgo/<image>.pgo (src/common/ami_pgo_dump.c).
# The images that are profiled are the ones the build has: bsdsocket.library
# always, tls.library, and anxnet.device, which drives the card.  -r keeps
# those files in RAWDIR; OUTDIR (build/pgo-profile by default) gets the .gcda
# files tools/pgo-summary.py makes of them, which is what
# -DAMINETXDUO_PGO=USE -DAMINETXDUO_PGO_DIR=<OUTDIR> reads.
#
# -T names a build without PGO for the commands (ToolsSmoke, iperf, fetch,
# ...).  The GENERATE tree instruments them too, and an instrumented command
# links libgcov's file writer, whose formatting needs mathieeedoubbas.library,
# which the test Workbench does not have.  Only the images are profiled.
#
# -W runs the same workload on a build that is NOT instrumented and collects
# nothing: the check that a USE build boots and moves the data.
#
# FIXED WORK, NOT FIXED TIME.  Every transfer is a byte count.  A profile of
# work measured in time counts more of whatever the machine is fast at, so
# the same training gives different profiles on different machines and
# emulator speeds; see doc/pgo.md in m68k-amigaos-gcc.  Per round, with
# K = KBYTES:
#
#   upload        iperf -n K to a peer on the host (iperfpeer.py)
#   4 uploads     four at once, K/4 each
#   small writes  eight at once, 1 KB writes, K/16 each
#   UDP           iperf -u -n K/4, flat out
#   download      fetch of a K file from an HTTP server on the host
#   4 downloads   four fetches at once, K/4 each
#   loopback      iperf -n K/2 to an iperf -s in the guest
#   names         nslookup, three names (answered or not: the resolver runs)
#   churn         ten fetches of a 1 KB file, a connection each
#   TLS           fetch of a TLSKBYTES file (K/8) over https, when the build
#                 has a tls.library
#
# NOT COVERED: receiving UDP and an iperf server on the wire (the host cannot
# know when the guest listens), and httpd.
#
# The card comes from tools/sana2-stage.sh, as in tests/tools/run-iperf.sh:
# the build's own anxnet.device for every board it covers.
#
# Output: one key=value line.  Exit 0 when the leg ran and, without -W, wrote
# a profile.
#
# SPDX-License-Identifier: MIT

set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
cd "$ROOT"
T_START=$(date +%s)

MODEL=A1200
BOARD=a2065
TIMEOUT=900
BUILD="${AMINETXDUO_BUILD:-build/cm}"
KB=2048
TLSKB=""
ROUNDS=1
OUT="$ROOT/build/pgo-profile"
RAW=""
TBUILD=""
WORKLOAD_ONLY=no
while getopts "m:N:t:b:T:k:s:n:o:r:W" opt; do
    case "$opt" in
        m) MODEL="$OPTARG" ;;
        N) BOARD="$OPTARG" ;;
        t) TIMEOUT="$OPTARG" ;;
        b) BUILD="$OPTARG" ;;
        T) TBUILD="$OPTARG" ;;
        k) KB="$OPTARG" ;;
        s) TLSKB="$OPTARG" ;;
        n) ROUNDS="$OPTARG" ;;
        o) OUT="$OPTARG" ;;
        r) RAW="$OPTARG" ;;
        W) WORKLOAD_ONLY=yes ;;
        *) sed -n '3,8p' "$0" >&2; exit 2 ;;
    esac
done
[ -n "$TLSKB" ] || TLSKB=$((KB / 8))

case "$BUILD" in
    /*) BUILDDIR="$BUILD" ;;
    *)  BUILDDIR="$ROOT/${BUILD#./}" ;;
esac
TBUILD="${TBUILD:-$BUILD}"
case "$TBUILD" in
    /*) TOOLSDIR="$TBUILD" ;;
    *)  TOOLSDIR="$ROOT/${TBUILD#./}" ;;
esac
TOOLS="$TOOLSDIR/src/tools"
BSD="$BUILDDIR/src/bsdsocket/bsdsocket.library"
if [ "$WORKLOAD_ONLY" = no ]; then
    grep -q '^AMINETXDUO_PGO:STRING=GENERATE$' "$BUILDDIR/CMakeCache.txt" || {
        echo "$BUILDDIR is not an AMINETXDUO_PGO=GENERATE build" >&2; exit 2; }
    grep -q '^AMINETXDUO_PGO_OUT:STRING=SYS:anxpgo$' "$BUILDDIR/CMakeCache.txt" || {
        echo "$BUILDDIR must be configured with -DAMINETXDUO_PGO_OUT=SYS:anxpgo" >&2
        exit 2; }
fi

export AMINETXDUO_RUN_TAG="${AMINETXDUO_RUN_TAG:-pgotrain}"
PORT_BASE=$((20000 + ($(printf '%s' "$AMINETXDUO_RUN_TAG" | cksum |
                        cut -d' ' -f1) % 400) * 40))
PORT_UP=$((PORT_BASE + 1))
PORT_HTTP=$((PORT_BASE + 2))
PORT_HTTPS=$((PORT_BASE + 3))
PORT_UDP=$((PORT_BASE + 4))
PORT_LOOP=5099
PORT_M=$((PORT_BASE + 10))      # +0..3, the four uploads
PORT_S=$((PORT_BASE + 20))      # +0..7, the eight small-write uploads
HD="$ROOT/build/amiberry-testhd-$AMINETXDUO_RUN_TAG"
PEERLOG="$ROOT/build/iperf-peers-$AMINETXDUO_RUN_TAG"
PEERADDR=10.0.2.2
ADDRESS=10.0.2.15
GATEWAY=10.0.2.2
NETMASK=255.255.255.0

for f in "$TOOLS/ToolsSmoke" "$TOOLS/AddNetInterface" "$TOOLS/iperf" \
         "$TOOLS/fetch" "$TOOLS/NetShutdown" "$TOOLS/netstat" \
         "$TOOLS/nslookup" "$BSD"; do
    [ -f "$f" ] || { echo "missing $f, build the tree first" >&2; exit 2; }
done

# ----------------------------------------------------------------- staging ---

STAGE="$ROOT/build/iperf-stage-$AMINETXDUO_RUN_TAG"
rm -rf "$STAGE"
mkdir -p "$STAGE/libs"
. "$ROOT/tools/serial-log.sh"
serial_log_stage_env "$STAGE" 2
cp -R "$ROOT/tests/netstack/devs" "$STAGE/devs"
cat > "$STAGE/devs/NetInterfaces/eth0" <<IFEOF
DEVICE=a2065.device
UNIT=0
CONFIGURE=STATIC
ADDRESS=$ADDRESS
NETMASK=$NETMASK
GATEWAY=$GATEWAY
IFEOF

# The driver, tests/tools/run-iperf.sh's way: the build's own anxnet.device
# for every board it covers, so that the device's profile is written too, and
# never a silent fall back to a vendor driver.
. "$ROOT/tools/sana2-stage.sh"
sana2_select "$BOARD" "$BUILDDIR"
[ -n "$SANA2_SEL_PATH" ] || {
    echo "-N $BOARD wants $SANA2_SEL_DRIVER and this host has not got it" >&2
    exit 2; }
export AMINETXDUO_SANA2_DRIVER="$SANA2_SEL_PATH"
export AMINETXDUO_SANA2_DRIVER_NAME="$SANA2_SEL_DRIVER"
export AMINETXDUO_SANA2_DEVICE="$SANA2_SEL_DRIVER"
[ -z "$SANA2_SEL_CARD" ] || export AMINETXDUO_SANA2_CARD="$SANA2_SEL_CARD"
sana2_stage "$BOARD" "$STAGE/devs"

cp "$BSD" "$STAGE/libs/bsdsocket.library"
# tls.library when the build has one: its profile comes from an https fetch.
TLSLIB=""
if [ -f "$BUILDDIR/src/tlslib/tls.library" ]; then
    TLSLIB="$BUILDDIR/src/tlslib/tls.library"
    cp "$TLSLIB" "$STAGE/libs/tls.library"
fi
for t in AddNetInterface iperf fetch NetShutdown netstat nslookup; do
    cp "$TOOLS/$t" "$STAGE/$t"
done

KQ=$((KB / 4)); KS=$((KB / 16)); KH=$((KB / 2))
{
    echo "SYS:AddNetInterface eth0"
    r=1
    while [ "$r" -le "$ROUNDS" ]; do
        echo "SYS:iperf $PEERADDR -p $PORT_UP -n $KB"
        for i in 0 1 2; do echo "&SYS:iperf $PEERADDR -p $((PORT_M + i)) -n $KQ -q"; done
        echo "SYS:iperf $PEERADDR -p $((PORT_M + 3)) -n $KQ"
        for i in 0 1 2 3 4 5 6; do
            echo "&SYS:iperf $PEERADDR -p $((PORT_S + i)) -n $KS -l 1024 -q"
        done
        echo "SYS:iperf $PEERADDR -p $((PORT_S + 7)) -n $KS -l 1024"
        echo "SYS:iperf $PEERADDR -u -p $PORT_UDP -n $KQ -b 0"
        echo "SYS:fetch http://$PEERADDR:$PORT_HTTP/blob TO NIL: QUIET"
        for i in 0 1 2; do
            echo "&SYS:fetch http://$PEERADDR:$PORT_HTTP/blobq TO NIL: QUIET"
        done
        echo "SYS:fetch http://$PEERADDR:$PORT_HTTP/blobq TO NIL: QUIET"
        echo "&SYS:iperf -s -p $PORT_LOOP -t 600 -q"
        echo "wait 2"
        echo "SYS:iperf 127.0.0.1 -p $PORT_LOOP -n $KH"
        for n in localhost example.com no-such-host.invalid; do
            echo "SYS:nslookup $n 10.0.2.3 TIMEOUT 3"
        done
        for i in 1 2 3 4 5 6 7 8 9 10; do
            echo "SYS:fetch http://$PEERADDR:$PORT_HTTP/blobtiny TO NIL: QUIET"
        done
        [ -z "$TLSLIB" ] ||
            echo "SYS:fetch https://$PEERADDR:$PORT_HTTPS/blobtls TO NIL: NOVERIFY QUIET"
        r=$((r + 1))
    done
    # The last background transfers finish before the counters are read.
    echo "wait 3"
    echo "SYS:netstat -s"
    # The stack goes down here, and the images write SYS:anxpgo.
    echo "SYS:NetShutdown"
} > "$STAGE/commands.txt"
HTTP_WANT=$((ROUNDS * 15))

# ------------------------------------------------------------------- peers ---

rm -rf "$PEERLOG"
mkdir -p "$PEERLOG/www"
head -c "$((KB * 1024))"    /dev/urandom > "$PEERLOG/www/blob"
head -c "$((KQ * 1024))"    /dev/urandom > "$PEERLOG/www/blobq"
head -c 1024                /dev/urandom > "$PEERLOG/www/blobtiny"
# Small, for https: the instrumented AES-GCM of an emulated 68020 moves 8 KB
# a second.  The counts are what matter: 16 KB is a thousand GHASH blocks.
head -c "$((TLSKB * 1024))" /dev/urandom > "$PEERLOG/www/blobtls"
PEER_PY="$ROOT/tests/tools/iperfpeer.py"
PEER_LIFE=$((TIMEOUT + 120))
PEER_PIDS=()
stop_peers() {
    local p
    for p in "${PEER_PIDS[@]:-}"; do
        [ -n "$p" ] && kill "$p" 2>/dev/null || true
    done
}
trap stop_peers EXIT INT TERM HUP
for port in "$PORT_UP" $(seq "$PORT_M" $((PORT_M + 3))) $(seq "$PORT_S" $((PORT_S + 7))); do
    python3 "$PEER_PY" serve tcp --port "$port" --seconds "$PEER_LIFE" \
        --idle "$PEER_LIFE" --keep > "$PEERLOG/tcp-$port.out" 2> "$PEERLOG/tcp-$port.err" &
    PEER_PIDS+=("$!")
done
python3 "$PEER_PY" serve udp --port "$PORT_UDP" --seconds "$PEER_LIFE" --keep \
    > "$PEERLOG/udp.out" 2> "$PEERLOG/udp.err" &
PEER_PIDS+=("$!")
python3 -m http.server "$PORT_HTTP" --bind 0.0.0.0 --directory "$PEERLOG/www" \
    > "$PEERLOG/http.out" 2> "$PEERLOG/http.err" &
PEER_PIDS+=("$!")
if [ -n "$TLSLIB" ]; then
    openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj "/CN=$PEERADDR" \
        -keyout "$PEERLOG/key.pem" -out "$PEERLOG/cert.pem" >/dev/null 2>&1
    python3 "$ROOT/tests/tools/pgo-https-peer.py" "$PORT_HTTPS" "$PEERLOG" \
        > "$PEERLOG/https.out" 2> "$PEERLOG/https.err" &
    PEER_PIDS+=("$!")
fi
sleep 1
for p in "${PEER_PIDS[@]}"; do
    kill -0 "$p" 2>/dev/null || {
        echo "a peer died before the run started:" >&2
        cat "$PEERLOG"/*.err >&2
        exit 2
    }
done
echo "==> peers up on $PORT_BASE.., $KB KB x $ROUNDS, https $TLSKB KB, $MODEL $BOARD"

# --------------------------------------------------------------------- run ---

set +e
"$ROOT/tools/amiberry-run.sh" -N "$BOARD" -B slirp -m "$MODEL" -t "$TIMEOUT" \
    "$TOOLS/ToolsSmoke" "$STAGE/commands.txt" "$STAGE/devs" \
    "$STAGE/libs" "$STAGE/AddNetInterface" "$STAGE/iperf" "$STAGE/fetch" \
    "$STAGE/NetShutdown" "$STAGE/netstat" "$STAGE/nslookup" "$STAGE/env"
RUN_RC=$?
set -e
stop_peers

# ----------------------------------------------------------------- collect ---

http_gets=$(grep -c '"GET /blob' "$PEERLOG/http.err" 2>/dev/null || true)
https_gets=$(grep -c '"GET /blobtls' "$PEERLOG/https.err" 2>/dev/null || true)
tcp_done=$(cat "$PEERLOG"/tcp-*.out 2>/dev/null | grep -c 'peer_role=serve' || true)
stopped=$(grep -ac '^Network stopped' "$HD/tools.txt" 2>/dev/null || true)
n=0; images=""
if [ "$WORKLOAD_ONLY" = no ]; then
    # One <image>.pgo per profiled image; tools/pgo-summary.py makes the .gcda
    # files of them, with the object summary gcc will not read a profile without.
    rm -rf "$OUT"
    if ls "$HD"/anxpgo/*.pgo >/dev/null 2>&1; then
        images=$(cd "$HD/anxpgo" && ls ./*.pgo | sed 's#^\./##; s#\.pgo$##' | tr '\n' ',' | sed 's/,$//')
        if [ -n "$RAW" ]; then
            rm -rf "$RAW"; mkdir -p "$RAW"; cp "$HD"/anxpgo/*.pgo "$RAW"/
        fi
        python3 "$ROOT/tools/pgo-summary.py" "$HD/anxpgo" "$OUT" > "$PEERLOG/summary.out"
        n=$(find "$OUT" -name '*.gcda' | wc -l | tr -d ' ')
    fi
fi
rc=0
[ "$RUN_RC" -eq 0 ] || rc=1
[ "${http_gets:-0}" -eq "$HTTP_WANT" ] || rc=1
[ "${tcp_done:-0}" -eq $((ROUNDS * 13)) ] || rc=1
[ "${stopped:-0}" -ge 1 ] || rc=1
[ -z "$TLSLIB" ] || [ "${https_gets:-0}" -eq "$ROUNDS" ] || rc=1
[ "$WORKLOAD_ONLY" = yes ] || [ "$n" -gt 0 ] || rc=1
printf 'leg=%s:%s run_rc=%s http_gets=%s/%s https_gets=%s/%s tcp_uploads=%s/%s stack_stopped=%s rounds=%s kbytes=%s tls_kbytes=%s images=%s gcda=%s wall_s=%s result=%s\n' \
       "$MODEL" "$BOARD" "$RUN_RC" "${http_gets:-0}" "$HTTP_WANT" "${https_gets:-0}" \
       "$([ -n "$TLSLIB" ] && echo "$ROUNDS" || echo 0)" "${tcp_done:-0}" $((ROUNDS * 13)) \
       "${stopped:-0}" "$ROUNDS" "$KB" "$TLSKB" "${images:-none}" "$n" \
       $(($(date +%s) - T_START)) "$([ $rc -eq 0 ] && echo ok || echo FAIL)"
exit $rc

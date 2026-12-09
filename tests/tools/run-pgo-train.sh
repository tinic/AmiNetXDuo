#!/usr/bin/env bash
#
# The training run of an AMINETXDUO_PGO=GENERATE build of bsdsocket.library.
#
#   tests/tools/run-pgo-train.sh [-m MODEL] [-t SECONDS] [-b BUILDDIR]
#                                [-T TOOLSBUILD] [-k KBYTES] [-n ROUNDS]
#                                [-o OUTDIR]
#
# Boots the guest under Amiberry with the A2065 on SLIRP, moves a FIXED
# amount of data each way, and shuts the stack down, which is when the
# instrumented library writes its .gcda files (src/bsdsocket/pgo_dump.c).
# The build must be configured with -DAMINETXDUO_PGO=GENERATE
# -DAMINETXDUO_PGO_OUT=SYS:anxpgo, so that the files land on the emulated
# hard drive, which is a host directory; they are copied to OUTDIR
# (build/pgo-profile by default), which is what -DAMINETXDUO_PGO=USE
# -DAMINETXDUO_PGO_DIR=<OUTDIR> reads.
#
# -T names a build without PGO for the commands (ToolsSmoke, iperf, fetch,
# ...).  The GENERATE tree instruments them too, and an instrumented command
# links libgcov's file writer, whose formatting needs mathieeedoubbas.library,
# which the test Workbench does not have.  Only the library is profiled.
#
# FIXED WORK, NOT FIXED TIME.  Every arm moves KBYTES, ROUNDS times.  A
# profile of work measured in time counts more of whatever the machine is
# fast at, so the same training gives different profiles on different
# machines and emulator speeds; see doc/pgo.md in m68k-amigaos-gcc.
#
#   transmit  iperf -n KBYTES to a peer on the host (iperfpeer.py)
#   receive   fetch of a KBYTES file from an HTTP server on the host
#   TLS       fetch of a KBYTES/8 file from an HTTPS server on the host, when
#             the build has a tls.library
#
# The images that are profiled are the ones the build has: bsdsocket.library
# always, tls.library, and anxnet.device, which then drives the A2065 in
# place of Commodore's driver.  Each writes SYS:anxpgo/<image>.pgo.
#
# Staging, the A2065 lookup and the peers are run-iperf.sh's, unchanged.
#
# SPDX-License-Identifier: MIT

set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
cd "$ROOT"

MODEL=A1200
TIMEOUT=600
BUILD="${AMINETXDUO_BUILD:-build/cm}"
KB=2048
ROUNDS=2
OUT="$ROOT/build/pgo-profile"
TBUILD=""
while getopts "m:t:b:T:k:n:o:" opt; do
    case "$opt" in
        m) MODEL="$OPTARG" ;;
        t) TIMEOUT="$OPTARG" ;;
        b) BUILD="$OPTARG" ;;
        T) TBUILD="$OPTARG" ;;
        k) KB="$OPTARG" ;;
        n) ROUNDS="$OPTARG" ;;
        o) OUT="$OPTARG" ;;
        *) sed -n '3,5p' "$0" >&2; exit 2 ;;
    esac
done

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
grep -q '^AMINETXDUO_PGO:STRING=GENERATE$' "$BUILDDIR/CMakeCache.txt" || {
    echo "$BUILDDIR is not an AMINETXDUO_PGO=GENERATE build" >&2; exit 2; }
grep -q '^AMINETXDUO_PGO_OUT:STRING=SYS:anxpgo$' "$BUILDDIR/CMakeCache.txt" || {
    echo "$BUILDDIR must be configured with -DAMINETXDUO_PGO_OUT=SYS:anxpgo" >&2
    exit 2; }

export AMINETXDUO_RUN_TAG="${AMINETXDUO_RUN_TAG:-pgotrain}"
PORT_BASE=$((20000 + ($(printf '%s' "$AMINETXDUO_RUN_TAG" | cksum |
                        cut -d' ' -f1) % 900) * 10))
PORT_SIZE=$((PORT_BASE + 3))
PORT_HTTP=$((PORT_BASE + 6))
PORT_HTTPS=$((PORT_BASE + 7))
HD="$ROOT/build/amiberry-testhd-$AMINETXDUO_RUN_TAG"
PEERLOG="$ROOT/build/iperf-peers-$AMINETXDUO_RUN_TAG"
PEERADDR=10.0.2.2
ADDRESS=10.0.2.15
GATEWAY=10.0.2.2
NETMASK=255.255.255.0

for f in "$TOOLS/ToolsSmoke" "$TOOLS/AddNetInterface" "$TOOLS/iperf" \
         "$TOOLS/fetch" "$TOOLS/NetShutdown" "$BSD"; do
    [ -f "$f" ] || { echo "missing $f, build the tree first" >&2; exit 2; }
done

# The driver: the build's own anxnet.device when it has one, so that the
# device's profile is written too (it is a profiled image).  That comes
# before AMINETXDUO_A2065, which the lab's environment always sets.
# Commodore's a2065.device otherwise.
A2065=""
DEVNAME=a2065.device
if [ -f "$BUILDDIR/src/netdev/anxnet.device" ]; then
    A2065="$BUILDDIR/src/netdev/anxnet.device"
    DEVNAME=anxnet.device
else
    A2065="${AMINETXDUO_A2065:-}"
fi
if [ -z "$A2065" ]; then
    for candidate in \
        "$ROOT/build/a2065.device" \
        "$HOME/amiga-assets/devs/a2065.device"
    do
        [ -f "$candidate" ] && { A2065="$candidate"; break; }
    done
fi
[ -n "$A2065" ] && [ -f "$A2065" ] || {
    echo "No a2065.device found. Set AMINETXDUO_A2065=<path>." >&2
    exit 2
}

# ----------------------------------------------------------------- staging ---

STAGE="$ROOT/build/iperf-stage-$AMINETXDUO_RUN_TAG"
rm -rf "$STAGE"
mkdir -p "$STAGE/libs"
. "$ROOT/tools/serial-log.sh"
serial_log_stage_env "$STAGE" 2
cp -R "$ROOT/tests/netstack/devs" "$STAGE/devs"
cp "$A2065" "$STAGE/devs/$DEVNAME"
cat > "$STAGE/devs/NetInterfaces/eth0" <<IFEOF
DEVICE=$DEVNAME
UNIT=0
CONFIGURE=STATIC
ADDRESS=$ADDRESS
NETMASK=$NETMASK
GATEWAY=$GATEWAY
IFEOF
cp "$BSD" "$STAGE/libs/bsdsocket.library"
# tls.library when the build has one: its profile comes from an https fetch.
TLSLIB=""
if [ -f "$BUILDDIR/src/tlslib/tls.library" ]; then
    TLSLIB="$BUILDDIR/src/tlslib/tls.library"
    cp "$TLSLIB" "$STAGE/libs/tls.library"
fi
for t in AddNetInterface iperf fetch NetShutdown netstat; do
    cp "$TOOLS/$t" "$STAGE/$t"
done

{
    echo "SYS:AddNetInterface eth0"
    r=1
    while [ "$r" -le "$ROUNDS" ]; do
        echo "SYS:iperf $PEERADDR -p $PORT_SIZE -n $KB"
        echo "SYS:fetch http://$PEERADDR:$PORT_HTTP/blob TO NIL: QUIET"
        [ -z "$TLSLIB" ] ||
            echo "SYS:fetch https://$PEERADDR:$PORT_HTTPS/blobtls TO NIL: NOVERIFY QUIET"
        r=$((r + 1))
    done
    echo "SYS:netstat -s"
    # The stack goes down here, and the library writes SYS:anxpgo.
    echo "SYS:NetShutdown"
} > "$STAGE/commands.txt"

# ------------------------------------------------------------------- peers ---

rm -rf "$PEERLOG"
mkdir -p "$PEERLOG/www"
head -c "$((KB * 1024))" /dev/urandom > "$PEERLOG/www/blob"
# An eighth of it for https: the instrumented AES-GCM of an emulated 68020
# moves 8 KB a second, and 2 MB of that is most of the run's time limit.
head -c "$((KB * 128))" /dev/urandom > "$PEERLOG/www/blobtls"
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
python3 "$PEER_PY" serve tcp --port "$PORT_SIZE" --seconds "$PEER_LIFE" \
    --idle "$PEER_LIFE" --keep > "$PEERLOG/size.out" 2> "$PEERLOG/size.err" &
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
echo "==> peers up: iperf on $PORT_SIZE, http on $PORT_HTTP, $KB KB x $ROUNDS each way"

# --------------------------------------------------------------------- run ---

set +e
"$ROOT/tools/amiberry-run.sh" -N a2065 -B slirp -m "$MODEL" -t "$TIMEOUT" \
    "$TOOLS/ToolsSmoke" "$STAGE/commands.txt" "$STAGE/devs" \
    "$STAGE/libs" "$STAGE/AddNetInterface" "$STAGE/iperf" "$STAGE/fetch" \
    "$STAGE/NetShutdown" "$STAGE/netstat" "$STAGE/env"
RUN_RC=$?
set -e
stop_peers

# ----------------------------------------------------------------- collect ---

http_gets=$(grep -c '"GET /blob' "$PEERLOG/http.err" 2>/dev/null || true)
# One <image>.pgo per profiled image; tools/pgo-summary.py makes the .gcda
# files of them, with the object summary gcc will not read a profile without.
rm -rf "$OUT"
n=0
if ls "$HD"/anxpgo/*.pgo >/dev/null 2>&1; then
    python3 "$ROOT/tools/pgo-summary.py" "$HD/anxpgo" "$OUT"
    n=$(find "$OUT" -name '*.gcda' | wc -l | tr -d ' ')
fi
printf 'run_rc=%s http_gets=%s rounds=%s kbytes=%s gcda=%s out=%s\n' \
       "$RUN_RC" "${http_gets:-0}" "$ROUNDS" "$KB" "$n" "$OUT"
[ "$n" -gt 0 ] || { echo "no profile written; see $HD/tools.txt" >&2; exit 1; }
[ "${http_gets:-0}" -eq "$ROUNDS" ] || {
    echo "the guest fetched the file ${http_gets:-0} times, not $ROUNDS" >&2; exit 1; }
exit 0

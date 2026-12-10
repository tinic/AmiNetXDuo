#!/usr/bin/env bash
#
# ONE LEG of the training run of an AMINETXDUO_PGO=GENERATE build: one
# machine model and one emulated network card.
#
#   tests/tools/run-pgo-train.sh -r RAWDIR [-m MODEL] [-N BOARD]
#                                [-t SECONDS] [-b BUILDDIR] [-T TOOLSBUILD]
#                                [-k KBYTES] [-s TLSKBYTES] [-n ROUNDS] [-H]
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
# always, tls.library, and anxnet.device, which drives the card.  Those files
# are copied to RAWDIR, and tools/pgo-summary.py reads them once to prove
# they are whole.
#
# -T names a build without PGO for the commands (ToolsSmoke, iperf, fetch,
# ...).  The GENERATE tree instruments them too, and an instrumented command
# links libgcov's file writer, whose formatting needs mathieeedoubbas.library,
# which the test Workbench does not have.  Only the images are profiled.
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
# -H adds httpd, after the rounds: the guest runs the GENERATE build's
# httpd -T -C -F in the foreground, and tests/tools/pgo-httpd-load.py drives
# it from the host through a SLIRP port forward with a fixed load (WebDAV,
# /run, /screen.png, /input, /console on a scrolling and a changing screen,
# /shell; read its header), then stops it with POST /signal.  httpd writes
# SYS:anxpgo/httpd.pgo as it exits.  The console runs on a chipset screen and
# on a 32-bit screen of Amiberry's uaegfx board, so -H needs the Picasso96
# files (AMINETXDUO_P96_DIR, default ~/amiga-assets/p96), Xvfb (the board has
# no modes without a display) and the Workbench 3.1 libraries
# (tests/tools/wb31-sys.sh): rtg.library does not open without them.  SYS:fbchurn and SYS:rtgmodes come from
# TOOLSBUILD (configured with -DAMINETXDUO_TESTS=ON).  The rounds then count
# httpd's traffic in bsdsocket.library as well.
#
# NOT COVERED: receiving UDP and an iperf server on the wire (the host cannot
# know when the guest listens).
#
# The card comes from tools/sana2-stage.sh, as in tests/tools/run-iperf.sh:
# the build's own anxnet.device for every board it covers.
#
# Output: one key=value line.  Exit 0 when the leg ran and wrote a profile.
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
RAW=""
TBUILD=""
HTTPD=0
while getopts "m:N:t:b:T:k:s:n:r:H" opt; do
    case "$opt" in
        m) MODEL="$OPTARG" ;;
        N) BOARD="$OPTARG" ;;
        t) TIMEOUT="$OPTARG" ;;
        b) BUILD="$OPTARG" ;;
        T) TBUILD="$OPTARG" ;;
        k) KB="$OPTARG" ;;
        s) TLSKB="$OPTARG" ;;
        n) ROUNDS="$OPTARG" ;;
        r) RAW="$OPTARG" ;;
        H) HTTPD=1 ;;
        *) sed -n '3,8p' "$0" >&2; exit 2 ;;
    esac
done
[ -n "$RAW" ] || { sed -n '3,8p' "$0" >&2; exit 2; }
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
grep -q '^AMINETXDUO_PGO:STRING=GENERATE$' "$BUILDDIR/CMakeCache.txt" || {
    echo "$BUILDDIR is not an AMINETXDUO_PGO=GENERATE build" >&2; exit 2; }
grep -q '^AMINETXDUO_PGO_OUT:STRING=SYS:anxpgo$' "$BUILDDIR/CMakeCache.txt" || {
    echo "$BUILDDIR must be configured with -DAMINETXDUO_PGO_OUT=SYS:anxpgo" >&2
    exit 2; }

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
PORT_WEB=$((PORT_BASE + 30))    # -H: the host end of the guest's httpd
GUEST_WEB=8080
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
P96DIR="${AMINETXDUO_P96_DIR:-$HOME/amiga-assets/p96}"
if [ "$HTTPD" = 1 ]; then
    for f in "$BUILDDIR/src/tools/httpd" "$TOOLSDIR/tests/perf/fbchurn" \
             "$TOOLSDIR/tests/perf/rtgmodes" \
             "$P96DIR/Libs/Picasso96API.library" "$P96DIR/Libs/Picasso96/rtg.library" \
             "$P96DIR/Libs/Picasso96/uaegfx.card" "$P96DIR/Devs/Monitors/Picasso96"; do
        [ -f "$f" ] || { echo "-H: missing $f" >&2; exit 2; }
    done
    command -v Xvfb >/dev/null 2>&1 || {
        echo "-H: no Xvfb, and the uaegfx board has no modes without a display" >&2
        exit 2; }
    # shellcheck source=tests/tools/wb31-sys.sh
    . "$ROOT/tests/tools/wb31-sys.sh"
    wb31_assemble "$ROOT/build/wb31-sys" || {
        echo "-H: no Workbench 3.1 drive for its libraries" >&2; exit 2; }
fi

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
WEBFILES=()
if [ "$HTTPD" = 1 ]; then
    # The instrumented httpd, the commands the load runs, its three pages,
    # and Picasso96 for the uaegfx board, as tests/tools/run-console.sh
    # stages it.  SYS:devs/Monitors/uaegfx is run as the first command.
    cp "$BUILDDIR/src/tools/httpd" "$STAGE/httpd"
    cp "$TOOLSDIR/tests/perf/fbchurn" "$STAGE/fbchurn"
    cp "$TOOLSDIR/tests/perf/rtgmodes" "$STAGE/rtgmodes"
    for p in shell console files; do
        cp "$ROOT/src/tools/web/$p.html" "$ROOT/src/tools/web/$p.html.gz" "$STAGE/"
        WEBFILES+=("$STAGE/$p.html" "$STAGE/$p.html.gz")
    done
    cp -R "$WB31_SYS/Libs/." "$STAGE/libs/"
    cp -R "$P96DIR/Libs/." "$STAGE/libs/"
    mkdir -p "$STAGE/devs/Monitors"
    cp "$P96DIR/Devs/Monitors/Picasso96" "$STAGE/devs/Monitors/uaegfx"
    python3 "$ROOT/tests/tools/rtg-monitor-icon.py" \
        "$STAGE/devs/Monitors/uaegfx.info" uaegfx
fi

KQ=$((KB / 4)); KS=$((KB / 16)); KH=$((KB / 2))
{
    [ "$HTTPD" = 0 ] || echo "SYS:devs/Monitors/uaegfx"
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
    # httpd in the foreground until pgo-httpd-load.py stops it.
    [ "$HTTPD" = 0 ] ||
        echo "SYS:httpd PORT $GUEST_WEB -T PAGE SYS:shell.html -C CONSOLEPAGE SYS:console.html -F FILEPAGE SYS:files.html"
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

EXTRA_FILES=()
LOAD_RESULT=none
if [ "$HTTPD" = 1 ]; then
    EXTRA_FILES=("$STAGE/httpd" "$STAGE/fbchurn" "$STAGE/rtgmodes" "${WEBFILES[@]}")
    # The board's modes come from the display, as in run-console.sh.
    XDISP=""
    for n in $(seq 150 209); do
        [ -e "/tmp/.X11-unix/X$n" ] || [ -e "/tmp/.X$n-lock" ] || { XDISP=":$n"; break; }
    done
    [ -n "$XDISP" ] || { echo "-H: no free X display in :150..:209" >&2; exit 2; }
    Xvfb "$XDISP" -screen 0 1280x1024x24 >/dev/null 2>&1 &
    PEER_PIDS+=("$!")
    export DISPLAY="$XDISP" SDL_VIDEODRIVER=x11
    export AMINETXDUO_AMIBERRY_EXTRA="slirp_redir=tcp:$PORT_WEB:$GUEST_WEB:$ADDRESS;cpu_24bit_addressing=no;gfxcard_size=8;rtg_modes=${AMINETXDUO_PGO_RTG_MODES:-0x202}"
fi

set +e
"$ROOT/tools/amiberry-run.sh" -N "$BOARD" -B slirp -m "$MODEL" -t "$TIMEOUT" \
    "$TOOLS/ToolsSmoke" "$STAGE/commands.txt" "$STAGE/devs" \
    "$STAGE/libs" "$STAGE/AddNetInterface" "$STAGE/iperf" "$STAGE/fetch" \
    "$STAGE/NetShutdown" "$STAGE/netstat" "$STAGE/nslookup" "$STAGE/env" \
    ${EXTRA_FILES[@]+"${EXTRA_FILES[@]}"} &
RUNNER=$!
if [ "$HTTPD" = 1 ]; then
    # httpd answers once the rounds are done.  The load ends with Ctrl-C to
    # httpd, and the guest goes on to NetShutdown.
    LOAD_RESULT=no_answer
    deadline=$((SECONDS + TIMEOUT))
    while [ "$SECONDS" -lt "$deadline" ] && kill -0 "$RUNNER" 2>/dev/null; do
        if [ "$(curl -s -m 3 -o /dev/null -w '%{http_code}' \
                "http://127.0.0.1:$PORT_WEB/api" 2>/dev/null)" = 200 ]; then
            python3 "$ROOT/tests/tools/pgo-httpd-load.py" 127.0.0.1 "$PORT_WEB" \
                > "$PEERLOG/httpd-load.out" 2>&1
            LOAD_RESULT=$(sed -n 's/^result=//p' "$PEERLOG/httpd-load.out" | tail -1)
            LOAD_RESULT=${LOAD_RESULT:-FAIL}
            break
        fi
        sleep 2
    done
fi
wait "$RUNNER"
RUN_RC=$?
set -e
stop_peers

# ----------------------------------------------------------------- collect ---

http_gets=$(grep -c '"GET /blob' "$PEERLOG/http.err" 2>/dev/null || true)
https_gets=$(grep -c '"GET /blobtls' "$PEERLOG/https.err" 2>/dev/null || true)
tcp_done=$(cat "$PEERLOG"/tcp-*.out 2>/dev/null | grep -c 'peer_role=serve' || true)
stopped=$(grep -ac '^Network stopped' "$HD/tools.txt" 2>/dev/null || true)
n=0; images=""
# One <image>.pgo per profiled image, read once here to prove it is whole.
rm -rf "$RAW"
if ls "$HD"/anxpgo/*.pgo >/dev/null 2>&1; then
    images=$(cd "$HD/anxpgo" && ls ./*.pgo | sed 's#^\./##; s#\.pgo$##' | tr '\n' ',' | sed 's/,$//')
    mkdir -p "$RAW"
    cp "$HD"/anxpgo/*.pgo "$RAW"/
    if python3 "$ROOT/tools/pgo-summary.py" --stream "$PEERLOG/leg.pgo" "$RAW" \
            > "$PEERLOG/summary.out"; then
        n=$(sed -n 's/^objects=\([0-9]*\) .*/\1/p' "$PEERLOG/summary.out")
    fi
fi
rc=0
[ "$RUN_RC" -eq 0 ] || rc=1
[ "${http_gets:-0}" -eq "$HTTP_WANT" ] || rc=1
[ "${tcp_done:-0}" -eq $((ROUNDS * 13)) ] || rc=1
[ "${stopped:-0}" -ge 1 ] || rc=1
[ -z "$TLSLIB" ] || [ "${https_gets:-0}" -eq "$ROUNDS" ] || rc=1
[ "${n:-0}" -gt 0 ] || rc=1
if [ "$HTTPD" = 1 ]; then
    [ "$LOAD_RESULT" = PASS ] || rc=1
    case ",$images," in *,httpd,*) ;; *) rc=1 ;; esac
fi
printf 'leg=%s:%s run_rc=%s http_gets=%s/%s https_gets=%s/%s tcp_uploads=%s/%s stack_stopped=%s httpd_load=%s rounds=%s kbytes=%s tls_kbytes=%s images=%s objects=%s wall_s=%s result=%s\n' \
       "$MODEL" "$BOARD" "$RUN_RC" "${http_gets:-0}" "$HTTP_WANT" "${https_gets:-0}" \
       "$([ -n "$TLSLIB" ] && echo "$ROUNDS" || echo 0)" "${tcp_done:-0}" $((ROUNDS * 13)) \
       "${stopped:-0}" "$LOAD_RESULT" "$ROUNDS" "$KB" "$TLSKB" "${images:-none}" "${n:-0}" \
       $(($(date +%s) - T_START)) "$([ $rc -eq 0 ] && echo ok || echo FAIL)"
exit $rc

#!/usr/bin/env bash
# Put `httpd` on the LAN under Amiberry, so that real WebDAV clients can be
# pointed at it.
# The a2065.device driver is not ours to ship: AMINETXDUO_A2065=<path>, or
# drop a copy in build/a2065.device.
#
# -A also turns on -T and -C and runs tests/tools/httpd-agent-check.py against
# the guest: discovery from / through /api, every endpoint, /screen.png
# decoded, a requester answered through /input.  It stages C:Version, C:Wait
# and C:RequestChoice from AMINETXDUO_WB_C (a Workbench C drawer; default the
# lab's Classic WB copy).  -R adds one real reboot through POST /reboot, with
# a file written just before it read back after it.  Output key=value, exit
# status that of the check.
#
# -P HOST runs the probes and the check from HOST over ssh.  A guest bridged
# with pcap answers the LAN but never the host whose interface it shares,
# which is every host Amiberry runs on here.
# SPDX-License-Identifier: MIT

set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
cd "$ROOT"

WINDOW=300
ADDRESS=192.168.1.240
NETMASK=255.255.255.0
GATEWAY=192.168.1.1
PORT=8080
MODEL=A1200
BACKEND=ens18
BUILD="${AMINETXDUO_BUILD:-build/cm}"

BOARD="${AMINETXDUO_HTTPD_BOARD:-a2065}"
IFDEVICE="${AMINETXDUO_IFDEVICE:-a2065.device}"

AGENT=0
AGENT_REBOOT=0
PEER="${AMINETXDUO_HTTPD_PEER:-}"
while getopts "t:a:p:b:B:m:g:N:ARP:" opt; do
    case "$opt" in
        P) PEER="$OPTARG" ;;
        A) AGENT=1 ;;
        R) AGENT=1; AGENT_REBOOT=1 ;;
        N) BOARD="$OPTARG" ;;
        t) WINDOW="$OPTARG" ;;
        a) ADDRESS="$OPTARG" ;;
        p) PORT="$OPTARG" ;;
        b) BUILD="$OPTARG" ;;
        B) BACKEND="$OPTARG" ;;
        m) MODEL="$OPTARG" ;;
        g) GATEWAY="$OPTARG" ;;
        *) echo "usage: $0 [-t seconds] [-a address] [-p port] [-b builddir] [-B backend] [-m model] [-A] [-R] [-P peer]" >&2; exit 2 ;;
    esac
done

TOOLS="$ROOT/$BUILD/src/tools"
BSD="$ROOT/$BUILD/src/bsdsocket/bsdsocket.library"
FILEPAGE="$ROOT/src/tools/web/files.html"
FILEPAGEGZ="$FILEPAGE.gz"

for f in "$TOOLS/httpd" "$BSD" "$FILEPAGE" "$FILEPAGEGZ"; do
    [ -f "$f" ] || { echo "missing $f, build the tree first" >&2; exit 2; }
done

A2065="${AMINETXDUO_A2065:-}"
if [ -z "$A2065" ]; then
    for candidate in "$ROOT/build/a2065.device" "$HOME/amiga-assets/devs/a2065.device"; do
        [ -f "$candidate" ] && { A2065="$candidate"; break; }
    done
fi
[ -n "$A2065" ] && [ -f "$A2065" ] || {
    echo "No a2065.device found.  Set AMINETXDUO_A2065=<path>." >&2
    exit 2
}

STAGE="$ROOT/build/httpd-stage"
rm -rf "$STAGE"
mkdir -p "$STAGE/libs" "$STAGE/Public/Docs" "$STAGE/Public/Empty Drawer"

cp -R "$ROOT/tests/netstack/devs" "$STAGE/devs"
cp "$A2065" "$STAGE/devs/Networks/a2065.device" 2>/dev/null || {
    mkdir -p "$STAGE/devs/Networks"
    cp "$A2065" "$STAGE/devs/Networks/a2065.device"
}
cp "$BSD" "$STAGE/libs/bsdsocket.library"

[ -z "${AMINETXDUO_EXTRA_DRIVER:-}" ] || {
    cp "$AMINETXDUO_EXTRA_DRIVER" "$STAGE/devs/Networks/$(basename "$AMINETXDUO_EXTRA_DRIVER")"
    cp "$AMINETXDUO_EXTRA_DRIVER" "$STAGE/devs/$(basename "$AMINETXDUO_EXTRA_DRIVER")"
}

cat > "$STAGE/devs/NetInterfaces/eth0" <<EOF
DEVICE=$IFDEVICE
UNIT=0
CONFIGURE=STATIC
ADDRESS=$ADDRESS
NETMASK=$NETMASK
GATEWAY=$GATEWAY
EOF

echo "Hello from an Amiga." > "$STAGE/Public/readme.txt"
echo "<html><body><h1>Amiga</h1></body></html>" > "$STAGE/Public/index.html"
echo "one two three" > "$STAGE/Public/My File [!].txt"
echo "in a drawer" > "$STAGE/Public/Docs/notes.txt"
: > "$STAGE/Public/empty.dat"
dd if=/dev/urandom of="$STAGE/Public/blob.bin" bs=1024 count=512 status=none

HTTPD_ARGS="PORT $PORT -F FILEPAGE=DH0:files.html TRACE"
EXTRA=()
if [ "$AGENT" = 1 ]; then
    WB_C="${AMINETXDUO_WB_C:-$HOME/amiga-assets/classicwb/snapshots/full/tree/C}"
    for f in Version Wait RequestChoice; do
        [ -f "$WB_C/$f" ] || { echo "missing $WB_C/$f: set AMINETXDUO_WB_C" >&2; exit 2; }
        EXTRA+=("$WB_C/$f")
    done
    EXTRA+=("$ROOT/src/tools/web/shell.html" "$ROOT/src/tools/web/console.html")
    HTTPD_ARGS="PORT $PORT -F FILEPAGE=DH0:files.html -T PAGE=DH0:shell.html -C CONSOLEPAGE=DH0:console.html"
fi

echo "==> serving every mounted volume on http://$ADDRESS:$PORT/ for ${WINDOW}s"
echo "==> file manager at http://$ADDRESS:$PORT/files"

export AMINETXDUO_RUN_TAG="${AMINETXDUO_RUN_TAG:-httpd}"
HD="$ROOT/build/amiberry-testhd-$AMINETXDUO_RUN_TAG"

set +e
"$ROOT/tools/amiberry-run.sh" -N "$BOARD" -B "$BACKEND" -m "$MODEL" -t "$WINDOW" \
    -I "$TOOLS/AddNetInterface" \
    -a "$HTTPD_ARGS" \
    "$TOOLS/httpd" "$STAGE/devs" "$STAGE/libs" "$STAGE/Public" \
    "$FILEPAGE" "$FILEPAGEGZ" ${EXTRA[@]+"${EXTRA[@]}"} &
RUNNER=$!
set -e

# curl from here, or from the peer.
probe() {
    if [ -n "$PEER" ]; then
        ssh -o BatchMode=yes "$PEER" curl -s -m 4 -o /dev/null -w '%{http_code}' "$1" 2>/dev/null
    else
        curl -s -m 4 -o /dev/null -w '%{http_code}' "$1" 2>/dev/null
    fi
}

ANSWERED=no
for _ in $(seq 1 "$((WINDOW / 2))"); do
    sleep 2
    kill -0 "$RUNNER" 2>/dev/null || break
    if probe "http://$ADDRESS:$PORT/" | grep -q '^200$' &&
       probe "http://$ADDRESS:$PORT/files" | grep -q '^200$'; then
        ANSWERED=yes
        break
    fi
done

if [ "$ANSWERED" = yes ]; then
    echo "==> the guest answered GET / and GET /files from this host"
    got=$(probe "http://$ADDRESS:$PORT/files" || true)
    [ "$got" = 200 ] || {
        echo "!! GET /files answered ${got:-nothing}" >&2
        ANSWERED=no
    }
    echo "==> point a client at http://$ADDRESS:$PORT/ now; DH0: is /DH0/"
    if [ "$AGENT" = 1 ]; then
        AGENT_OUT="$ROOT/build/httpd-agent-out"
        set +e
        REBOOT_ARG=()
        [ "$AGENT_REBOOT" = 0 ] || REBOOT_ARG=(--reboot)
        if [ -n "$PEER" ]; then
            # The checker and the client it calls, under ~/ai on the peer.
            PEER_DIR="ai/httpd-agent-check-$AMINETXDUO_RUN_TAG"
            ssh -o BatchMode=yes "$PEER" mkdir -p "$PEER_DIR/tools" "$PEER_DIR/tests/tools"
            scp -q "$ROOT/tools/amiga" "$PEER:$PEER_DIR/tools/amiga"
            scp -q "$ROOT/tests/tools/httpd-agent-check.py" "$PEER:$PEER_DIR/tests/tools/"
            ssh -o BatchMode=yes "$PEER" python3 "$PEER_DIR/tests/tools/httpd-agent-check.py" \
                "$ADDRESS" "$PORT" "$PEER_DIR/out" ${REBOOT_ARG[@]+"${REBOOT_ARG[@]}"}
            AGENT_RC=$?
            mkdir -p "$AGENT_OUT"
            scp -q "$PEER:$PEER_DIR/out/*" "$AGENT_OUT/" 2>/dev/null
            ssh -o BatchMode=yes "$PEER" rm -rf "$PEER_DIR"
        else
            python3 "$ROOT/tests/tools/httpd-agent-check.py" "$ADDRESS" "$PORT" \
                "$AGENT_OUT" ${REBOOT_ARG[@]+"${REBOOT_ARG[@]}"}
            AGENT_RC=$?
        fi
        set -e
        echo "agent_check_rc=$AGENT_RC"
        echo "agent_check_out=$AGENT_OUT"
        [ "$AGENT_RC" = 0 ] || ANSWERED=no
    fi
else
    echo "!! the guest never answered from this host" >&2
fi

wait "$RUNNER" 2>/dev/null || true

echo
echo "===================== what the clients sent ====================="
if [ -f "$HD/stdout.txt" ]; then
    cat "$HD/stdout.txt"
else
    echo "(the guest wrote no stdout.txt)"
fi
echo "================================================================="

[ "$ANSWERED" = yes ] || exit 1

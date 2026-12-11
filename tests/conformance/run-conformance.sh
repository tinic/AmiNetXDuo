#!/usr/bin/env bash
#
# Run the bsdsocktest conformance suite against our bsdsocket.library.
#
#   tests/conformance/run-conformance.sh [-m MODEL] [-c CPU] [-t SECONDS]
#                                        [-T TAG] [-a "SUITE ARGS"] [-p] [-b BUILDDIR] [-H user@peer]
#
# SPDX-License-Identifier: MIT

set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
MODEL=A1200
TIMEOUT=600
CPU=""
TAG="${AMINETXDUO_RUN_TAG:-conformance}"
ARGS="NOPAGE"
PROBE=0
PEER=""

while getopts "H:m:c:t:T:a:b:p" opt; do
    case "$opt" in
        H) PEER="$OPTARG" ;;
        m) MODEL="$OPTARG" ;;
        c) CPU="$OPTARG" ;;
        t) TIMEOUT="$OPTARG" ;;
        T) TAG="$OPTARG" ;;
        a) ARGS="$OPTARG" ;;
        b) AMINETXDUO_BUILD="$OPTARG" ;;
        p) PROBE=1 ;;
        *) echo "usage: $0 [-m model] [-c cpu] [-t secs] [-T tag] [-a args]" \
                "[-b builddir] [-p] [-H user@peer]" >&2
           exit 2 ;;
    esac
done

SUITE="$ROOT/build/bsdsocktest/bsdsocktest"
LAUNCHER="$ROOT/build/bsdsocktest/conf_launcher"
BUILD="${AMINETXDUO_BUILD:-build/cm}"
BSD="$ROOT/$BUILD/src/bsdsocket/bsdsocket.library"
UG="$ROOT/$BUILD/src/usergroup/usergroup.library"

for f in "$SUITE" "$LAUNCHER"; do
    [ -f "$f" ] || { echo "missing $f, run tests/conformance/build.sh" >&2; exit 2; }
done
for f in "$BSD" "$UG"; do
    [ -f "$f" ] || { echo "missing $f, build bsdsocket_library usergroup_library" >&2; exit 2; }
done

A2065="${AMINETXDUO_A2065:-}"
if [ -z "$A2065" ]; then
    for candidate in \
        "$ROOT/build/a2065.device" \
        "$HOME/amiga-os-src/os-source/other_networking/sana2/bin/devs/a2065.device"
    do
        [ -f "$candidate" ] && { A2065="$candidate"; break; }
    done
fi
[ -n "$A2065" ] && [ -f "$A2065" ] || {
    echo "No a2065.device found. Set AMINETXDUO_A2065=<path>." >&2
    exit 2
}

# The bridged guest cannot reach the emulator host. Run the pinned helper
# on the peer and only stop the process from this particular invocation.
if [ -n "$PEER" ]; then
    nic=${AMINETXDUO_AMIBERRY_BACKEND:?set the lab bridge interface}
    peer_ssh() { ssh -4 -o BatchMode=yes -o ConnectTimeout=10 "$PEER" "$@"; }
    addr=$(peer_ssh 'printf "%s\\n" "$SSH_CONNECTION"' | awk 'NR==1 {print $3}')
    [[ $addr =~ ^[0-9]+(\.[0-9]+){3}$ ]] &&
        ip -4 route get "$addr" | grep -Fq "dev $nic " ||
        { echo "conformance=FAIL peer_not_on_bridge"; exit 2; }
    dir=$(peer_ssh 'mktemp -d /tmp/bsdsocktest.XXXXXXXX')
    [[ $dir =~ ^/tmp/bsdsocktest\.[a-zA-Z0-9]+$ ]] || exit 2
    cleanup_helper() {
        peer_ssh "cd '$dir' || exit 1
            if test -s pid; then
                pid=\$(cat pid)
                if grep -Fq '$dir/helper.py' /proc/\$pid/cmdline 2>/dev/null; then
                    kill \"\$pid\" || exit 1
                fi
            fi
            rm -f helper.py pid log && rmdir '$dir'" || echo "helper cleanup failed" >&2
    }
    trap cleanup_helper EXIT
    peer_ssh "cd '$dir' && cat >helper.py" < "$ROOT/third_party/bsdsocktest/host/bsdsocktest_helper.py"
    peer_ssh "cd '$dir' || exit 1
        nohup timeout $((TIMEOUT + 90)) python3 '$dir/helper.py' --bind '$addr' >log 2>&1 </dev/null &
        echo \$! >pid
        for i in 1 2 3 4 5; do
            sleep 1
            kill -0 \$! 2>/dev/null || break
            grep -q 'Listening on' log && exit 0
        done
        cat log >&2; exit 1"
    ARGS="HOST $addr NOPAGE"
    export AMINETXDUO_CONF_EXPECTED=142
fi

STAGE="$ROOT/build/conf-stage-$TAG"
rm -rf "$STAGE"
mkdir -p "$STAGE/libs"
cp -R "$ROOT/tests/netstack/devs" "$STAGE/devs"
cp "$A2065" "$STAGE/devs/a2065.device"
cp "$BSD" "$STAGE/libs/bsdsocket.library"
cp "$UG"  "$STAGE/libs/usergroup.library"
cp "$SUITE" "$STAGE/bsdsocktest"
printf '%s\n' "$ARGS" > "$STAGE/conf-args"

export AMINETXDUO_RUN_TAG="$TAG"

set +e
if [ "$PROBE" = "1" ]; then
    "$ROOT/tools/amiberry-run.sh" -N a2065 -m "$MODEL" ${CPU:+-c "$CPU"} -t "$TIMEOUT" \
        -I "$ROOT/$BUILD/src/tools/AddNetInterface" \
        "$ROOT/build/bsdsocktest/conf_probe" "$STAGE/devs" "$STAGE/libs"
    status=$?
    set -e
    exit "$status"
fi
"$ROOT/tools/amiberry-run.sh" -N a2065 -m "$MODEL" ${CPU:+-c "$CPU"} -t "$TIMEOUT" \
    -I "$ROOT/$BUILD/src/tools/AddNetInterface" \
    "$LAUNCHER" "$STAGE/devs" "$STAGE/libs" "$STAGE/bsdsocktest" \
    "$STAGE/conf-args"
status=$?
set -e

# ---- which library actually answered -------------------------------------
echo "---- stack under test ----"
ident=$(grep -m1 "^# bsdsocket.library:" \
        "$ROOT/build/amiberry-testhd-$TAG/bsdsocktest.log" 2>/dev/null || true)
case "$ident" in
    *AmiNetXDuo*)
        echo "$ident  (ours)"
        ;;
    "")
        echo "!! no stack identification in the TAP log, so nothing says which" >&2
        echo "!! library answered and the results cannot be attributed." >&2
        echo "conformance: NOT MEASURED (no stack identification)" >&2
        exit 3
        ;;
    *)
        echo "!! $ident" >&2
        echo "!! That is NOT our library. Whatever the suite reported, it" >&2
        echo "!! reported it about somebody else's stack." >&2
        echo "conformance: NOT MEASURED (a foreign bsdsocket.library answered)" >&2
        exit 3
        ;;
esac

# ---- the TAP log is the result -------------------------------------------
. "$ROOT/tests/conformance/tap-verdict.sh"

tap_verdict "$ROOT/build/amiberry-testhd-$TAG/bsdsocktest.log" "$status"
exit $?

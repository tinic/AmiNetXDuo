#!/usr/bin/env bash
# A shutdown-only transcript cannot satisfy the whole-table minimum.
# Test the real scorer with a stub launcher and no licensed files.
# SPDX-License-Identifier: MIT
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cd "$d"
mkdir -p tests/{tools,netstack/devs/{NetInterfaces,Internet}} tools \
    build/cm/{src/{tools,bsdsocket},tests/tools} build/amiberry-testhd-apidrill
cp "$root/tests/tools/run-apidrill.sh" tests/tools/
cp "$root/tools/test-verdict.sh" tools/
touch build/a2065.device build/cm/src/tools/{ToolsSmoke,NetShutdown} \
    build/cm/src/bsdsocket/bsdsocket.library build/cm/tests/tools/ApiDrill
echo 'sana2_stage() { :; }' > tools/sana2-stage.sh
printf '#!/bin/sh\nexit 0\n' > tools/amiberry-run.sh
chmod +x tools/amiberry-run.sh
export AMINETXDUO_APIDRILL_ONLY=shutdown AMINETXDUO_RUN_TAG=apidrill
export AMINETXDUO_A2065="$d/build/a2065.device"
cat > fixture <<'TAP'
===== SYS:ApiDrill ONLY shutdown
V -1 !noise64 v0 it=64 rc=0 bytes=0 total=0 task=0 pool=0
V -2 !noise16 v0 it=16 rc=0 bytes=0 total=0 task=0 pool=0
V -3 !close v0 it=64 rc=0 bytes=0 total=0 task=0 pool=0
V 13 shutdown v0 it=64 rc=-1 bytes=0 total=0 task=0 pool=0
V 13 shutdown v1 it=64 rc=-1 bytes=0 total=0 task=0 pool=0
covered: 1 of 150 vectors, 0 uncovered, 5 variants run
ApiDrill: 46 checks, 0 failures
TAP
verify() {
    local rc=0
    sed "$1" fixture > build/amiberry-testhd-apidrill/tools.txt
    tests/tools/run-apidrill.sh -N a2065 -B fake -b build/cm >out 2>&1 || rc=$?
    if [ "$rc" != "$2" ]; then cat out; exit 1; fi
}
verify 's/task=0/task=0/' 0
grep -qx CONFIGURE6=OFF build/apidrill-stage/devs/NetInterfaces/eth0
verify '/!close/d' 1
verify '/shutdown v1/d' 1
verify '/shutdown v0/s/total=0/total=8/' 1
verify '/shutdown v0/s/task=0/task=1/' 1
verify 's/46 checks/45 checks/' 1
verify 's/0 failures/1 failures/' 1
echo 'apidrill-verdict-selftest: 7 cases, 0 wrong'

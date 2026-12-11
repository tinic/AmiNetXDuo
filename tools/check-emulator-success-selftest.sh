#!/usr/bin/env bash
# No ROM or GitHub account required.
# SPDX-License-Identifier: MIT
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export PATH="$tmp:$PATH"
export SHA=0123456789abcdef0123456789abcdef01234567
export HASH=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef
cat > "$tmp/gh" <<'GH'
#!/usr/bin/env bash
case "$1 $2" in
  "run list")
    echo "[{\"databaseId\":20,\"attempt\":1,\"headSha\":\"${HEAD_SHA:-$SHA}\",\"event\":\"schedule\",\"status\":\"completed\",\"conclusion\":\"${RESULT:-success}\"}]" ;;
  api*/10/artifacts*)
    echo "{\"artifacts\":[{\"name\":\"release-candidate-$SHA\",\"id\":42,\"digest\":\"sha256:$HASH\",\"expired\":false}]}" ;;
  api*/20/jobs*)
    printf '{"jobs":['
    sep=''
    for name in Amiberry 'Release archive' 'Updater recovery'; do
      result=success
      if [ "$name" = "${SKIPPED:-}" ]; then result=skipped; fi
      printf '%s{"name":"%s on Kickstart 3.1 (self-hosted)","conclusion":"%s"}' "$sep" "$name" "$result"
      sep=,
    done
    echo ']}' ;;
  api*/20/artifacts*)
    echo "{\"artifacts\":[{\"name\":\"emulator-tested-${ATTEMPT:-1}-${ART:-42}-${DIGEST:-$HASH}\",\"expired\":${EXPIRED:-false}}]}" ;;
  *) exit 2 ;;
esac
GH
chmod +x "$tmp/gh"
check() {
    local rc=0
    "$here/check-emulator-success.sh" "$SHA" 10 >"$tmp/out" 2>&1 || rc=$?
    if [ "$rc" != "$1" ] || ! grep -q "$2" "$tmp/out"; then
        cat "$tmp/out"
        echo "expected $2 with exit $1" >&2
        exit 1
    fi
}
check 0 "artifact=42-$HASH"
HEAD_SHA=wrong check 1 latest_run_not_green
RESULT=failure check 1 latest_run_not_green
for job in Amiberry 'Release archive' 'Updater recovery'; do
    SKIPPED="$job" check 1 missing_required_job
done
EXPIRED=true check 1 candidate_not_tested
ART=43 check 1 candidate_not_tested
ATTEMPT=2 check 1 candidate_not_tested
DIGEST=wrong check 1 candidate_not_tested
echo 'emulator gate: 10 cases passed'

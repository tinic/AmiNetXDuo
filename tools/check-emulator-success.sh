#!/usr/bin/env bash
# Require the latest main Emulator verdict for the exact CI artifact.
# Artifact IDs are immutable. A new upload on the same SHA needs a new test.
# SPDX-License-Identifier: MIT
set -euo pipefail

sha=${1:?source SHA}
ci=${2:?CI run ID}
[[ $sha =~ ^[0-9a-f]{40}$ && $ci =~ ^[0-9]+$ ]] || exit 2
fail() { echo "emulator_success=FAIL sha=$sha reason=$1" >&2; exit 1; }
api() { gh api "repos/{owner}/{repo}/actions/runs/$1"; }

identity=$(api "$ci/artifacts?per_page=100" |
    jq -er --arg name "release-candidate-$sha" '
      [.artifacts[] | select(.name == $name and .expired == false)] |
      select(length == 1) | .[0] |
      select((.id|type) == "number" and (.digest|test("^sha256:[a-f0-9]{64}$"))) |
      "\(.id)-\(.digest[7:])"') || fail candidate_missing

run=$(gh run list --workflow emulator.yml --branch main --commit "$sha" \
    --limit 1 --json databaseId,attempt,headSha,event,conclusion,status |
    jq -er --arg sha "$sha" '.[0] | select(.headSha == $sha and
       (.event == "schedule" or .event == "workflow_dispatch") and
       .status == "completed" and .conclusion == "success") |
       "\(.databaseId) \(.attempt)"') || fail latest_run_not_green
read -r id attempt <<< "$run"
[[ $id =~ ^[0-9]+$ && $attempt =~ ^[0-9]+$ ]] || fail invalid_run
api "$id/jobs?per_page=100" | jq -e '
    [.jobs[] | select(.conclusion == "success") | .name] as $ok |
    (["Amiberry on Kickstart 3.1 (self-hosted)",
      "Release archive on Kickstart 3.1 (self-hosted)",
      "Updater recovery on Kickstart 3.1 (self-hosted)"] - $ok) == []' >/dev/null ||
    fail missing_required_job
proof="emulator-tested-$attempt-$identity"
api "$id/artifacts?per_page=100" | jq -e --arg proof "$proof" '
    [.artifacts[] | select(.name == $proof and .expired == false)] | length == 1' >/dev/null ||
    fail candidate_not_tested
echo "emulator_success=PASS sha=$sha run=$id attempt=$attempt artifact=$identity"

#!/usr/bin/env bash
# Build and verify the canonical release candidate for the current commit.
# CI runs this once; release.yml promotes the resulting immutable artifact.
# SPDX-License-Identifier: MIT

set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$ROOT"

# AMINETXDUO_UPDATE_TEST_KEY=ON is for tests/updater/make-releases.sh only:
# UpdateAmiNetXDuo then trusts the committed TEST key and nothing else.  It
# is recorded in release-candidate.txt, and check-release-candidate.sh
# refuses a candidate built with it.  Passed as OFF too, so that a cached ON
# in a build directory does not survive into a release.
UPDATE_TEST_KEY="${AMINETXDUO_UPDATE_TEST_KEY:-OFF}"
case "$UPDATE_TEST_KEY" in
    ON|OFF) ;;
    *) echo "release_candidate=FAIL update_test_key=$UPDATE_TEST_KEY" >&2; exit 1 ;;
esac
KEY_OPT="-DAMINETXDUO_UPDATE_TEST_KEY=$UPDATE_TEST_KEY"

cmake --preset default -B build/release "$KEY_OPT"
cmake --build build/release --parallel --target release_payload

cmake --preset minimal -B build/release-minimal "$KEY_OPT"
cmake --build build/release-minimal --parallel --target release_libraries

cmake --preset micro -B build/release-micro "$KEY_OPT"
cmake --build build/release-micro --parallel --target release_libraries

# fat carries its own drivers and commands, so the whole payload.
cmake --preset fat -B build/release-fat "$KEY_OPT"
# Release candidates must use the committed training for all four images.
# The release_payload dependency pgo_check verifies actual GCC profile use.
grep -qx 'AMINETXDUO_PGO:STRING=USE' build/release-fat/CMakeCache.txt &&
    grep -qx 'AMINETXDUO_PGO_DIR:PATH=' build/release-fat/CMakeCache.txt &&
    grep -qx 'images=anxnet,bsdsocket,httpd,tls' pgo/fat/profile.txt || {
    echo "release_candidate=FAIL missing_or_overridden_fat_profile" >&2
    exit 1
}
cmake --build build/release-fat --parallel --target release_payload

AMINETXDUO_CLIENT_ANY=1 AMIGA_CLIENT_ARCH=-m68000 \
    clients/dropbear/build.sh -b build/ssh

# C/fat's ssh, scp and scp-runner, at the fat drawer's CPU.
AMINETXDUO_CLIENT_ANY=1 AMIGA_CLIENT_ARCH=-m68020-60 \
    clients/dropbear/build.sh -b build/ssh-fat

AMINETXDUO_SSH=build/ssh/dbclient \
AMINETXDUO_SCP=build/ssh/scp \
AMINETXDUO_SCP_RUNNER=build/ssh/scp-runner \
AMINETXDUO_SSH_FAT=build/ssh-fat/dbclient \
AMINETXDUO_SCP_FAT=build/ssh-fat/scp \
AMINETXDUO_SCP_RUNNER_FAT=build/ssh-fat/scp-runner \
AMINETXDUO_DIST_NO_BUILD=1 \
    dist/make-dist.sh -b build/release

# Ensure the staged files are the outputs that passed pgo_check.
for pair in bsdsocket/bsdsocket.library:Libs/fat/bsdsocket.library \
            tlslib/tls.library:Libs/fat/tls.library \
            netdev/anxnet.device:Devs/Networks/fat/anxnet.device \
            tools/httpd:C/fat/httpd; do
    cmp "build/release-fat/src/${pair%:*}" "build/dist/AmiNetXDuo/${pair#*:}" || {
        echo "release_candidate=FAIL fat_image=${pair#*:}" >&2
        exit 1
    }
done

for path in \
    C/ssh C/scp C/scp-runner Installer \
    Docs/AmiNetXDuo.guide Docs/AmiNetXDuo.guide.info \
    Libs/bsdsocket.library Libs/tls.library Codesets/codesets.library \
    Libs/minimal/bsdsocket.library Libs/micro/bsdsocket.library \
    Libs/fat/bsdsocket.library Libs/fat/tls.library \
    Devs/Networks/micro/anxnet.device Devs/Networks/micro/anxgenet.device \
    Devs/Networks/micro/anxwifipi.device \
    Devs/Networks/fat/anxnet.device C/fat/AddNetInterface \
    C/fat/ssh C/fat/scp C/fat/scp-runner \
    Flavours/full Flavours/fat Flavours/minimal Flavours/micro; do
    [ -f "build/dist/AmiNetXDuo/$path" ] || {
        echo "release_candidate=FAIL missing=$path" >&2
        exit 1
    }
done

[ ! -e build/dist/AmiNetXDuo/Libs/minimal/tls.library ] || {
    echo "release_candidate=FAIL unexpected=Libs/minimal/tls.library" >&2
    exit 1
}

hidden=$(find build/dist/AmiNetXDuo -type f -name '.*' -print -quit)
[ -z "$hidden" ] || {
    echo "release_candidate=FAIL hidden_file=$hidden" >&2
    exit 1
}

tools/check-changelog-prose.sh

archive=$(find build/dist -maxdepth 1 -type f -name 'AmiNetXDuo-*.lha' -print)
[ "$(printf '%s\n' "$archive" | sed '/^$/d' | wc -l | tr -d ' ')" = 1 ] || {
    echo "release_candidate=FAIL expected_one_archive" >&2
    printf '%s\n' "$archive" >&2
    exit 1
}

# The update containers and the unsigned update.manifest, in update/ so no
# *.lha glob over the candidate picks a container for the archive.
# AMINETXDUO_CERTIFICATES_PREV is the previous release's trust store (see the
# script); without it, the pin this tree ships.
SOURCE_DATE_EPOCH=$(git log -1 --format=%ct HEAD) \
    tools/make-update-manifest.sh \
        -p "${AMINETXDUO_CERTIFICATES_PREV:-third_party/cacert/certificates.sha256}" \
        build/dist

hash_file() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1" | cut -d' ' -f1
    else
        shasum -a 256 "$1" | cut -d' ' -f1
    fi
}

manifest=build/dist/release-candidate.txt
{
    echo "source_sha=$(git rev-parse HEAD)"
    echo "version=$(tools/version.sh --product)"
    echo "compound_version=$(tools/version.sh --compound)"
    echo "toolchain_sha=$(tools/fetch-toolchain.sh --print-sha)"
    echo "fat_profile_sha256=$(hash_file pgo/fat/profile.pgo)"
    echo "archive=$(basename "$archive")"
    echo "archive_sha256=$(hash_file "$archive")"
    for f in full fat minimal micro; do
        echo "flavour_$f=$(hash_file "build/dist/AmiNetXDuo/Flavours/$f")"
    done
    echo "update_manifest_sha256=$(hash_file build/dist/update/update.manifest)"
    echo "update_test_key=$UPDATE_TEST_KEY"
    for f in full fat minimal micro; do
        c="AmiNetXDuo-$(tools/version.sh --product)-$f.update.lha"
        echo "update_$f=$c"
        echo "update_${f}_sha256=$(hash_file "build/dist/update/$c")"
    done
} > "$manifest"

echo "release_candidate=PASS archive=$(basename "$archive") sha256=$(hash_file "$archive")"

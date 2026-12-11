#!/usr/bin/env bash
#
# Build the AmiNetXDuo distribution archive.
#
#   dist/make-dist.sh [-b BUILDDIR] [-v VERSION] [-o OUTDIR]
#
# Produces, in OUTDIR (default build/dist):
#
#   AmiNetXDuo-<version>.lha   the archive, in the conventional layout
#   AmiNetXDuo/                the same tree unpacked, for inspection
#
# The version comes from tools/version.sh.  -v overrides the product part for a
# test build; there is deliberately no way to override the NetX Duo part,
# because it describes what is in the archive.
#
# A real `lha a` is used when one is on the PATH; the dist/lhapack.py fallback
# is uncompressed, so build the upload on a machine with a proper archiver.
#
# SPDX-License-Identifier: MIT

set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
BUILD="${AMINETXDUO_BUILD:-build/cm}"
OUTDIR="$ROOT/build/dist"
VERSION="$("$ROOT/tools/version.sh" --product)"

while getopts "b:v:o:" opt; do
    case "$opt" in
        b) BUILD="$OPTARG" ;;
        v) VERSION="$OPTARG" ;;
        o) OUTDIR="$OPTARG" ;;
        *) echo "usage: $0 [-b builddir] [-v version] [-o outdir]" >&2
           exit 2 ;;
    esac
done

case "$BUILD" in
    /*) ;;
    *) BUILD="$ROOT/$BUILD" ;;
esac

INSTALL="$ROOT/install"
TREE="$OUTDIR/AmiNetXDuo"

# tools/version.sh checks the recorded NetX Duo version against the submodule
# and exits nonzero if they have drifted, so a stale label cannot be packed.
NETXDUO_VERSION=$("$ROOT/tools/version.sh" --netxduo)
THREADX_VERSION=$("$ROOT/tools/version.sh" --threadx)
VERSION_FIELD="$VERSION (NetX Duo $NETXDUO_VERSION, ThreadX $THREADX_VERSION)"

# ------------------------------------------------------------- ingredients --

need() {
    [ -f "$1" ] || {
        echo "missing: $1" >&2
        echo "  build it first:  cmake --build $BUILD --parallel" >&2
        exit 2
    }
}

LIBS=(bsdsocket usergroup)

# SANA-II drivers, DEVS:Networks/.  From the same build as the libraries and
# commands: this is interrupt-level packet handling, not a shell command whose
# hot work happens inside a library.
#
# Install-AmiNetXDuo installs it, into DEVS:Networks/.  It did not for a long
# time, and a machine therefore kept whatever driver it already had through
# every reinstall; install/test/run-workbench.sh now asserts the installed copy
# byte for byte against the one packed here, so the two cannot drift apart
# again in silence.
DEVICES=(netdev/anxnet netdev/anxgenet wifipi/anxwifipi)
# anxzz9000.device ships only from a build configured -DAMINETXDUO_ZZ9000=ON
# (CMakeLists.txt says why it is off); the Installer treats it as optional.
if grep -q '^AMINETXDUO_ZZ9000:BOOL=ON$' "$BUILD/CMakeCache.txt" 2>/dev/null; then
    DEVICES+=(netdev/anxzz9000)
fi
CMDS=(AddNetInterface NetSetup NetPrefs NetMeter NetSwitch NetEnv NetWireless NetWirelessPrefs Online Offline ShowNetStatus ShowNetServices
      ping netstat host hostname
      nslookup arp fetch nc telnet NetTrace NetCapture sntp traceroute tftp
      whois httpd
      iperf
      CheckNetConfig CheckNetDevice CreateAmiNetXDuoStatusReport
      GetNetStatus NetShutdown SyncReboot UpdateAmiNetXDuo RemoveNetInterface
      ConfigureNetInterface
      AddNetRoute DeleteNetRoute
      NetDevStats
      ShowTasks WatchTasks)   # these two from third_party/shelltools

# ------------------------------------------------------------- the builds --
#
# ONE ARCHIVE, ONE SET OF BINARIES.  There is no CPU in here and the installer
# does not ask: every library, device and command is built -m68000 and picks
# its own inner loops from SysBase->AttnFlags at init (src/net68k/n68k_cpu.c,
# src/crypto68k/c68k_cpu.c).
#
# minimal is the same stack with IPv6, mDNS, the packet filter, TLS, IPv4
# multicast, the ARexx host and the TCP: handler compiled out.  It is a FEATURE
# choice and not a CPU one, and its build directory is derived from -b so it
# cannot be pointed at a tree from a different commit by accident.
MINIMAL_BUILD="${AMINETXDUO_BUILD_MINIMAL:-$BUILD-minimal}"
case "$MINIMAL_BUILD" in /*) ;; *) MINIMAL_BUILD="$ROOT/$MINIMAL_BUILD" ;; esac

# AMINETXDUO_DIST_NO_MINIMAL=1 packs the full build alone, for a test archive
# from one build tree.  A RELEASE must not set it.
WANT_MINIMAL=1
[ -z "${AMINETXDUO_DIST_NO_MINIMAL:-}" ] || WANT_MINIMAL=0

# micro is the floor: minimal again with getaddrinfo/getnameinfo, the less-used
# public administration vectors, OOB, ancillary data, route and
# address-allocation calls and NetX's error checking compiled out as well.  It
# retains the private status/control vectors used by the shipped interface
# tools, plus DHCP, raw sockets and the classic resolver.  The Installer offers
# it as the third profile and installs this drawer when selected.
MICRO_BUILD="${AMINETXDUO_BUILD_MICRO:-$BUILD-micro}"
case "$MICRO_BUILD" in /*) ;; *) MICRO_BUILD="$ROOT/$MICRO_BUILD" ;; esac

# AMINETXDUO_DIST_NO_MICRO=1 leaves it out, for a test archive from one tree.
WANT_MICRO=1
[ -z "${AMINETXDUO_DIST_NO_MICRO:-}" ] || WANT_MICRO=0

# fat is the full stack at -O2 for 68020 and up (CMakePresets.json `fat`).
# Like micro it carries its own drivers; fat also carries its own commands
# because the CPU and level change those too: Libs/fat, Devs/Networks/fat, C/fat.
FAT_BUILD="${AMINETXDUO_BUILD_FAT:-$BUILD-fat}"
case "$FAT_BUILD" in /*) ;; *) FAT_BUILD="$ROOT/$FAT_BUILD" ;; esac

# AMINETXDUO_DIST_NO_FAT=1 leaves it out, for a test archive from one tree.
WANT_FAT=1
[ -z "${AMINETXDUO_DIST_NO_FAT:-}" ] || WANT_FAT=0

# The nine the release workflow turns off or pins for the floor drawer.  Kept
# here so a hand-run of this script produces the same minimal library CI does;
# the workflow's own copy at .github/workflows/release.yml:258 is the other
# one, and tools/ci.sh:104 is the third, and they have to agree.
#
# They did not.  This list carried seven while release.yml and ci.sh both
# carried nine -- MAX_INTERFACES and TCP_SYNCACHE were missing here -- so a
# hand-run that let this script configure build/release-minimal itself built a
# DIFFERENT library from the one that ships.  check-shipping-config.sh compares
# release.yml against ci.sh and cannot see this file, which is why it went
# unnoticed; it reads this list too now.
# FROM CMakePresets.json, not written out again here.  These two lists used to
# be hand-copied from tools/ci.sh, and .github/workflows/release.yml had a
# third copy that nobody compared -- which is why 0.26.6 failed at this step
# with `missing build: build/release-micro`.
MINIMAL_OPTIONS="$("$ROOT/tools/preset-options.sh" minimal)"

# The micro arm, from tools/ci.sh.  Same three-way agreement as the list above:
# this copy exists so a hand-run builds the library CI builds.
MICRO_OPTIONS="$("$ROOT/tools/preset-options.sh" micro)"

FAT_OPTIONS="$("$ROOT/tools/preset-options.sh" fat)"

BUILDS=("$BUILD")
[ "$WANT_MINIMAL" = "0" ] || BUILDS+=("$MINIMAL_BUILD")
[ "$WANT_MICRO" = "0" ]   || BUILDS+=("$MICRO_BUILD")
[ "$WANT_FAT" = "0" ]     || BUILDS+=("$FAT_BUILD")

# WHAT IS IN THE TREE IS WHAT GETS PACKED, so check that it is the build that
# runs everywhere.  A build directory configured before the default changed --
# or by hand for a measurement -- still has AMINETXDUO_CPU=68020 in its cache,
# CMake keeps a cached value across a reconfigure, and the result is an archive
# that promises every 68k and contains a library that stops a 68000 on an
# illegal instruction.  That happened here once, and nothing said a word: the
# libraries were the right size for what they were and the wrong thing entirely.
cpu_of() {
    sed -n 's/^AMINETXDUO_CPU:STRING=//p' "$1/CMakeCache.txt" 2>/dev/null
}

lto_of() {
    sed -n 's/^AMINETXDUO_LTO:BOOL=//p' "$1/CMakeCache.txt" 2>/dev/null
}

# The Release C flags, not a grep of the whole cache: the option's own help
# text contains the string "-flto" whether it is ON or OFF, so a bare grep
# says yes on a build that has none.
flto_in() {
    sed -n 's/^CMAKE_C_FLAGS_RELEASE:STRING=//p' "$1/CMakeCache.txt" 2>/dev/null \
        | grep -q -- '-flto' && echo yes || echo no
}

# A missing build is built, not reported, and AN EXISTING TREE IS BUILT TOO:
# the `need` checks below assert only that a library EXISTS and that its CPU
# cache entry matches, both of which are true of a stale one, so without the
# second cmake call an archive need not correspond to its source.
# AMINETXDUO_DIST_NO_BUILD=1 reports instead of building -- CI sets it, because
# there a missing tree means the build stage did not run.
for b in "${BUILDS[@]}"; do
    if [ ! -d "$b" ]; then
        if [ -n "${AMINETXDUO_DIST_NO_BUILD:-}" ]; then
            echo "missing build: $b" >&2
            echo "  cmake -S . -B $b -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-m68k-amigaos.cmake \\" >&2
            echo "        -DCMAKE_BUILD_TYPE=Release" >&2
            echo "  cmake --build $b --parallel" >&2
            exit 2
        fi

        cpu_flag=-DAMINETXDUO_CPU=any
        min_flags=
        [ "$b" != "$MINIMAL_BUILD" ] || min_flags="$MINIMAL_OPTIONS"
        [ "$b" != "$MICRO_BUILD" ]   || min_flags="$MICRO_OPTIONS"
        [ "$b" != "$FAT_BUILD" ]     || min_flags="$FAT_OPTIONS"

        echo "==> configuring $b" >&2
        # shellcheck disable=SC2086
        cmake -S "$ROOT" -B "$b" \
              -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-m68k-amigaos.cmake \
              -DCMAKE_BUILD_TYPE=Release $cpu_flag $min_flags >&2 || exit 2
    fi

    # NO_BUILD means "do not build", not "do not build a tree that is missing":
    # CI has already run its build stage and a second one here would hide a
    # stage that did not.
    if [ -z "${AMINETXDUO_DIST_NO_BUILD:-}" ]; then
        echo "==> building $b" >&2
        cmake --build "$b" --parallel >&2 || exit 2
    fi

    # -flto IS MANDATORY IN EVERY SHIPPED DRAWER.  Not a default, not a
    # recommendation, and not a decision this script or anything calling it may
    # take: 0.25.3 was cut without it, the archive was larger and slower than
    # the release before it, and it was pulled.  Both halves are checked --
    # the option, and the flag actually reaching the Release flags -- because
    # a cached value survives a reconfigure and the option alone has been
    # true while the flag was absent.
    lto=$(lto_of "$b")
    [ "$lto" = "ON" ] || {
        echo "!! $b was configured with AMINETXDUO_LTO=${lto:-unset}." >&2
        echo "!! Every shipped drawer is built with -flto.  Reconfigure with" >&2
        echo "!! -DAMINETXDUO_LTO=ON, in a fresh build directory: a cached" >&2
        echo "!! OFF survives a reconfigure." >&2
        exit 2
    }
    [ "$(flto_in "$b")" = "yes" ] || {
        echo "!! $b has AMINETXDUO_LTO=ON but no -flto in its cache." >&2
        echo "!! The option is set and the flag never reached the compiler," >&2
        echo "!! which is the shape that ships a non-LTO archive while every" >&2
        echo "!! check that reads the option says it is fine.  Configure it" >&2
        echo "!! fresh." >&2
        exit 2
    }

    # WHAT GOES IN HAS TO RUN ON EVERY 68k, which is not the same as "must be
    # built with CPU=any".  The archive has no CPU drawers, so a packed build
    # that stops on a machine it was not built for is the failure this check
    # exists for -- and that is 68020, 68040 and 68060, which emit
    # instructions a 68000 does not have.  A 68000 build runs on all of them,
    # so it is as safe to pack as `any`; micro is built that way on purpose
    # (tools/ci.sh, MICRO_OPTIONS above), and refusing it here refused the
    # archive it was added for.
    got=$(cpu_of "$b")
    if [ "$b" = "$FAT_BUILD" ]; then
        # The one drawer that does not run everywhere, by design: the
        # Installer refuses it below a 68020.  It must be exactly 68020-60 -O2.
        # And built with the profile in pgo/fat, which its build checked
        # (the pgo_check target, tools/check-pgo.py).
        opt=$(sed -n 's/^AMINETXDUO_OPT:STRING=//p' "$b/CMakeCache.txt")
        pgo=$(sed -n 's/^AMINETXDUO_PGO:STRING=//p' "$b/CMakeCache.txt")
        [ "$got" = "68020-60" ] && [ "$opt" = "O2" ] && [ "$pgo" = "USE" ] || {
            echo "!! $b is the fat drawer and was configured with" >&2
            echo "!! AMINETXDUO_CPU=${got:-unset} AMINETXDUO_OPT=${opt:-unset}" >&2
            echo "!! AMINETXDUO_PGO=${pgo:-unset}." >&2
            echo "!! It must be 68020-60, O2 and USE (cmake --preset fat), fresh." >&2
            exit 2
        }
        got=fat
    fi
    case "$got" in
        any|68000|fat) ;;
        *)
            echo "!! $b was configured with AMINETXDUO_CPU=${got:-unset}." >&2
            echo "!! The archive has no CPU drawers, so everything in it has to" >&2
            echo "!! run on every 68k.  any does, and so does 68000 -- a 68000" >&2
            echo "!! binary runs on an 020, 030, 040 and 060 alike.  68020," >&2
            echo "!! 68040 and 68060 do not: they stop a machine they were not" >&2
            echo "!! built for.  Configure it fresh -- a cached value survives a" >&2
            echo "!! reconfigure -- or pass -DAMINETXDUO_CPU=any." >&2
            exit 2
            ;;
    esac

    for lib in "${LIBS[@]}"; do need "$b/src/$lib/$lib.library"; done
    for dev in "${DEVICES[@]}"; do need "$b/src/$dev.device"; done
done

# The commands come from the full build, which is the only build there is for
# them: src/tools/CMakeLists.txt notes that one binary serves both
# -DAMINETXDUO_TLS=ON and OFF, because fetch opens LIBS:tls.library at run time
# rather than linking it, so even a minimal installation runs these.
CMD_BUILD="$BUILD"

for cmd in "${CMDS[@]}"; do need "$CMD_BUILD/src/tools/$cmd"; done
if [ "$WANT_FAT" = "1" ]; then
    for cmd in "${CMDS[@]}"; do need "$FAT_BUILD/src/tools/$cmd"; done
fi

# A command that is BUILT and not listed in CMDS ships nowhere and nothing
# notices, so anything deliberately not shipped goes in NOT_SHIPPED below with
# its reason.  ToolsSmoke, wbgrab and paysum are harness halves and El3Diag is
# a bench instrument; none has a use on a user's machine.
# InstallSameFile and InstallNetProbe do ship, but beside the Installer rather
# than in C:; they are installer primitives, not user commands.  The other
# names do not ship.
NOT_SHIPPED=(InstallSameFile InstallNetProbe InstallWiFi ToolsSmoke CensusProbe UafProbe HangProbe wbgrab El3Diag paysum)
missing_from_cmds=()
# What the build system says it builds (src/tools/CMakeLists.txt writes the
# manifest), not what happens to lie in the directory: a reused build tree
# keeps the binaries of commands the tree no longer has, and those are not
# commands that ship nowhere.  A build without the manifest is scanned as
# before.
built_cmds=()
if [ -f "$CMD_BUILD/tools.manifest" ]; then
    while IFS= read -r name; do
        [ -n "$name" ] && built_cmds+=("$name")
    done < "$CMD_BUILD/tools.manifest"
else
    for path in "$CMD_BUILD"/src/tools/*; do
        [ -f "$path" ] && [ -x "$path" ] || continue
        name=$(basename "$path")
        case "$name" in *.map|*.cmake|Makefile|*.o) continue ;; esac
        built_cmds+=("$name")
    done
fi
for name in "${built_cmds[@]}"; do
    for known in "${CMDS[@]}" "${NOT_SHIPPED[@]}"; do
        [ "$name" = "$known" ] && continue 2
    done
    missing_from_cmds+=("$name")
done
if [ ${#missing_from_cmds[@]} -ne 0 ]; then
    echo "these commands are built but ship nowhere: ${missing_from_cmds[*]}" >&2
    echo "add them to CMDS, or to NOT_SHIPPED with the reason." >&2
    exit 1
fi

# -------------------------------------------------------------- the icons --
#
# Regenerated every time so that a change to makeicon.py cannot leave a stale
# icon in an archive.

python3 "$INSTALL/tools/makeicon.py" "$INSTALL" \
    --style "${AMINETXDUO_ICON_STYLE:-glow}" >/dev/null
python3 "$INSTALL/tools/showicon.py" "$INSTALL"/*.info >/dev/null

# -------------------------------------------------------------- the layout --

rm -rf "$TREE" "$OUTDIR/AmiNetXDuo.info"
mkdir -p "$TREE/C" "$TREE/Libs" "$TREE/Devs/Internet" "$TREE/Devs/Networks" \
         "$TREE/Docs" "$TREE/Examples" "$TREE/Terminal"

# The full build at the top of Libs: and Devs/Networks:, minimal one drawer
# down.  One drawer per build, which is what keeps a drawer internally
# consistent; tls.library no longer needs the bsdsocket.library beside it and
# runs on Roadshow, AmiTCP and Miami as well.
#
# THE 68000 GETS ENCRYPTION NOW.  There used to be no 68000 tls.library at all:
# §9's M9 gate measured the handshake on the 68020 floor and rejected it below.
# One binary settles that differently, because it is the same binary -- measured
# on an A600 under Amiberry, TLS 1.3 completes in 58.4 s against an RSA leaf and
# 97.7 s against an EC one, and session resumption takes a repeat connection to
# well under a second (13).  Slow is a thing a user can decide about; absent is
# not.
stage_build() {          # $1 = build dir, $2 = "" for the top or a drawer name
    local b="$1" sub="$2"
    local libs="$TREE/Libs${sub:+/$sub}"
    local devs="$TREE/Devs/Networks${sub:+/$sub}"
    local lib dev

    mkdir -p "$libs" "$devs"
    for lib in "${LIBS[@]}"; do
        cp "$b/src/$lib/$lib.library" "$libs/"
    done
    if [ -f "$b/src/tlslib/tls.library" ]; then
        cp "$b/src/tlslib/tls.library" "$libs/"
        echo "==> ${sub:-full}: bsdsocket, usergroup, tls"
    else
        echo "==> ${sub:-full}: bsdsocket, usergroup (no tls.library in this build)"
    fi
    chmod 755 "$libs"/*

    # Minimal shares the full drivers. Micro reserves one hardware unit per
    # device, so it needs its own images. Fat also needs its own drivers and
    # commands because -O2 -m68020 changes their code.
    if [ -z "$sub" ] || [ "$sub" = "micro" ] || [ "$sub" = "fat" ]; then
        for dev in "${DEVICES[@]}"; do
            cp "$b/src/$dev.device" "$devs/"
        done
        chmod 755 "$devs"/*
    else
        rmdir "$devs" 2>/dev/null || true
    fi
    if [ "$sub" = "fat" ]; then
        mkdir -p "$TREE/C/fat"
        for cmd in "${CMDS[@]}"; do
            cp "$b/src/tools/$cmd" "$TREE/C/fat/"
        done
        chmod 755 "$TREE"/C/fat/*
    fi
}

stage_build "$BUILD" ""
[ "$WANT_MINIMAL" = "0" ] || stage_build "$MINIMAL_BUILD" "minimal"
[ "$WANT_MICRO" = "0" ]   || stage_build "$MICRO_BUILD" "micro"
[ "$WANT_FAT" = "0" ]     || stage_build "$FAT_BUILD" "fat"

# The trust store comes from the primary build, and is packed whenever any
# build produced a tls.library.
if [ -f "$BUILD/src/tlslib/tls.library" ]; then

    # A trust store is not optional when tls.library is packed: without one the
    # library refuses every connection with TLS_ERR_TRUSTSTORE, and a release
    # that ships that is worse than a release that does not build.  This used
    # to be a warning; it is a hard failure now.
    [ -f "$BUILD/certificates" ] || {
        echo "!! tls.library is packed and there is no $BUILD/certificates." >&2
        echo "!! The build should have made one, see src/tlslib/CMakeLists.txt" >&2
        echo "!! and third_party/cacert/README.md." >&2
        exit 2
    }

    # And it has to be the store this source tree describes.  The build already
    # checks this; checking it again here is what stops a stale or hand-made
    # file in an old build directory reaching an archive.
    PIN=$(sed -n 's/^\([0-9a-fA-F]\{64\}\).*/\1/p' \
              "$ROOT/third_party/cacert/certificates.sha256")
    GOT=$( (shasum -a 256 "$BUILD/certificates" 2>/dev/null || \
            sha256sum "$BUILD/certificates") | cut -d" " -f1 )
    if [ -n "$PIN" ] && [ "$PIN" != "$GOT" ]; then
        echo "!! $BUILD/certificates is not the pinned trust store." >&2
        echo "!!   expected $PIN" >&2
        echo "!!   got      $GOT" >&2
        echo "!! Rebuild, or, if this build used -DAMINETXDUO_CA_BUNDLE --" >&2
        echo "!! pack it from a build that did not." >&2
        exit 2
    fi

    cp "$BUILD/certificates" "$TREE/Devs/Internet/certificates"
    echo "==> including the trust store ($(wc -c < "$BUILD/certificates" | tr -d " ") bytes, $GOT)"
fi
for cmd in "${CMDS[@]}"; do
    cp "$CMD_BUILD/src/tools/$cmd" "$TREE/C/"
done
chmod 755 "$TREE"/C/*
# The Workbench tools' icons, outside C/: C: carries no icon.  The installer
# copies them beside the tools in SYS:Prefs, SYS:Utilities,
# SYS:Tools/Commodities or the drawer.  Icons/ has no drawer icon of its own.
mkdir -p "$TREE/Icons"
for tool in NetPrefs NetMeter NetSwitch NetEnv NetWireless NetWirelessPrefs; do
    cp "$INSTALL/$tool.info" "$TREE/Icons/$tool.info"
done
# NetSwitch's banner, installed beside it (install/tools/png2ilbm.py).
cp "$INSTALL/banner/NetSwitch.ilbm" "$TREE/Icons/NetSwitch.ilbm"
# The icons 1.0.0-beta1 to beta8 copied into C:, which the installer
# compares byte for byte to remove an earlier release's icons from C:.
mkdir -p "$TREE/Earlier"
cp "$INSTALL/earlier/NetPrefs.info.beta8" "$INSTALL/earlier/NetMeter.info.beta8" \
   "$TREE/Earlier/"

# The ssh and scp clients, when they have been built.  Optional, because they
# come from clients/ rather than the CMake tree and a plain `cmake --build`
# does not produce them.  They go into C: with the other commands and need
# mathieeedoubbas.library in LIBS:, which every Workbench installation has.
#
# ONE ssh for C/, not one per architecture: the code is -m68000 and both
# X25519 field multiplies are in it, picked from AttnFlags at the first
# handshake (clients/dropbear/amiga_25519.c).  C/fat gets its own, below.
#
# The three AMINETXDUO_* variables name the built binaries outright; the
# release workflow sets them, so the paths it builds into and the paths packed
# here cannot drift.  When any is absent they are built here,
# UNCONDITIONALLY, for the reason the CMake loop above is unconditional.
# AMINETXDUO_DIST_NO_BUILD=1 reports instead.
CLIENT_SSH="${AMINETXDUO_SSH:-}"
CLIENT_SCP="${AMINETXDUO_SCP:-}"
CLIENT_SCP_RUNNER="${AMINETXDUO_SCP_RUNNER:-}"
if { [ -z "$CLIENT_SSH" ] || [ -z "$CLIENT_SCP" ] ||
     [ -z "$CLIENT_SCP_RUNNER" ]; } &&
   [ -z "${AMINETXDUO_DIST_NO_BUILD:-}" ]; then
    echo "==> building the ssh and scp clients (a client path was not given)" >&2
    # The same two settings the release workflow uses: ONE binary for the
    # whole 68k family, picking its X25519 field multiply from AttnFlags at
    # the first handshake rather than being built per CPU.
    AMINETXDUO_CLIENT_ANY=1 AMIGA_CLIENT_ARCH=-m68000 \
        "$ROOT/clients/dropbear/build.sh" -b "$ROOT/build/ssh" >&2 || {
        echo "ssh client build failed; the archive would carry none" >&2
        exit 2; }
    CLIENT_SSH="${CLIENT_SSH:-$ROOT/build/ssh/dbclient}"
    CLIENT_SCP="${CLIENT_SCP:-$ROOT/build/ssh/scp}"
    CLIENT_SCP_RUNNER="${CLIENT_SCP_RUNNER:-$ROOT/build/ssh/scp-runner}"
fi
if [ -n "$CLIENT_SSH" ] && [ -x "$CLIENT_SSH" ]; then
    cp "$CLIENT_SSH" "$TREE/C/ssh"
    chmod 755 "$TREE/C/ssh"
    echo "==> including ssh ($(wc -c < "$CLIENT_SSH" | tr -d ' ') bytes)"
fi
HAVE_SCP=0
HAVE_SCP_RUNNER=0
[ -n "$CLIENT_SCP" ] && [ -x "$CLIENT_SCP" ] && HAVE_SCP=1
[ -n "$CLIENT_SCP_RUNNER" ] && [ -x "$CLIENT_SCP_RUNNER" ] &&
    HAVE_SCP_RUNNER=1
if [ "$HAVE_SCP" != "$HAVE_SCP_RUNNER" ]; then
    echo "scp and scp-runner must be packaged together" >&2
    exit 2
fi
if [ "$HAVE_SCP" = "1" ]; then
    cp "$CLIENT_SCP" "$TREE/C/scp"
    cp "$CLIENT_SCP_RUNNER" "$TREE/C/scp-runner"
    chmod 755 "$TREE/C/scp"
    chmod 755 "$TREE/C/scp-runner"
    echo "==> including scp ($(wc -c < "$CLIENT_SCP" | tr -d ' ') bytes)"
    echo "==> including scp-runner ($(wc -c < "$CLIENT_SCP_RUNNER" | tr -d ' ') bytes)"
fi

# The fat drawer's own three, -O2 -m68020-60 like the rest of C/fat, which the
# Installer copies over C: after C/ when fat is chosen.  Without them a fat
# install keeps the 68000 ssh.  Still AMINETXDUO_CLIENT_ANY: the X25519 pick
# is what keeps the 68060, which traps MULU.L's 64-bit form, on four MULU.W.
# Whatever C/ carries of the three, C/fat carries too, or the archive is
# refused.
if [ "$WANT_FAT" = "1" ]; then
    FAT_SSH="${AMINETXDUO_SSH_FAT:-}"
    FAT_SCP="${AMINETXDUO_SCP_FAT:-}"
    FAT_SCP_RUNNER="${AMINETXDUO_SCP_RUNNER_FAT:-}"
    if { [ -z "$FAT_SSH" ] || [ -z "$FAT_SCP" ] ||
         [ -z "$FAT_SCP_RUNNER" ]; } &&
       [ -z "${AMINETXDUO_DIST_NO_BUILD:-}" ]; then
        echo "==> building the fat ssh and scp clients (a fat client path was not given)" >&2
        AMINETXDUO_CLIENT_ANY=1 AMIGA_CLIENT_ARCH=-m68020-60 \
            "$ROOT/clients/dropbear/build.sh" -b "$ROOT/build/ssh-fat" >&2 || {
            echo "fat ssh client build failed" >&2
            exit 2; }
        FAT_SSH="${FAT_SSH:-$ROOT/build/ssh-fat/dbclient}"
        FAT_SCP="${FAT_SCP:-$ROOT/build/ssh-fat/scp}"
        FAT_SCP_RUNNER="${FAT_SCP_RUNNER:-$ROOT/build/ssh-fat/scp-runner}"
    fi
    for pair in "ssh:$FAT_SSH" "scp:$FAT_SCP" "scp-runner:$FAT_SCP_RUNNER"; do
        name="${pair%%:*}"
        src="${pair#*:}"
        if [ -f "$TREE/C/$name" ]; then
            [ -n "$src" ] && [ -x "$src" ] || {
                echo "!! C/$name is packed and there is no fat $name for C/fat;" >&2
                echo "!! a fat install would keep the 68000 one." >&2
                exit 2; }
            cp "$src" "$TREE/C/fat/$name"
            chmod 755 "$TREE/C/fat/$name"
            echo "==> including fat $name ($(wc -c < "$src" | tr -d ' ') bytes)"
        fi
    done
fi

# The installer prints its version in the about text; stamp it from the same
# source as everything else rather than shipping whatever the source tree last
# had in it.
sed -e "s/^(set VERSION_STR \".*\")/(set VERSION_STR \"$VERSION\")/" \
    "$INSTALL/Install-AmiNetXDuo" | python3 "$INSTALL/tools/packscript.py" \
    > "$TREE/Install-AmiNetXDuo"
grep -q "(set VERSION_STR \"$VERSION\")" "$TREE/Install-AmiNetXDuo" || {
    echo "the Installer script has no VERSION_STR line to stamp" >&2
    exit 2
}

cp "$INSTALL/Install-AmiNetXDuo.info"  "$TREE/"
cp "$INSTALL/Uninstall-AmiNetXDuo"     "$TREE/"
cp "$INSTALL/Uninstall-AmiNetXDuo.info" "$TREE/"
cp "$INSTALL/AmiNetXDuo.info"          "$TREE/"
cp "$INSTALL/AmiNetXDuo.info"          "$OUTDIR/"

# The Commodore Installer, bundled in the same drawer.  Install-AmiNetXDuo.info's
# default tool is "Installer", so Workbench finds it here and a double-click just
# works, nothing to fetch or install first.
# Pin the exact beta8 Installer 43.3 restored for the normal Workbench UI.
installer_sha=$( (sha256sum "$INSTALL/Installer" 2>/dev/null || shasum -a 256 "$INSTALL/Installer") | cut -d" " -f1)
if [ "$installer_sha" != "70237f51e1e7cf3025123a983df7e65e18eb6206e97c7b8d3662ca3373047f1e" ]; then
    echo "the supplied Installer does not match Commodore Installer 43.3 from beta8" >&2
    exit 1
fi
cp "$INSTALL/Installer" "$TREE/Installer"
chmod 755 "$TREE/Installer"

# Commodore Installer has no SameLock primitive.  This tiny companion answers
# the one identity question the drawer layout must ask before touching any
# file: is LIBS:bsdsocket.library the object already in this drawer, or merely
# a byte-identical system copy?  It stays beside the Installer and is not
# installed into C:.
need "$CMD_BUILD/src/tools/InstallSameFile"
cp "$CMD_BUILD/src/tools/InstallSameFile" "$TREE/InstallSameFile"
chmod 755 "$TREE/InstallSameFile"

# Read-only Emu68 device-tree discovery for the Installer.  Like the identity
# helper above, it is implementation machinery rather than a Shell command.
need "$CMD_BUILD/src/tools/InstallNetProbe"
cp "$CMD_BUILD/src/tools/InstallNetProbe" "$TREE/InstallNetProbe"
chmod 755 "$TREE/InstallNetProbe"

# The Installer's Wi-Fi page: Installer logs every askstring answer, so the
# passphrase is asked for in this window and written straight to a file.
need "$CMD_BUILD/src/tools/InstallWiFi"
cp "$CMD_BUILD/src/tools/InstallWiFi" "$TREE/InstallWiFi"
chmod 755 "$TREE/InstallWiFi"

cp -R "$INSTALL/devs/Internet/." "$TREE/Devs/Internet/"
cp -R "$INSTALL/examples/."      "$TREE/Examples/"

# The Pi Wi-Fi firmware anxwifipi.device loads from DEVS:Firmware, with the
# licences it is distributed under and WHENCE, which says which is whose.
# The Installer copies the files DEVS:Firmware lacks when the Pi Wi-Fi is
# selected.
[ -f "$ROOT/third_party/wifipi/firmware/cyfmac43455-sdio.bin" ] || {
    echo "missing: third_party/wifipi/firmware (git submodule update --init)" >&2
    exit 2
}
mkdir -p "$TREE/Devs/Firmware"
cp "$ROOT"/third_party/wifipi/firmware/* "$TREE/Devs/Firmware/"
for _fw in LICENCE.cypress LICENCE.synaptics WHENCE; do
    need "$ROOT/third_party/wifi-firmware/$_fw"
    cp "$ROOT/third_party/wifi-firmware/$_fw" "$TREE/Devs/Firmware/"
done

# httpd's terminal page.  It ships from src/tools/web because it is the CLIENT
# half of httpd's own protocol and has to change in the same commit the server
# does; an archive that carried a page from a different version would fail in
# the browser with nothing on the Amiga to see.  `need` it rather than glob it:
# a release that quietly shipped no page would leave -T naming a file that is
# not there.
#
# shell.html.gz goes with it, and is `need`ed for the same reason: httpd
# picks it up by spelling, so an archive that shipped only the plain page
# would work and would spend three seconds handing 400 KB to every browser
# instead of a fraction of a second handing over 120 KB.  A missing one is
# silent, which is exactly why it is checked here.
need "$ROOT/src/tools/web/shell.html"
need "$ROOT/src/tools/web/shell.html.gz"
cp "$ROOT/src/tools/web/shell.html"    "$TREE/Terminal/shell.html"
cp "$ROOT/src/tools/web/shell.html.gz" "$TREE/Terminal/shell.html.gz"

# httpd's console page, into the same drawer, `need`ed for the same reasons.
#
# The SAME drawer and not one of its own, which is what src/tools/httpd.c's
# httpd_console_places[] says too: the installer copies this drawer whole, so
# a page in it is a page that gets installed and a page anywhere else needs an
# installer that knows about it.  What the drawer holds is httpd's pages; it
# is named after the first one.
need "$ROOT/src/tools/web/console.html"
need "$ROOT/src/tools/web/console.html.gz"
cp "$ROOT/src/tools/web/console.html"    "$TREE/Terminal/console.html"
cp "$ROOT/src/tools/web/console.html.gz" "$TREE/Terminal/console.html.gz"

# httpd's WebDAV file manager, in lockstep with the server and the other pages.
need "$ROOT/src/tools/web/files.html"
need "$ROOT/src/tools/web/files.html.gz"
cp "$ROOT/src/tools/web/files.html"    "$TREE/Terminal/files.html"
cp "$ROOT/src/tools/web/files.html.gz" "$TREE/Terminal/files.html.gz"
need "$ROOT/src/tools/web/vendor/codemirror/LICENSE"
cp "$ROOT/src/tools/web/vendor/codemirror/LICENSE" \
   "$TREE/Terminal/CodeMirror-LICENSE"

# WirelessManager, the supplicant anxwifipi.device needs to join a network.
# Vendored unmodified (third_party/wirelessmanager/PROVENANCE); packed only
# when its bytes and its licence are the pinned ones, the licence beside the
# binary because the notice requires it with every binary copy.  The
# Installer copies it to C: when the Pi Wi-Fi is selected.
WM_SRC="$ROOT/third_party/wirelessmanager"
need "$WM_SRC/WirelessManager"
need "$WM_SRC/LICENSE"
for f in WirelessManager LICENSE; do
    want=$(awk -v f="$f" '!/^#/ && $2 == f { print $1 }' "$WM_SRC/PROVENANCE")
    got=$( (sha256sum "$WM_SRC/$f" 2>/dev/null || shasum -a 256 "$WM_SRC/$f") | cut -d" " -f1)
    if [ -z "$want" ] || [ "$want" != "$got" ]; then
        echo "!! third_party/wirelessmanager/$f is not the pinned file." >&2
        echo "!!   expected ${want:-nothing in PROVENANCE}" >&2
        echo "!!   got      $got" >&2
        exit 2
    fi
done
mkdir -p "$TREE/Wireless"
cp "$WM_SRC/WirelessManager" "$TREE/Wireless/WirelessManager"
cp "$WM_SRC/LICENSE"         "$TREE/Wireless/WirelessManager-LICENSE"
chmod 755 "$TREE/Wireless/WirelessManager"
chmod 644 "$TREE/Wireless/WirelessManager-LICENSE"

# Optional external PCMCIA drivers. Fail closed if any binary, license or
# corresponding source archive is missing/changed; never fetch during packing.
python3 "$ROOT/tools/pcmcia-drivers.py" --stage "$TREE"

# codesets.library, built from third_party/libcodesets (LGPL-2.1) by
# src/codesets/.  A pointer to its source goes with it; the
# Installer puts it in LIBS: on 3.0 and up when none there is as new.  The
# Charsets drawer upstream ships beside it does not come: 108 KB of optional
# tables, and the codesets every program here needs are built in.
CS_LIB="$CMD_BUILD/src/codesets/codesets.library"
need "$CS_LIB"
CS_COMMIT=$(git -C "$ROOT" rev-parse HEAD:third_party/libcodesets)
mkdir -p "$TREE/Codesets"
cp "$CS_LIB" "$TREE/Codesets/codesets.library"
cat > "$TREE/Codesets/SOURCE" <<EOF
codesets.library is free software under the GNU Lesser General Public
Licence 2.1.

Its source is part of the AmiNetXDuo source at the commit below:
libcodesets pinned as third_party/libcodesets, and src/codesets, which
builds it.

Source:  https://github.com/tinic/AmiNetXDuo/tree/$(git -C "$ROOT" rev-parse HEAD)
Upstream: https://github.com/jens-maus/libcodesets/tree/$CS_COMMIT
EOF
chmod 755 "$TREE/Codesets/codesets.library"
chmod 644 "$TREE/Codesets/SOURCE"

cp "$ROOT/dist/ReadMe" "$TREE/ReadMe"
cp "$INSTALL/Document.info" "$TREE/ReadMe.info"
cp "$INSTALL/Drawer.info"   "$TREE/Docs.info"
cp "$INSTALL/Drawer.info"   "$TREE/Examples.info"
cp "$INSTALL/Drawer.info"   "$TREE/Terminal.info"

# ----------------------------------------------------------- the Developer --
#
# The headers and compiler glue for what bsdsocket.library has past the end of
# the NDK's SFD.  Staged by the same script the build uses, so what a
# downloader gets is what tests/tools' IfNames was compiled against.
#
# NOT installed by Install-AmiNetXDuo: where headers belong is a property of
# the compiler someone has, not of this machine, so copying them to a fixed
# place would be a guess.  They are in the archive, to be put wherever the
# NDK is.
"$ROOT/tools/stage-developer.sh" "$TREE/Developer"
cp "$INSTALL/Drawer.info"   "$TREE/Developer.info"
cp "$INSTALL/Document.info" "$TREE/Developer/ReadMe.info"

# ---------------------------------------------------------------- Geiger ---
#
# The sampling profiler, in Developer/ rather than in C:.
#
# It is not part of the stack and the installer does not copy it anywhere: it
# profiles ANY AmigaOS program, it depends on nothing in this archive, and a
# network stack has no business putting a developer tool in somebody's C:.
# It is HERE because this is the only way it reaches a real machine, and a
# real machine is the only place the answer can come from, no emulator above
# a 68020 has a usable cycle model, so what this stack costs on a 68060 with a
# real card is not currently knowable any other way.
#
# Geiger is its own project now (https://github.com/tinic/geiger), built from
# the third_party/geiger submodule by tools/profiler/CMakeLists.txt.  The one
# build, like the commands and for the same reason: the sampling handler is
# assembly and identical on every 68k, and nothing else in the tool is on a
# hot path.  One binary runs on every machine.
#
# geigerspin and geigerchain go with it.  They are the self-tests, ordinary
# programs that link nothing from the profiler: geigerspin writes the exact
# byte ranges of its own assembly kernels and geigerchain runs known call
# chains, so that "is this profiler telling me the truth on MY machine" has an
# answer that does not require taking our word for it.  The host report,
# geiger-report, stays in the Geiger repository with the rest of the
# development-machine side; tools/profiler/ReadMe says where.
GEIGER_BUILD="$CMD_BUILD/tools/profiler"
GEIGER_SRC="$ROOT/third_party/geiger"
if [ -x "$GEIGER_BUILD/Geiger" ]; then
    [ -f "$GEIGER_SRC/doc/Geiger.guide" ] || {
        echo "ERROR: $GEIGER_SRC/doc/Geiger.guide is missing;" \
             "git submodule update --init third_party/geiger" >&2
        exit 1
    }
    mkdir -p "$TREE/Developer/Geiger"
    cp "$GEIGER_BUILD/Geiger"      "$TREE/Developer/Geiger/"
    cp "$GEIGER_BUILD/geigerspin"  "$TREE/Developer/Geiger/"
    cp "$GEIGER_BUILD/geigerchain" "$TREE/Developer/Geiger/"
    chmod 755 "$TREE/Developer/Geiger"/Geiger "$TREE/Developer/Geiger"/geigerspin \
              "$TREE/Developer/Geiger"/geigerchain
    cp "$ROOT/tools/profiler/ReadMe"      "$TREE/Developer/Geiger/ReadMe"
    cp "$GEIGER_SRC/LICENSE"              "$TREE/Developer/Geiger/LICENSE"
    cp "$GEIGER_SRC/doc/Geiger.guide"     "$TREE/Developer/Geiger/Geiger.guide"
    cp "$INSTALL/Drawer.info"   "$TREE/Developer/Geiger.info"
    cp "$INSTALL/Document.info" "$TREE/Developer/Geiger/ReadMe.info"
    cp "$INSTALL/Guide.info"    "$TREE/Developer/Geiger/Geiger.guide.info"
    echo "==> including Geiger ($(cat "$GEIGER_BUILD/Geiger" "$GEIGER_BUILD/geigerspin" "$GEIGER_BUILD/geigerchain" | wc -c | tr -d " ") bytes of binaries)"
else
    echo "note: no Geiger in $GEIGER_BUILD; the archive will not carry the profiler"
fi

# ---------------------------------------------------------------- the docs --
#
# docs/user/ is the manual and nothing else: docs/ itself is developer notes
# and RESEARCH.md, none of which belongs in an archive a user unpacks.
#
# The glob used to read docs/*.guide.  docs/ holds only Markdown, so it matched
# nothing, the empty-Docs fallback fired, and every release shipped a Docs
# drawer holding a second copy of the ReadMe and no manual, for a month,
# because the fallback printed a note and carried on.  It is fatal now.

DOCSRC="$ROOT/docs/user"

shopt -s nullglob
for doc in "$DOCSRC"/*.guide "$DOCSRC"/*.txt "$DOCSRC"/*.doc; do
    cp "$doc" "$TREE/Docs/"
done
for doc in "$DOCSRC"/*.info; do
    cp "$doc" "$TREE/Docs/"
done
shopt -u nullglob

# Give every doc that has no icon of its own an icon, so a Workbench user can
# see and open all of them.  A .guide gets the one whose default tool is
# MultiView; More would show it its own markup.
for doc in "$TREE"/Docs/*; do
    [ -f "$doc" ] || continue
    case "$doc" in *.info) continue ;; esac
    [ -f "$doc.info" ] && continue
    case "$doc" in
        *.guide) cp "$INSTALL/Guide.info"    "$doc.info" ;;
        *)       cp "$INSTALL/Document.info" "$doc.info" ;;
    esac
done

# The manual is not optional.  An archive without it is the defect above, and
# the only way to be sure it never recurs is to refuse to build one.
shopt -s nullglob
packed_guides=("$TREE"/Docs/*.guide)
shopt -u nullglob

if [ ${#packed_guides[@]} -eq 0 ]; then
    echo "ERROR: no .guide reached $TREE/Docs" >&2
    echo "  looked in: $DOCSRC" >&2
    echo "  the manual ships in every archive; there is no build without it" >&2
    exit 2
fi

echo "==> including $(basename "$DOCSRC")/: $(cd "$TREE/Docs" && echo *)"

# Give the complete archive a layout after its individual icons are copied.
python3 "$INSTALL/tools/layout-icons.py" "$OUTDIR"

# ------------------------------------------------- per-flavour manifests --
#
# Flavours/<name>: key=value, one per drawer the Installer offers.  What it
# was built with, what it needs, and every file it installs with its size and
# sha256.  minimal and micro install the full drawer's drivers and commands.

sha256_of() {
    (sha256sum "$1" 2>/dev/null || shasum -a 256 "$1") | cut -d" " -f1
}

write_flavour() {  # $1 name, $2 build dir, $3 libs, $4 devs, $5 C, $6 cpu floor
    local name="$1" b="$2" libs="$3" devs="$4" cdir="$5" floor="$6"
    local out="$TREE/Flavours/$name" f rel
    {
        echo "flavour=$name"
        echo "requires_cpu=$floor"
        echo "requires_kickstart=37"
        echo "cpu=$(cpu_of "$b")"
        echo "c_flags=$(sed -n 's/^CMAKE_C_FLAGS:STRING=//p' "$b/CMakeCache.txt") $(sed -n 's/^CMAKE_C_FLAGS_RELEASE:STRING=//p' "$b/CMakeCache.txt")" |
            sed "s|$ROOT/||g"
        echo "libs=$libs"
        echo "devs=$devs"
        echo "commands=$cdir"
        for f in "$TREE/$libs"/*.library "$TREE/$devs"/*.device "$TREE/$cdir"/*; do
            [ -f "$f" ] || continue
            case "$f" in *.info) continue ;; esac
            rel="${f#"$TREE"/}"
            echo "file=$rel bytes=$(wc -c < "$f" | tr -d " ") sha256=$(sha256_of "$f")"
        done
    } > "$out"
}

mkdir -p "$TREE/Flavours"
write_flavour full "$BUILD" Libs Devs/Networks C 68000
[ "$WANT_MINIMAL" = "0" ] || write_flavour minimal "$MINIMAL_BUILD" Libs/minimal Devs/Networks C 68000
[ "$WANT_MICRO" = "0" ]   || write_flavour micro "$MICRO_BUILD" Libs/micro Devs/Networks/micro C 68000
[ "$WANT_FAT" = "0" ]     || write_flavour fat "$FAT_BUILD" Libs/fat Devs/Networks/fat C/fat 68020
echo "==> flavours: $(cd "$TREE/Flavours" && echo *)"

# InstallSums: "<sha256> <path>" for every file of every flavour an install
# receipt can list -- Libs/, Devs/Networks/, C/ and the trust store -- the
# path relative to this drawer.  InstallSameFile RECEIPT takes its hashes
# from here and compares bytes only: SHA-256 on a 68000 made the install
# minutes longer.
(cd "$TREE" &&
    find Libs Devs/Networks C -type f ! -name '*.info' | LC_ALL=C sort |
        while IFS= read -r rel; do echo "$(sha256_of "$rel") $rel"; done
    [ ! -f Devs/Internet/certificates ] ||
        echo "$(sha256_of Devs/Internet/certificates) Devs/Internet/certificates"
) > "$TREE/InstallSums"
echo "==> InstallSums: $(wc -l < "$TREE/InstallSums" | tr -d " ") files"

# ------------------------------------- everything packed has been decided --
#
# BEFORE THE ARCHIVE IS MADE, so a release cannot be built with a file in it
# that nobody decided about.  The layout above is complete at this point and
# nothing after this line adds to it.
#
# Two lists describe a release -- what this script packs and what
# install/Install-AmiNetXDuo copies -- and until now nothing compared them.
# anxnet.device was in the first for eleven releases and in the second for
# none: every machine kept whatever SANA-II driver it already had through
# every reinstall, and no listing, checksum or round-trip check could see it,
# because each list was correct about itself.  install/ARCHIVE-MANIFEST is the
# second list, and this is what reads it.
#
# The `need` checks above are the same idea one level down and only in the easy
# direction: they catch a name in a list with no file.  This catches the hard
# one, a file with no decision.
# No icon in C/ or C/fat: the installer copies C/ wholesale into C:.
CINFO=$(find "$TREE/C" -name '*.info' | head -n 5)
if [ -n "$CINFO" ]; then
    echo "!! C/ carries an icon; tool icons belong in Icons/:" >&2
    echo "$CINFO" >&2
    exit 2
fi
[ ! -e "$TREE/C.info" ] || { echo "!! the archive carries C.info" >&2; exit 2; }

"$ROOT/tools/check-archive-installed.sh" "$OUTDIR" || {
    echo "!! Something in the archive has no decision recorded against it." >&2
    echo "!! install/ARCHIVE-MANIFEST is where it goes: 'installed' with the" >&2
    echo "!! Installer token that copies it, or 'not-installed' with the" >&2
    echo "!! reason.  A release is not built until one of those is true of" >&2
    echo "!! every file." >&2
    exit 2
}

# ------------------------------------------------------------ the archive --

# Versioned filename, unversioned drawer: the .lha says which release it is,
# and unpacking it still leaves one drawer called AmiNetXDuo the way the
# and Workbench expect.
ARCHIVE_NAME="AmiNetXDuo-$VERSION.lha"
ARCHIVE="$OUTDIR/$ARCHIVE_NAME"
rm -f "$ARCHIVE"

# Lhasa answers to `lha` and cannot create archives; detect that rather than
# producing a zero byte file and calling it a release.
CAN_CREATE=0
for tool in lha jlha lharc; do
    command -v "$tool" >/dev/null 2>&1 || continue
    if (cd "$OUTDIR" && "$tool" a /dev/null /dev/null) >/dev/null 2>&1; then
        CAN_CREATE=1
        ARCHIVER="$tool"
        break
    fi
done

if [ "$CAN_CREATE" = "1" ]; then
    echo "==> packing with $ARCHIVER (compressed)"
    (cd "$OUTDIR" && "$ARCHIVER" a "$ARCHIVE_NAME" AmiNetXDuo.info AmiNetXDuo)
elif [ -n "${AMINETXDUO_ALLOW_STORED:-}" ]; then
    echo "==> no archiver that can create found; using dist/lhapack.py"
    echo "    (valid LHA, but stored rather than compressed)"
    python3 "$ROOT/dist/lhapack.py" "$ARCHIVE" "$OUTDIR" \
            AmiNetXDuo.info AmiNetXDuo
else
    # A note here is what let every release up to 0.17.0 ship uncompressed:
    # the fallback is fine for a local trial and is not fine for the file
    # people download, and nothing told the difference between the two.
    echo "!! no archiver that can create was found." >&2
    echo "   dist/lhapack.py writes a valid archive with NOTHING compressed" >&2
    echo "   in it, which is not what a release should be.  Install one of" >&2
    echo "   lha, jlha or lharc -- on Debian and Ubuntu that is jlha-utils." >&2
    echo "   AMINETXDUO_ALLOW_STORED=1 packs it stored anyway." >&2
    exit 1
fi

# --------------------------------------------------------------- checking --

echo
if command -v lha >/dev/null 2>&1; then
    lha l "$ARCHIVE" || true
    echo
    # Extract into a scratch directory and diff it against what we laid out.
    # An archive nobody has unpacked is not known to be an archive.
    VERIFY="$OUTDIR/.verify"
    rm -rf "$VERIFY"
    mkdir -p "$VERIFY"
    (cd "$VERIFY" && lha xfq2 "$ARCHIVE") >/dev/null 2>&1 || \
        (cd "$VERIFY" && lha xf "$ARCHIVE") >/dev/null 2>&1
    if diff -r "$TREE" "$VERIFY/AmiNetXDuo" >/dev/null 2>&1 && \
       cmp -s "$OUTDIR/AmiNetXDuo.info" "$VERIFY/AmiNetXDuo.info"; then
        echo "==> archive round-trips byte for byte"
        rm -rf "$VERIFY"
    else
        echo "!! the extracted archive does not match $TREE" >&2
        diff -r "$TREE" "$VERIFY/AmiNetXDuo" >&2 || true
        exit 1
    fi
fi

python3 "$INSTALL/tools/checkscript.py" "$TREE/Install-AmiNetXDuo"
python3 "$INSTALL/tools/checkscript.py" "$TREE/Uninstall-AmiNetXDuo"
# The installer and the uninstaller tell our programs from another stack's
# or the user's by the name AmiNetXDuo inside them.
_unmarked=0
_checked=0
for _f in "$TREE"/C/* "$TREE"/C/fat/* "$TREE"/Libs/* "$TREE"/Libs/*/* \
          "$TREE"/Devs/Networks/anx*.device \
          "$TREE"/Devs/Networks/micro/anx*.device \
          "$TREE"/Devs/Networks/fat/anx*.device; do
    [ -f "$_f" ] || continue
    case "$_f" in *.info) continue ;; esac
    _checked=$((_checked + 1))
    if ! LC_ALL=C grep -a -q AmiNetXDuo "$_f"; then
        echo "!! ${_f#"$TREE"/} does not contain the name AmiNetXDuo" >&2
        _unmarked=1
    fi
done
[ "$_unmarked" = 0 ] || exit 1
if [ "$_checked" -lt 60 ]; then
    echo "!! only $_checked programs checked for the name AmiNetXDuo" >&2
    exit 1
fi
python3 "$INSTALL/tools/showicon.py" "$TREE"/*.info >/dev/null

echo
echo "==> version $VERSION_FIELD"
echo "==> $ARCHIVE"
du -sh "$ARCHIVE" | sed 's/^/    /'

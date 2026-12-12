#!/usr/bin/env bash
#
# The resident images may not grow without somebody typing the new number.
#
#   tools/check-image-size.sh <build-dir>
#   AMINETXDUO_IMAGE_ARM=default tools/check-image-size.sh <build-dir>
#
# bsdsocket.library and anxnet.device are open for the life of the machine, so
# their size is RAM and not disk.  0.26.0 shipped 27,948 bytes of serial-log
# sentences inside bsdsocket.library -- 7.2 per cent of it -- and every gate in
# this directory passed, because none of them asked how big anything got.  The
# argument for those bytes had been made and measured; what nobody did was
# decide to spend them.
#
# ONLY THE FOUR CONFIGURATIONS THAT SHIP ARE BUDGETED, and they are the four
# tools/check-shipping-config.sh maps a drawer onto: `default` is the full
# drawer, with `minimal`, `micro` and `fat` named directly.  Every other arm is
# coverage -- nolto
# is 44 KB larger because that is what LTO is worth, census carries its side
# table, log carries the sentences -- and holding coverage to a shipping budget
# would only teach whoever hits it to raise the number.  The arm is the build
# directory's name, or AMINETXDUO_IMAGE_ARM.
#
# A budget is not a limit somebody guessed at.  It is the size the image was
# when it was last looked at, plus room to move, so growth arrives as a diff to
# this file with a reason beside it rather than as a fact found after a
# release.  Raising one is fine.  Raising one without saying why in the commit
# message is the thing this exists to stop.
#
# BSS is measured but not budgeted: an AmigaOS hunk records it as a length and
# no bytes, so it costs the image nothing and the machine the whole thing.  It
# is reported so a jump in it is visible at all.
#
# SPDX-License-Identifier: MIT

set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${1:-$ROOT/build/ci/default}"
ARM="${AMINETXDUO_IMAGE_ARM:-$(basename "$BUILD")}"

# arm : image path under the build dir : budget in bytes
#
# Set 2026-08-28 at 0.26.1, headroom to the next round 2 KB.  bsdsocket.library
# is 361,428 in the full drawer and 233,928 in the minimal one, both with
# AMINETXDUO_LOG off, which is where they belong.
BUDGETS=(
    # 355,508 with ANXD_CMD_RX_BATCH (the batch reader: post, drain, the
    # settle/hand-up split) -- A1200 iperf RX 399 -> 805 Mbit/s, 2026-09-20.
    # 357,160 with SBTC_ERROR_HOOK called from the outer
    # bsd_nx_leave() and the hook re-read off the base before each
    # deferred call (b1706f18, f5576e57), 2026-09-22.
    # 360,464 with the dead-holder baton reclaim: the port-owned adoption
    # slot pool, handle validation and the unpublished-slot sweep
    # (fcfb0b62, +1,724 over main's 358,696) and the stamp checks in the
    # shutdown wake and the sweep (+44), 2026-09-25.
    # 362,856 with the SYN-cache detach flush (#54), stale multicast rows
    # and per-send loopback (#48, #47) and UDP port sharing in NetX (#38),
    # 2026-09-25 (micro 202,932, minimal 236,892).
    # 363,364 after the #49/#51/#52/#53/#63/#64 fixes on main 6f7cc559,
    # over the 363,000 budget then in force; cancelled CI runs hid it until
    # #67 raised the budget to 364,000 at f2649e22.  363,772 with that
    # dormant-slot eviction, which stops the sixteenth bsdsocket opener
    # waiting forever for a slot (#67), 2026-09-26.
    # 364,016 with the post-beta6 review fixes: the connected-peer snapshot
    # inside the send bracket (#51), the Exec-wait owner lookup, and the
    # teardown socket sweep, failed-open ordering and refused cork stop
    # (#53), 2026-09-26 (micro 203,512, minimal 237,596): 16 over.  363,988
    # after one shared _tx_amiga_sigbit and a dead nc_Signal store removed
    # (#67 code), so the 364,000 budget stands.
    # 364,664 with the bounded S2_OFFLINE: timer-bounded reply wait, abort,
    # and an abandoned request kept with its interface until the device
    # replies (#90, 5473e26e), 2026-09-26 (micro 204,052, minimal 238,240).
    # 365,468 with per-interface TCP ACK policy (#109): config parsing and
    # publishing the WiFi/default-or-explicit ceiling into each NX_INTERFACE;
    # 365,316 once the device-name helpers live once, in sana2_policy.c.
    # 370,828 on e806188f after the F-series correctness fixes: +5,420 over
    # 5f737c30 across 273 commits.  A same-flags rebuild confirmed this is
    # code growth, not diagnostic strings (+60 B of strings >= 8 chars).
    # No feature-preserving cut was identified; HOT_O2=OFF saves ~3.5 KB but
    # changes the measured RX/TX optimization policy.  Keep that trade separate.
    # The stack-safe config repair measured 370,884 (+56) on its final branch.
    # Reviewed GSO frontend: exact 1,620-byte increase approved by turo, 2026-10-29.
    # Batched transmit (AMINETXDUO_TX_BATCH): exact 1,304-byte increase,
    # 372,620 -> 373,924, approved by turo 2026-10-29.
    # In-order transmit launch (#356, the launcher flag on the direct, kick
    # and GSO paths): +88, 373,924 -> 374,012.
    # NetShutdown leaves no usergroup.library behind (#383): +80,
    # 374,012 -> 374,092.
    # Receive window autotuning (#354): +452, 374,092 -> 374,544, pending
    # turo's approval.
    # Lost SACK retransmission repair and RFC 6928/3465 slow start (#354,
    # netxduo #37): +1,132, 374,544 -> 375,676.
    # BeginInterfaceConfig() answers a base with no stack instead of reading
    # an interface through NULL: +8, 375,676 -> 375,684.
    # The transmit queue stops TCP before it overflows (A500 Wi-Fi upload
    # stall, netxduo #38): +208, 375,684 -> 375,892.
    # A lost copy of the RTO walk is resent alone instead of starting a
    # fast recovery (netxduo #39): +388, 375,892 -> 376,280.
    # The adaptive transmit queue limit and the slow-card window fit (A500
    # plipbox ping loss, #401): +820, 376,280 -> 377,100.  Quick devices
    # skip the counting: +56, 377,100 -> 377,156.
    # NETSTATUS_IFQUEUE, the transmit-queue counters for ShowNetStatus and
    # NetMeter: +164, 377,156 -> 377,320.  The rc3 review TCP fixes
    # (netxduo #40): +40, 377,320 -> 377,360.
    # AmiNetXDuo:Devs read only while a member of DEVS: (a removed drawer
    # install left under a system install): +156, 377,360 -> 377,516.
    # Off-link sources ending in .0 or .255 accepted (DA-Player CDDB, #419,
    # netxduo #41): +16, 377,516 -> 377,532.
    # A blocked recv() or accept() gives its adoption slot back while the
    # pool is full (#383): +316, 377,532 -> 377,848.
    # A break ends a wait for an adoption slot, with EINTR (#383): +552,
    # 377,848 -> 378,400.
    # No Signal() into a Task another program removed (#383): +268,
    # 378,400 -> 378,668.
    # Every blocking wait gives its slot back on a full pool, the timer's
    # reply never signals a removed Task (#383): +1,492, 378,732 -> 380,224.
    # An ARexx KILL does not wait for the sb_Lock of a last close that waits
    # for the ARexx host: +88, 380,144 -> 380,232.
    # REQUIRESINITDELAY waits its second: +12, 380,232 -> 380,244.
    # The GSO header fields stored directly at an even destination: +60,
    # 380,244 -> 380,304.
    # A ring whose reads the device refuses is retired, not re-posted in a
    # spin (#437): +32, 380,304 -> 380,336.
    # No directed broadcast on /31 and /32 (netxduo #43) and point-to-point
    # interfaces, AMINETXDUO_PTP (#437): +1,960, 380,336 -> 382,296.
    # IPv6 link-local on a point-to-point link, no DAD and no router
    # solicitation (#437): +312, 382,296 -> 382,608.
    # ADDRESS6, DESTINATION6 and ::/0 on a point-to-point link (#437):
    # +1,900, 382,608 -> 384,508.
    # AF_INET6 == 23 accepted and answered in (bebbo ndk-include): +424,
    # 384,508 -> 384,932.
    # IPv6 prefix routes through a point-to-point peer, an 8-entry table
    # and its lookup (#437): +1,216, 384,932 -> 386,148.
    # A TCP socket readable only when recv() can return data (nx_ready.h):
    # the head's READY mark tested, a 32-bit constant: +8, 386,148 ->
    # 386,156.
    # An out-of-service unit probed once a second and the link marked up
    # when it takes reads again (#457): +208, 386,156 -> 386,364.
    # The receive server, its per-tick slice and the RX_POLL reply kept
    # (#9): +1,592, 386,364 -> 387,956.
    # Opener code called with a6 clobbered (foreign_call.h): +24, 387,956 -> 387,980.
    "default:src/bsdsocket/bsdsocket.library:387980"
    # 41,412 after stateless receive-checksum verification was added to the
    # EL3 and word/long NE2000 direct paths, 2026-09-15.  43,620 with
    # ANXD_CMD_RX_BATCH in the shell (claim, completion, staging copy, the
    # pass-end flush, the command), which the classic cores refuse and so
    # never pay for at run time, 2026-09-20.
    # 44,860 after the 68030 cache guards were scoped to active units
    # (a3292227): the per-unit push/invalidate record, its lookup and the
    # device-side arm/disarm.  A guard that flushed for every unit on a
    # machine with one card paid for cards that were not there, 2026-09-22.
    # 46,016 with the transmit staging at tx_phase and the long-window
    # lead-in word (payload copy in phase on ne2000, el3 and lance).
    # Combined with #438 on main: +16, 46,016 -> 46,032.
    # Opener code called with a6 clobbered (foreign_call.h): +12, 46,032 -> 46,044.
    "default:src/netdev/anxnet.device:46044"
    # 21,724 at the split; 23,032 with the original receive offload (IPv4 and
    # IPv6 verification plus the former driver-side CONTINUES mark); 24,440 in
    # the former batched-reply experiment, plus the held pass and reset
    # counters -- 142 -> 270 Mbit/s between them, 2026-09-15.  26,828 with
    # the idle poller (its task, the clock through /soc, three counters):
    # Fitz read 26.5 -> 31.6 MB/s, iperf in 832 -> 910, 2026-09-17.  27,428
    # with the batch shell, the pass budget and the RBUF overflow counter
    # after the batched reply and the driver-side GRO left: 399 -> 805
    # Mbit/s against main 027a62c8, 2026-09-20.
    # 28,740 after the GIC top half was reduced to acknowledge/mask/signal and
    # the ring, callbacks, PHY and watchdog moved into a schedulable service
    # task.  The extra ownership and lifecycle serialization buy bounded
    # interrupt latency rather than another data-path feature, 2026-09-20.
    # 29,088 on e806188f after the audited device fixes.
    # Batched transmit (AMINETXDUO_TX_BATCH: the batch write path, its pump
    # budget and the GENET batch runner): exact 632-byte increase,
    # 29,120 -> 29,752, approved by turo 2026-10-29.
    # The queue limit and its stops in ami_sana2_get_stats(): +8,
    # 29,752 -> 29,760.
    # The aligned link header copy on the direct receive path: +12,
    # 29,760 -> 29,772.
    # The transmit staging phase and the shared bus lead-in: +84,
    # 29,772 -> 29,856.
    # Measured after the merge: +8, 29,856 -> 29,864.
    # Opener code called with a6 clobbered (foreign_call.h): +12, 29,864 -> 29,876.
    "default:src/netdev/anxgenet.device:29876"
    "default:src/wifipi/anxwifipi.device:56000"
    # +832 bytes for Roadshow's native users/groups ReadArgs syntax, strict
    # /N validation and bounded member-vector sizing: existing UID/GID maps
    # survive installing this usergroup.library without trusting malformed DBs.
    # 10,172 on e806188f after the audited parser fixes.
    "default:src/usergroup/usergroup.library:10240"
    "default:src/tlslib/tls.library:198000"
    # UpdateAmiNetXDuo (#497) is not resident, but the startup block will
    # load it on every boot (BOOT, CONFIRM).  32,648 with CHECK (fetchcore,
    # the manifest parser, Ed25519, SHA-512) and one key, 2026-11-18.  With
    # no release key yet, LTO drops the check and it is 27,040.
    # -> 51,464 the same day with INSTALL: SHA-256, the receipt selection,
    # the container reader, the journal and the swap (updinstall.c); BSS
    # 30,052 -> 38,624 (a 4 KB chunk buffer, the swap paths).  -> 64,140
    # with BOOT and CONFIRM (and the review fixes of #505-#507, #509): the rollback and the commit (updinstall.c),
    # the state, the trial file, the network check and the Uninstall
    # record's block.  These sizes are a build that holds a key (the
    # test-key build); the default arm holds none yet, and LTO drops what
    # only a verified manifest reaches: 56,736 there on 2026-11-19.
    # -> 66,252 with a key (57,644 without) with the startup requester
    # (Install / Later / Skip, Restart now / Later), the daily check and
    # the state's last_check= later= skip= (+2,116; #497 PR 7).
    "default:src/tools/UpdateAmiNetXDuo:67584"
    # 225,876 -> 226,216 on 2026-09-17: the write queue behind the SANA-II
    # ring and its launcher (a round trip in flight for every card: A1200
    # sends 180 -> 275 Mbit/s on the LAN, 12 -> 198 over 26 ms), the 1 MB
    # long-path window, and DEVS: redirected only to what exists.
    # -> 226,788 the same day: the transport checksum written by the card
    # (negotiated TX checksum: the record, pseudo-header sum at launch and
    # per-write metadata callback), A1200 sends 337 -> 462 Mbit/s with the page push it
    # made possible.  -> 227,148: RFC 6675 loss recovery in the fork (the
    # lost accounting, HighRxt, the walk on every duplicate): one drop in
    # ten thousand 63 -> 537 Mbit/s out on the A1200.  -> 227,512: the DNS
    # cache dropped with the server that filled it (nxd_dns.c
    # _nx_dns_cache_drop), so a name does not resolve after NetShutdown.
    # -> 227,696: the SACK tail fix retransmits the second lost tail segment
    # when the first repair is ACKed, instead of waiting for the RTO with no
    # further duplicate ACK possible.
    # -> 227,672: FILTER=EVERYTHING read (three values compared, the
    # promiscuous open flag carried to OpenDevice).  -> 227,804:
    # gethostname() qualifies a dotless name with the domain in force.
    # -> 227,572: the MTU-based datagram caps and bsd_route_mtu() gone, the
    # stack fragments what BSD fragments.  -> 227,916: the versioned transmit
    # metadata callback keeps private state out of SANA-II's io_Flags.
    # 229,560 with the batch reader, 2026-09-20 (see the default row).
    # 231,324 with the SBTC_ERROR_HOOK move, 2026-09-22.
    # 233,024 with the retained SANA-II interface (a device that keeps
    # requests after close is held, not dropped), 2026-09-24.
    # 235,416 with the dead-holder baton reclaim (see the default row),
    # 2026-09-25.
    # 237,348 with the #67 dormant-slot eviction (see the default row),
    # 2026-09-26.
    # 238,240 with the bounded S2_OFFLINE (#90, see the default row).
    # 242,624 on e806188f with the same F-series fixes as the full build.
    # Core recovery adds 188 bytes; exact increase approved by turo, 2026-10-29.
    # GSO frontend adds 8,616 more; this exact increase was approved the same day.
    # Batched transmit adds 1,212, 251,804 -> 253,016, approved by turo
    # 2026-10-29.  In-order transmit launch (#356): +84, 253,016 -> 253,100.
    # usergroup.library unloaded with the stack (#383): +84,
    # 253,100 -> 253,184.
    # Receive window autotuning (#354): +508, 253,184 -> 253,692, pending
    # turo's approval.
    # RFC 6928/3465 slow start (#354, netxduo #37): +36, 253,692 -> 253,728.
    # BeginInterfaceConfig() with no stack: +12, 253,728 -> 253,740.
    # Transmit queue stop for TCP (netxduo #38): +200, 253,740 -> 253,940.
    # The RTO walk's lost-copy repair (netxduo #39): +308, 253,940 -> 254,248.
    # Adaptive transmit queue limit, slow-card window fit (#401): +672,
    # 254,248 -> 254,920.  Quick devices skip the counting: +56,
    # 254,920 -> 254,976.  NETSTATUS_IFQUEUE: +164, 254,976 -> 255,140.
    # The rc3 review TCP fixes (netxduo #40): +24, 255,140 -> 255,164.
    # AmiNetXDuo:Devs only as a member of DEVS: +140, 255,164 -> 255,304.
    # Off-link .0/.255 sources (#419, netxduo #41): +16, 255,304 -> 255,320.
    # A blocked recv() or accept() gives its slot back on a full pool (#383):
    # +420, 255,320 -> 255,740.
    # A break ends a wait for a slot (#383): +472, 255,740 -> 256,212.
    # No Signal() into a Task another program removed (#383): +228,
    # 256,212 -> 256,440.
    # Every blocking wait gives its slot back, the timer's reply never
    # signals a removed Task (#383): +1,372, 256,524 -> 257,896.
    # KILL against a last close: +228, 257,820 -> 258,048.
    # REQUIRESINITDELAY waits its second: +12, 258,048 -> 258,060.
    # GSO header fields stored directly: +60, 258,060 -> 258,120.
    # A refused read retires its ring (#437): +32, 258,120 -> 258,152.
    # /31-/32 broadcast (netxduo #43) and AMINETXDUO_PTP (#437): +1,600,
    # 258,152 -> 259,752.
    # An out-of-service unit probed back into service (#457): +268,
    # 259,752 -> 260,020.
    # The receive server, its per-tick slice and the RX_POLL reply kept
    # (#9): +1,388, 260,020 -> 261,408.
    # Opener code called with a6 clobbered (foreign_call.h): +20, 261,408 -> 261,428.
    # Point-to-point default route and IPCP renegotiation (#483): +120,
    # 261,428 -> 261,548.
    # PLIP driver names (#485): +28, 261,548 -> 261,576.
    "minimal:src/bsdsocket/bsdsocket.library:261576"
    # Combined with #438 on main: +16, 46,016 -> 46,032.
    # Opener code called with a6 clobbered (foreign_call.h): +12, 46,032 -> 46,044.
    "minimal:src/netdev/anxnet.device:46044"
    # 29,088 on e806188f after the audited device fixes.
    # Batched transmit adds 632, 29,120 -> 29,752, approved by turo 2026-10-29.
    # The queue limit and its stops in ami_sana2_get_stats(): +8, -> 29,760.
    # The aligned direct-receive link header copy: +12, -> 29,772.
    # The transmit staging phase and the bus lead-in: +84, -> 29,856.
    # Measured after the merge: +8, 29,856 -> 29,864.
    # Opener code called with a6 clobbered (foreign_call.h): +12, 29,864 -> 29,876.
    "minimal:src/netdev/anxgenet.device:29876"
    "minimal:src/wifipi/anxwifipi.device:56000"
    # 10,172 on e806188f after the audited parser fixes.
    "minimal:src/usergroup/usergroup.library:10240"
    # First budgeted as a shipping profile at 0.28.9: 181,012 bytes.  Raised
    # to 197,632 in beta2: the private status/control implementation is 16 KB
    # and cannot be removed because AddNetInterface, Online and Offline use it.
    # Headroom remains only to the next KiB boundary.
    # +184 bytes in beta5 for hiding and restoring the bare AMITCP port around
    # vendor X-Surf OpenDevice; without it the driver selects its
    # incompatible private AmiTCP copy path and sends no packets.
    # 198,048 measured with the X-Surf-only name check, which leaves AMITCP
    # visible to every other SANA-II driver (2026-09-23).
    # 199,224 with the retained SANA-II interface, 2026-09-24.
    # 201,560 with the dead-holder baton reclaim (see the default row),
    # 2026-09-25.
    # 203,264 with the #67 dormant-slot eviction (see the default row),
    # 2026-09-26.
    # 204,052 with the bounded S2_OFFLINE (#90, see the default row).
    # 208,132 on e806188f with the same F-series fixes as the full build.
    # 209,076 with a blocked recv() or accept() giving its slot back on a
    # full pool (#383).
    # 209,392 with a break ending a wait for a slot (#383).
    # 209,656 with no Signal() into a Task another program removed (#383).
    # 210,756 with every blocking wait giving its slot back and the timer's
    # reply never signalling a removed Task (#383).
    # 210,824 with KILL not waiting for a last close's sb_Lock.
    # 210,832 with REQUIRESINITDELAY waiting its second.
    # 212,048 with the /31-/32 broadcast fix (netxduo #43) and
    # AMINETXDUO_PTP (#437).
    # 212,176 with DESTINATION6 in the interface file keywords (#437).
    # 212,448 with an out-of-service unit probed back into service (#457).
    # 213,948 with the receive server, its per-tick slice and the RX_POLL
    # reply kept (#9).
    # Opener code called with a6 clobbered (foreign_call.h): +16, 213,948 -> 213,964.
    # Point-to-point default route and IPCP renegotiation (#483): +44,
    # 213,964 -> 214,008.
    # PLIP driver names (#485): +24, 214,008 -> 214,032.
    "micro:src/bsdsocket/bsdsocket.library:214032"
    "micro:src/netdev/anxnet.device:46000"
    "micro:src/netdev/anxgenet.device:29120"
    "micro:src/wifipi/anxwifipi.device:56000"
    "micro:src/usergroup/usergroup.library:10240"
    # First budgeted with the fat drawer (-O2 -m68020-60): bsdsocket 475,648,
    # tls 236,180 (crypto68k takes every variant, as `any` does), anxnet
    # 70,476, anxgenet 35,996, anxwifipi 68,612, usergroup 14,124.
    # Built with the profile in pgo/fat (AMINETXDUO_PGO=USE), 2026-12-09:
    # bsdsocket 481,448 -> 589,708, tls 228,360 -> 262,688, anxnet
    # 67,816 -> 69,256, anxgenet 37,852 -> 52,124.  The profile inlines and
    # unrolls what the training ran; anxgenet has no emulated card and no
    # counts, and gets the passes -fprofile-use turns on.  Size is not what
    # the fat drawer is judged on (PiStorm, 68020 and up); the numbers are
    # in the CHANGELOG.
    "fat:src/bsdsocket/bsdsocket.library:620000"
    # rc28 with its A1200 profile and -O2: anxnet 75,164 and TLS 285,920.
    # Retain the compiler's profile-guided inlining and loop optimisations.
    "fat:src/netdev/anxnet.device:76000"
    "fat:src/netdev/anxgenet.device:55000"
    "fat:src/wifipi/anxwifipi.device:71000"
    "fat:src/usergroup/usergroup.library:15360"
    "fat:src/tlslib/tls.library:288000"
    # UpdateAmiNetXDuo in C/fat: 38,288 with CHECK and one key, 2026-11-18;
    # 63,900 with INSTALL the same day; 78,664 with BOOT and CONFIRM.
    # 69,168 without a key with the startup requester (#497 PR 7).
    "fat:src/tools/UpdateAmiNetXDuo:79872"
)

budgeted=0
for row in "${BUDGETS[@]}"; do
    [ "${row%%:*}" = "$ARM" ] && budgeted=1
done

if [ "$budgeted" = 0 ]; then
    echo "image_size=skipped arm=$ARM reason=not_a_shipping_configuration"
    exit 0
fi

if [ ! -d "$BUILD" ]; then
    echo "image_size=skipped reason=no_build dir=$BUILD"
    exit 0
fi

SIZE="${AMIGA_TOOLCHAIN_ROOT:-}/bin/m68k-amigaos-size"
rc=0
seen=0

for row in "${BUDGETS[@]}"; do
    arm="${row%%:*}"
    [ "$arm" = "$ARM" ] || continue
    rest="${row#*:}"
    rel="${rest%:*}"
    budget="${rest##*:}"
    img="$BUILD/$rel"
    name="$(basename "$rel")"

    [ -f "$img" ] || continue
    seen=$((seen + 1))

    bytes=$(stat -c %s "$img" 2>/dev/null || stat -f %z "$img")
    bss=""
    [ -x "$SIZE" ] && bss=$("$SIZE" "$img" 2>/dev/null | tail -1 | awk '{print $3}')

    if [ "$bytes" -gt "$budget" ]; then
        echo "image_size=OVER arm=$arm image=$name bytes=$bytes budget=$budget over=$((bytes - budget))"
        echo "  $name is resident for the life of the machine.  Either take the"
        echo "  bytes back out, or raise its budget in tools/check-image-size.sh"
        echo "  in the same commit and say in the message what bought them."
        rc=1
    else
        echo "image_size=ok arm=$arm image=$name bytes=$bytes budget=$budget spare=$((budget - bytes))${bss:+ bss=$bss}"
    fi
done

if [ "$seen" = 0 ]; then
    echo "image_size=skipped arm=$ARM reason=no_images dir=$BUILD"
    exit 0
fi

[ "$rc" = 0 ] && echo "image_size=PASS arm=$ARM images=$seen"
exit "$rc"

#!/usr/bin/env bash
#
# Everything CI does, in one script, so it can be run before pushing.
# .github/workflows/ci.yml and emulator.yml call THIS; with no arguments it runs
# toolchain, host, host32, cross, web, conformance and survey.  Exit 77 = tested
# nothing.
#
# SPDX-License-Identifier: MIT

set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$ROOT"

BUILD="${AMINETXDUO_CI_BUILD:-build/ci}"
JOBS="${AMINETXDUO_CI_JOBS:-$( (command -v nproc >/dev/null && nproc) || sysctl -n hw.ncpu 2>/dev/null || echo 4 )}"
. tools/cmake-toolchain-cache.sh

# The configurations that must all build.  AMINETXDUO_IPV6, AMINETXDUO_TLS and
# AMINETXDUO_CRYPTO68K_ASM each change the tree, and each has broken while the
# others built.  `default` and `minimal` are the two the archive ships.
# Pull requests build only PR_CROSS_ARMS below; push to main, schedule and dispatch build all.
CROSS_CONFIGS=(
    "default:"
    # Coverage only.  `default` is the shipping arm and dist/make-dist.sh
    # refuses to pack a build with LTO off or -flto missing.  TESTS=OFF rides
    # here because it is the one remaining side of that option and this is the
    # arm with nothing downstream of it, so it is also what makes this the
    # cheap one: a libraries-only tree.  It used to ride on `green`, which is
    # precisely what kept every test in this file out of the realm.
    "nolto:-DAMINETXDUO_LTO=OFF -DAMINETXDUO_TESTS=OFF"
    "noipv6:-DAMINETXDUO_IPV6=OFF"
    # mDNS off is a real code path and not only a smaller library: the browse
    # reaches src/netstack through calls that are not compiled here, and
    # ShowNetServices and the ARexx host's SERVICES both have to build and
    # answer sensibly without them.
    "nomdns:-DAMINETXDUO_MDNS=OFF"
    "notls:-DAMINETXDUO_TLS=OFF"
    # DHCP off was micro's job until micro took DHCP back, and then nothing
    # compiled the other side: 32 guard sites across six files plus the whole
    # of netstack_dhcpv6_off.c would have rotted unbuilt.  A coverage arm keeps
    # them honest without a profile having to want them, which is what the
    # noXXX arms above are for.
    "nodhcp:-DAMINETXDUO_DHCP=OFF"
    # Shipping profiles need the private interface-control operations in this
    # block, but NETSTATUS remains a supported API-floor configuration.  It
    # therefore needs its own compile arm now that micro correctly keeps it.
    "nonetstatus:-DAMINETXDUO_NETSTATUS=OFF"
    # The floor drawer's answer to IGMP. mcast.c is the only caller of NetX
    # Duo's IGMP services, so this arm is what proves the rest of the tree
    # still builds and binds without it, bind() classifies a class D address
    # here and not there.
    "nomcast:-DAMINETXDUO_MULTICAST=OFF"
    # Point-to-point interfaces off: what 1.0.0 may ship.  The image without
    # the option is the tree before it, POINTTOPOINT and DESTINATION inert.
    "noptp:-DAMINETXDUO_PTP=OFF"
    "noasm:-DAMINETXDUO_CRYPTO68K_ASM=OFF"
    # The portable fallbacks for the card-I/O and checksum inner loops.  This
    # is distinct from noasm above, which switches off crypto68k only.
    "nonet68kasm:-DAMINETXDUO_NET68K_ASM=OFF"
    # Same class as the three below, and it went the same way: it changes the
    # layout of AmiRxSlot, and sana2_rx.c wrote a member the option compiles
    # out.  -DAMINETXDUO_RX_VERIFY=OFF did not build at all, and nothing said
    # so, because no arm turned it off.
    "norxverify:-DAMINETXDUO_RX_VERIFY=OFF"
    # Device checksum verdicts are a capability of their own, below GRO.  This
    # proves a conventional-driver-only build: RX_VERIFY stays as its fallback
    # while the RX_FLAGS tag, VERIFIED shortcut and GRO all compile out.
    "nooffload:-DAMINETXDUO_RX_CHECKSUM_OFFLOAD=OFF"
    # GRO off with driver checksum verdicts still on: VERIFIED remains useful,
    # and the held-run code alone compiles out.  (RX_VERIFY=OFF above turns
    # both optional layers off with it.)
    "nogro:-DAMINETXDUO_GRO=OFF"
    # The three TCP option flags that change the layout of NX_TCP_SOCKET and
    # are in no arm above.  SACK=OFF did not compile at all until it was built
    # here, and with all three on by default these arms are also the only place
    # each of them is compiled without the others.
    "nosack:-DAMINETXDUO_TCP_SACK=OFF"
    # Timestamps default OFF since the read rate measured +5.4% and +6.8%
    # without them, so this arm is the ON side: the one place the option's
    # code, and the NX_TCP_SOCKET layout it changes, is compiled at all.
    "ts:-DAMINETXDUO_TCP_TIMESTAMP=ON"
    # The NetX Duo counter families, which ship off.  This arm is the only
    # place their code compiles at all, and they are how a retransmit or a
    # duplicate segment gets counted when a diagnosis needs the number.
    "nxcounters:-DAMINETXDUO_NX_COUNTERS=ON"
    "nowscale:-DAMINETXDUO_TCP_WINDOW_SCALING=OFF"
    # The serial diagnostic log, which every shipping build leaves out because
    # bsdsocket.library stays resident and the sentences are 27,948 bytes of
    # it.  This is the only arm that compiles them, and the only place
    # check-no-diag-strings.sh sees its ON answer; without it a bug-report
    # build could stop working and nothing would say so.
    "log:-DAMINETXDUO_LOG=ON"
    # The allocation census. Off in every other arm, so this is the only place
    # its side table, its redirect of ami_alloc and the reports it hangs off
    # bsd_lib_expunge are compiled at all. It is the instrument that finds a
    # leak nobody wrote a test for, and an instrument that stops building is
    # the one nobody notices.
    "census:-DAMINETXDUO_ALLOCCENSUS=ON"
    "zz9000:-DAMINETXDUO_ZZ9000=ON"
    # ONE PER-CPU ARM, and only one.  There used to be three -- m68000, m68040
    # and m68060 -- because the archive shipped a library per CPU and each had
    # to compile; that is over, one build serves every 68k and chooses its
    # inner loops from AttnFlags at init, so `default` IS the shipping arm.
    #
    # 68060 came back because it is not a tuning choice.  -DAMINETXDUO_CPU is a
    # cache variable with a STRINGS list, so it is a configuration a user can
    # select, and of the five values it is the only one whose flag names a
    # different TARGET: 68000 and `any` are -m68000, which `default` compiles,
    # 68020 and 68040 are -m68020 whose extra instructions the default arm
    # already assembles in src/net68k and src/crypto68k, and -mcpu=68060 is a
    # part with instructions REMOVED.  Nothing built it, so nothing noticed
    # that src/common/ami_udivdi3.c left the assembler in 68000 mode for the
    # rest of the file and the whole tree stopped building for it.  One arm,
    # ~18 s of the cross stage on a 24-core host, one arm among the rest.
    "cpu68060:-DAMINETXDUO_CPU=68060"
    # THE SMALL-MACHINE INTERFACE TIER, and it is here for the same reason
    # norxverify and nosack are: the option changes a LAYOUT.
    # NX_MAX_PHYSICAL_INTERFACES sizes the NX_INTERFACE array inside every
    # NX_IP and NX_MAX_IPV6_ADDRESSES follows it, AMI_CFG_MAX_ATTACHED sizes
    # our own per-slot tables, and the two have to agree in every translation
    # unit or an index runs off the end of an array.  The shipped number is
    # four; nothing else would ever compile two, and a build option nothing
    # compiles is a build option that has stopped working.
    "if2:-DAMINETXDUO_MAX_INTERFACES=2"
    # The second drawer in the archive, and the only arm here that turns more
    # than one thing off at once.  Every option above is a separate arm because
    # each has its own compile-time surface; this one exists because the
    # combination is what a user downloads, and the arms above do not cover it
    # BPF=OFF appears nowhere else at all, and the interactions between five
    # of them appear nowhere else at all.  It must stay byte-for-byte the
    # options CMakePresets.json gives the build/release-minimal tree.
    "minimal:$("$ROOT/tools/preset-options.sh" minimal)"
    #
    # The floor under the floor.  It is the minimal drawer with DHCP, the
    # classic resolver and raw sockets retained, while less-used APIs are off.
    #
    # WHAT IT TURNS OFF IS WHAT THE CORPUS DOES NOT CALL, 2026-09-09.  Every
    # option here is checked against docs/aminet-survey/lvo-usage.tsv, 833
    # attributed binaries:
    #
    #   off, 0 callers   ROUTING (5 vectors), ADDRALLOC (4), NETMONITOR (2),
    #                    NETSTATUS, ADDRINFO, BPF, the mbuf and ipf blocks
    #   ON, measured     DNS         gethostbyname 607, gethostbyaddr 177
    #                    HANDOFF     ObtainSocket 173, Dup2Socket 83
    #                    RAWSOCKET   48 binaries, invisible to any LVO count
    #
    # The three ON rows were off until this change; `microcompat` existed to
    # carry two of them and is now the same arm, so it is gone.  This preset is
    # the micro drawer shipped in the archive and offered by the Installer.
    "micro:$("$ROOT/tools/preset-options.sh" micro)"
    # The fourth drawer: the full stack at -O2 -m68020, drivers and commands
    # included.  Same options as build/release-fat.
    "fat:$("$ROOT/tools/preset-options.sh" fat)"
    # THE FOUR ARMS BELOW EXIST BECAUSE EIGHTEEN OPTIONS WERE COMPILED BY
    # NOTHING AT ONCE, and one of them, AMINETXDUO_RXPROBE=ON, had not compiled
    # for as long as it took someone to type it by hand.  Grouped rather than
    # one arm each: eighteen cross builds is a build cost nobody would pay, and
    # the gate that keeps them here, tools/check-option-coverage.sh, asks only
    # that each option's other side is compiled somewhere.
    #
    # Eight diagnostics that only ADD -- counters, two probes, a symbol table,
    # the sampling profiler.  None changes a struct a shipped image lays out,
    # so one build compiles them all and a break in any is a break in this arm.
    # AMINETXDUO_STACKPROBE rides here because it is exactly that shape: it
    # paints a command's stack at entry and reports the high-water mark at
    # exit, and a shipping command carries neither the code nor the calls.
    # AMINETXDUO_KEEP_LTO_TEMPS too: it keeps the LTO partition objects for
    # geiger-report and changes no byte of any binary.
    # The serial log is NOT among them and is in no shipping build: it is OFF
    # by default (CMakeLists.txt) and has the `log' arm below to itself, which
    # is why AMI_ERROR/WARN compile to do { if (0) ... } while (0) everywhere
    # else.  A failure a user must see takes an event, not a diagnostic line.
    "instr:-DAMINETXDUO_KEEP_SYMBOLS=ON -DAMINETXDUO_NXCENSUS=ON -DAMINETXDUO_SCHEDCOUNT=ON -DAMINETXDUO_RXPROBE=ON -DAMINETXDUO_SANA2_PROBE_RAW=ON -DAMINETXDUO_PROFILER=ON -DAMINETXDUO_RX_VERIFY_STATS=ON -DAMINETXDUO_NX_ERROR_CHECKING=ON -DAMINETXDUO_STACKPROBE=ON -DAMINETXDUO_KEEP_LTO_TEMPS=ON"
    # The profiler's attribution aid, on its own arm.  It CANNOT ride `instr`:
    # -fno-inline-functions-called-once is the whole point of it, and `instr`
    # is the arm check-hot-calls.sh reads to assert that the per-frame receive
    # helpers are still INLINED.  Putting both on one arm made that gate fail
    # on _ami_bpf_tap_rx the first time it ran, which is the gate working.
    "noinline:-DAMINETXDUO_PROFILER=ON -DAMINETXDUO_PROFILER_NOINLINE=ON -DAMINETXDUO_LTO=OFF"
    # Shipping options plus a symbol table, and nothing else.  This is the arm
    # check-hot-calls.sh reads: the claim it makes is about the image users
    # get, so it cannot be answered by an instrumented build.
    "symbols:-DAMINETXDUO_KEEP_SYMBOLS=ON"
    # One RTO estimator in three options: early retransmit and the tail loss
    # probe both read what TCP_RTT measures, so RTT=OFF with either of the
    # other two ON is not a configuration to defend.  All three off together
    # is, and it is the only side `default` does not compile.
    # The cork's append fast path compiles here, with the cork, so both of
    # the cork's sides have an arm and the fast path is never the only one.
    "tcpextra:-DAMINETXDUO_TCP_RTT=OFF -DAMINETXDUO_TCP_EARLY_RETRANSMIT=OFF -DAMINETXDUO_TCP_LOSS_PROBE=OFF -DAMINETXDUO_TCP_CORK=ON -DAMINETXDUO_TCP_CORK_FASTPATH=ON"
    # Six datapath alternates.  Each SWAPS an implementation -- a checksum, a
    # completion path, a collect policy, an -O2 file list -- and none of them
    # resizes a structure, so unlike nosack/norxverify they do not each need
    # their own tree to be compiled honestly.  The small-write cork rides here
    # too: it grows NX_IP and AmiSocket, but for every translation unit at
    # once, so an arm of its own would prove nothing this one does not.
    "pathswap:-DAMINETXDUO_NET68K_CHECKSUM=OFF -DAMINETXDUO_NXCACHE=OFF -DAMINETXDUO_IP_ID_RANDOMIZATION=ON -DAMINETXDUO_HOT_O2=OFF -DAMINETXDUO_RX_DIRECT_COMPLETE=ON -DAMINETXDUO_TX_LAZY_COLLECT=OFF -DAMINETXDUO_TCP_CORK=ON"
)

# The pull-request subset: what ships.  `default` is built by the tier1 job;
# fat, minimal and micro are the other archive drawers; zz9000 is the shipped
# ZZ9000 driver.  `symbols` is here because check-hot-calls.sh answers on no
# other arm (it skips LTO=OFF, instrumented and stripped images), and it is a
# regression gate on the shipped image, so it has to see every change.  The
# option-coverage arms run on push to main, the schedule and dispatch.
PR_CROSS_ARMS=(fat minimal micro zz9000 symbols)

# WHAT THE HOST STAGES BUILD IS NOT WRITTEN DOWN HERE ANY MORE.
#
# It used to be a hand-kept array, and three times a test was registered whose
# binary the array did not name.  Each time it passed in a working tree, where
# the binary was already lying about from an earlier build, and each time CI
# reported "Not Run" on a clean configure: the netdev host tests, then rfbgen
# and rfbbench under rfb_roundtrip, then test_netdev_el3.  A list with no
# mechanical relationship to what it mirrors drifts, and this one did.
#
# cmake/HostTests.cmake wraps add_test() and computes the targets from the
# registrations, writing them to host-test-targets.txt in the build directory.
# host_test_targets() below reads that file.  Adding a test now needs no edit
# here at all, and a registration naming a target that does not exist is a
# FATAL_ERROR at configure rather than a "Not Run" after the build.
#
# Read per build directory, not once: the sanitize configure can select a
# different set from the plain one, and used to be given the plain one's.
host_test_targets() { # builddir
    local f="$1/host-test-targets.txt"

    if [ ! -s "$f" ]; then
        fail "no $f: the configure did not write the host test target list," \
             "so cmake/HostTests.cmake did not run"
        return 1
    fi
    tr '\n' ' ' < "$f"
}

# How many ctest cases those targets register between them.  It is not the
# number of targets: test_crypto68k and friends register several each.
#
# THE NUMBER AND THE SUITE MOVE TOGETHER, and the check below is exact for
# that reason.  It used to be "fewer than this is a failure", which sounds
# safer and is not: every test added without touching this line left one more
# test's worth of slack, so by 2026-08-11 the bar was 47 against 49 real
# tests and two could have gone missing unnoticed.  A gate that drifts below
# what it guards is a gate that has already failed.
#
# Adding a test therefore turns CI red until this is raised.  That is the
# maintenance the gate is made of, and it is one line.
# 116, plus netdev_ne2000, pool_window, netdev_beginio and perf_stallgaps.
# 123 with perf_prof_report.
# Two branches raised this against the same base on the same day; the merge
# is the SUM of what each added, not the larger of the two numbers.
# 121, plus netdev_lance_csr.
# 122, plus usergroup_credentials, usergroup_db, usergroup_ids, usergroup_misc (amend in place: BACKLOG cites lines).
# 127, plus fuzz_cis_seeds and fuzz_cis_sweep.
# 129, plus netdev_cmds.
# 130, plus netdev_isapnp.
# 131, plus netdev_dp8390.
# 132, plus netdev_diag.
# 133, plus netdev_unit.
# 134, plus ami_random.
# 138, the count before the round trip was sharded.
# 381, and that is the shard: rfb_roundtrip was ONE case and 90% of this run
#      (95% of the sanitizer one), at 29.27 s and 93.51 s on the CI runner.
#      It is now 4 rfb_captures parts, which generate the corpus between them,
#      plus 3 tile sizes x 2 layouts x 10 slices of the captures x 4 slices of
#      the strategy table.  The union of those 240 is the sweep that was there
#      before -- checked by diffing the sharded output against the unsharded,
#      464 identical strat= lines, and the four generator parts write the same
#      29 files byte for byte as one whole run.  Change RFB_SHARDS,
#      RFB_SGROUPS or RFB_GEN_PARTS in src/rfb/CMakeLists.txt and this moves
#      with them.
#      382 with test_tool_wait, which covers the DHCP readiness policy the
#      0.27.2 fix turns on.
#      383 with test_loghook: SBTC_LOG_HOOK, and the contexts it is not
#      called on.
#      384 with test_config_routes_host: persistent Roadshow route startup,
#      DHCP retry and explicit deletion precedence.
#      385 with test_netdev_dtree: Emu68's device tree read over a tree built
#      in memory -- the /scb ranges translation, the GIC interrupt number,
#      the station address, the PHY, and the memory@0 check.
#      386 with test_netdev_verify: the shared netdev_verify.c (37b22054)
#      checks IPv4/IPv6 headers and TCP/UDP sums for every direct-path core
#      388 with test_route_priority: the interface file's PRIORITY at the
#      real _nx_ip_route_find() and _nx_ip_gateway_address_set(), two cards
#      on one subnet
#      389 with test_tcp_lossrecovery: RFC 6675 recovery of a hole the peer
#      described, at the real send, acknowledgment-check and retransmit
#      code -- the A1200's 63 Mbit/s at 0.01 % loss, before and after
#      390 with test_tcp_slowstart: the RFC 5681 3.1 initial threshold at
#      the real handshake handlers -- slow start reaches a 534 KB peer
#      window in a dozen round trips, not three hundred
#      406 with the _seq31/_seq32 arms of the eight TCP host tests: the same
#      scenarios with the sequence numbers straddling 2^31 and 2^32, where
#      Roadshow 1.15 wedges a sender (zz9000-firmware #29)
#      407: the tally above lands one under a clean host configure -- ctest -N
#      counts 407, all passing (verified 2026-09-19 on x86_64); a universal
#      netstack arm the seq-arm accounting missed, corrected here
#      408 with test_netdev_extension: the private record's version/size gate,
#      callback ownership and fail-closed transmit-checksum negotiation
#      409 with test_handoff: listener sockets follow the AmiTCP/Roadshow
#      ReleaseSocket/ObtainSocket contract
#      412 with test_interface_claim (c4976ede) and test_config_runtime
#      (4f7b251b), and one the 409 tally had already missed: ctest -N counts
#      412 on x86_64 for host and sanitize alike (2026-09-20, local and the
#      runner), and the runner's list is the local list.
#      414 with test_httphead and test_httpxml: the request-head pass and
#      the WebDAV XML skimmer, split out of httpd.c so they can be run here
#      417 with test_slot, test_iptype and test_dhcp_wire: interface slot
#      placement, the IPTYPE scans and the DHCPv4 option bytes, split out of
#      netstack.c on the same rule
#      419 with test_netdev_lookup and test_netdev_trace: which unit an
#      Open() names, and the beam clock's sums, split out of netdev_device.c
#      422 with test_netdev_genet_ring, test_netdev_genet_phy and
#      test_netdev_genet_words: the ring sums, the PHY decisions and the
#      register words, split out of genet.c
#      423 with test_httpstatus: the status-code to reason-phrase table,
#      split out of httpd.c on the same rule
#      424 with test_httpiperf: the /iperf URI decode (directions, seconds,
#      dotted peer), split out of httpd.c on the same rule
#      425 with test_netdev_zz9000: the receive copies read the card window
#      longword aligned, on both paths
#      427 with test_errno_hook and test_errno_hook_nocache: SBTC_ERROR_HOOK
#      runs from the outer bsd_nx_leave(), never inside the bracket, over
#      the cached bracket and the plain one
#      428 with test_sana2_open_policy (c9a6ea09): only X-Surf drivers hide
#      the AMITCP port during OpenDevice, in every shipping profile
#      429 with test_netprefs_layout: NetPrefs geometry from font metrics,
#      split out of netprefs.c
#      430 with test_profreport: profreport.py maps .text.<name> sections to
#      their function under -ffunction-sections (merged into
#      perf_geiger_report with perf_prof_report at 621)
#      432 with test_tcp_cork_send and test_sockopt_cork: the cork's
#      NX_NO_WAIT send from the IP thread at the real send path, and
#      TCP_NODELAY 0 through options.c with AMINETXDUO_TCP_CORK
#      433 with test_expunge_cork: the stack kept, not torn down, while the
#      cork's IP pass is in flight
#      434 with test_netdev_dp8390_wait: the overwrite stop delay driven
#      through the real netdev_clock.c, over the timed, untimed and stalled
#      beam shapes
#      435 with test_iface_retain: a removal whose SANA-II device keeps
#      requests is AMI_NET_ERR_RETAINED, and the unload waits for the last hold
#      436 with test_pool_stride: NetX's own nx_packet_pool_create() carves
#      exactly the planned pool, 4096 on the clamp and not 4106
#      438 with tcp_mss_peek and tcp_mss_peek_timestamps: the MSS read without
#      the IP mutex is the answer nx_tcp_socket_mss_get() gives, in every state
#      440 with statusreport_allowlist and statusreport_passive: the status
#      report prints no secret, no address without ADDRESSES, and opens nothing
#      441 with perf_rsgap: the Roadshow RX-gap verdict and its peer sender
#      442 with adopt_pool_wake: the pool's shutdown wake signals a parked
#      waiter and clears a recycled address without a Signal
#      443 with adopt_pool_sweep: an unpublished slot whose claimer's address
#      now holds another Task is freed; a live claimer's is kept
#      444 with test_romtag: rt_Name read from a driver file without loading it
#      446 with netstatus_ifdevices and tool_ifdev: the device path whole
#      through NETSTATUS_IFDEVICES, nsi_Device from a library without it
#      450 with syncache_detach_v4/_v4reuse/_v6/_v6accept: a SYN-cache entry
#      on a detached interface (#50)
#      452 with syncache_detach_keep/_v6delete: detach keeps other interfaces'
#      entries, a lone IPv6 address delete drops its own (#50)
#      456 with syncache_detach_gap/_driver/_late/_v6late: a SYN taken during
#      or after a detach or address delete records nothing (#50)
#      457 with mcast_slot_epoch: BSD rows expire when a NetX slot is detached
#      458 with mcast_sender_loop: sender-side multicast loopback is per socket
#      459 with libfit_decision: a bsdsocket.library that cannot load is named
#      as memory from the free figure before the open (#55)
#      460 with toolchain_a5_frame_gate: cmake/check-a5-frame.cmake's
#      verdicts on the beta5 clobber and on an exg pair (#58)
#      461 with udp_share: the NetX Duo shared-socket multicast fan-out (#38)
#      462 with bind_share: bsd_bind's wildcard-only port-share opt-in (#38)
#      463 with mcast_share_loopback: the multicast clone reaches the co-bound
#      sibling, responder-primary topology, on the host (#38)
#      464 with mcast_share_2sock: the sender-is-primary topology the guest
#      t_test_udp_reuseport drives, the shape the fan-out must serve (#38)
#      465 with scope_slot_epoch: stored IPv6 zones expire when a NetX slot
#      is detached (#51)
#      466 with raw_mcast_send: a raw IPv4 group send honours
#      IP_MULTICAST_TTL and IP_MULTICAST_IF (#49)
#      467 with accept_refused_waits: a blocking accept waits past a peer its
#      bind refuses (#52)
#      468 with adopt_pool_evict: a full pool takes back a dormant cached
#      adoption (#67)
#      469-471 with exec_wait_owner: one Task's dormant cached thread is not
#      taken for the thread holding the baton (release, acquire, nested)
#      472 with closing_forget: a parked socket outlived by its stack is
#      forgotten, not swept into the next one (#53)
#      473 with sana2_copy_netx: a padded short TCP frame copied in more than
#      one S2_CopyFromBuff call keeps a correct checksum (#89)
#      474 with dhcp_lease_option_regression: the requested lease is the one
#      option 51 in DISCOVER/REQUEST (F-030); 475 with netmon_dead_owner: the
#      dead-task sweep detaches monitor hooks (F-050).  Both merged without
#      this number, which left main's host stage failing at 475 against 473.
#      476 with nslookup_budget: TIMEOUT as exactly secs * 5 slices (F-170)
#      477 with paysum_verdict: a receive with LEN moves exactly LEN (F-174)
#      478 with nslookup_txt: a TXT record past 255 bytes says so (F-171)
#      479 with onoff_pick: a driver name without UNIT finds its only
#      interface, whatever the unit (F-172)
#      480 with route_match: DeleteNetRoute finds a static /0 by 0.0.0.0 and
#      an explicit mask only by an exact static row (F-133)
#      481 with tls_time_window: a DateStamp day count is bounded before it
#      is multiplied, so a 32-bit wrap is not a known date (F-301)
#      482 with tls_store_coherent: the root read takes index and
#      certificate from one open, so a replaced store is never read at the
#      old offsets (F-300 D1)
#      483 with icmp6_filter_nocmsg: an IPV6=ON, CMSG=OFF build's raw ICMPv6
#      socket starts with the pass-all filter (F-036), x86_64 only
#      484 with nx_nest_task: a second Task on a held bsd_nx_enter()
#      bracket is refused, not nested (F-042), x86_64 only
#      485 with aam_delete_inflight: DeleteAddrAllocMessage() on a message a
#      worker still owns orphans it for the worker to free (F-029), x86_64 only
#      486 with test_mask: a static interface with no NETMASK line gets the
#      same /24 the start-up pass substitutes (F-019)
#      487 with gateway_override: a route command's default gateway survives a
#      DHCP reconcile landing between its NetX call and its override (F-017)
#      488 with unbracketed_close: CloseSocket() and bsd_close_all() without
#      a bracket leave no leaked socket naming the closing base (F-059),
#      x86_64 only
#      489 with raw_hdrincl6: IP_HDRINCL to an IPv6 destination translates
#      the caller's header instead of sending it as payload (F-061), x86_64
#      only
#      490 with netstatus_selector, 491 with traceroute_wait (all hosts);
#      492 with deferred_release, 493 with netstatus_hostsource (x86_64 only);
#      494 with devicehome_rewrites_only_ours, 495 with iface_remove (all
#      hosts).
#      496-497 with thread_create_status: the ThreadX core returns the port's
#      TX_THREAD_STACK_BUILD_STATUS, so a create with no Exec Task fails (N-001)
#      498-499 with arp_periodic_expiry and arp_periodic_deleted (N-007, all
#      hosts).
#      500 with icmpv6_validate_tail (N-010): the ICMPv6 ND option-tail
#      validator contract test.
#      501-503 with ip_detach_routes, ip_detach_routes_full and
#      ip_detach_ndlock (N-015, N-014; all hosts, ndlock with IPv6).
#      504 with ip_detach_mld (N-024; all hosts, with IPv6).
#      505-506 with ipv6_prefix_canonical and ipv6_prefix_range (N-021,
#      N-022; all hosts, with IPv6).
#      507 with ipv6_packet_copy (N-020, actual target-width copy contract).
#      508 with tcp_reuse_ring (N-028): reuse must preserve the bound bucket.
#      509 with tcp_transmit_cleanup (N-032, all hosts).
#      510 with raw_v6_lock (N-036/N-037, x86_64 only); 511-516 with the
#      six raw_source_send arms (N-036/N-037, all hosts, with IPv6).
#      517-519 with the three ipv6_delete_tcp arms (N-038, all hosts, with
#      IPv6).
#      520 with icmpv4_error_quote (N-009): the ICMPv4 error-message quote
#      length is bounded to the offending datagram's contiguous extent.
#      521 with ip_dispatch_drop_account (N-023): the dispatcher un-counts a
#      dropped packet exactly once (ESP-with-IPsec-off and exact-length
#      extension-header drops).
#      522 with ipv4_noaddr_account (N-019): the no-address IPv4 receive arm
#      does not decrement delivered/bytes it never credited (non-UDP wrap).
#      523-533 with the eleven ipv6_source_snapshot arms (N-039, all hosts,
#      with IPv6).
#      534-536 with dns_cache_drop_regression, dns_cache_aaaa_regression and
#      dns_ptr_owner_regression (N-056, N-057, N-058; all hosts).
#      537 with dns_search (N069): the search-list walk spends one budget,
#      hosts-only once it is gone.
#      538 with netstatus_system_order (N-077: NETSTATUS_SYSTEM counts the
#      openers before bsd_nx_enter(); x86_64 only).
#      539 with errno_hook_reduced_probes (N-072): the SBTC_HAVE_* probes with
#      the four optional API families compiled out (all hosts).
#      540 with dhcp_bounds (N-060): the DHCP option walker's truncated-option
#      off-by-ones and zero-length underflow, at the zero/one/exact-fit
#      boundaries and the truncated/empty rejections.
#      541 with dhcp_conflict_drain (N-059): the DHCP conflict-flag drain
#      claims each pending bit before declining it, so a conflict after the
#      claim survives (Linux x86_64 only: MAP_32BIT).
#      542 with tls_cert_request_bounds (N-113): the CertificateRequest
#      parser against messages flush with a PROT_NONE page (all hosts).
#      543 with tls_remote_cert_bounds (N-116): the Certificate message
#      parser against the same guard page (all hosts).
#      544 with tls_clienthello_lists (N-115): the server's ClientHello
#      group and signature-algorithm lists against a guard page (all hosts).
#      545 with tls13_handshake_fault (N-107/N-109): the TLS 1.3 handshake
#      send-builders' benign-fault contract -- the failed builder's status is
#      returned unchanged, the packet is released exactly once by the caller,
#      no record is sent, and a record-send failure is not double-freed.
#      546 with tls13_handshake_fault_shipping: the same contract without
#      the optional server client-certificate feature, as in shipped images.
#      547 with tls_x509_field_bounds (N-128/N-129/N-130/E-234): the X.509
#      certificate parser on re-encoded certificates (all hosts).
#      548 with ccm_contract (N-147/N-148): AES-CCM against independent
#      known answers across the 255/256 counter carry (all hosts).
#      549 with tls_ec_keygen_status (N-156): ECDH setup and ECDSA sign
#      return a failed key-pair generation's status and call nothing after
#      it (all hosts).
#      550 with tls_hkdf_extract_ptr (N-160): HKDF EXTRACT refuses a NULL
#      output or a NULL IKM with a length before touching its context
#      (all hosts).
#      551 with tls_send_record_ownership (GHSA-8w5x-ff58-2fr2): a TLS
#      record's packet chain is left alone once TCP has accepted it, and
#      wiped only on a failed send (all hosts).
#      553 with syncache_cookie_ulong64/_cache_ulong64: the SYN cache's
#      cookie, counter wrap, carry and cache with ULONG 64 bits wide
#      (all hosts).
#      554 with tcp_rxpass: what a burst leaves below the ACK threshold is
#      acknowledged when the receive pass ends (all hosts).
#      555 with sana2_ackpace: which acknowledgments ACKPACE holds and when
#      it releases them (all hosts).
#      556 with netmeter_arithmetic: NetMeter's rate and total text and the
#      byte-count delta across its carry (all hosts).
#      557 with console_clipboard_text: the console clipboard's UTF-8 and
#      ISO-8859-1 conversion and FORM FTXT (all hosts).
#      558 with dhcpv6_attach: dynamically added DHCPv6 interfaces start
#      their worker, preserve one binding, and release it on removal.
#      561 with NetWireless's Wireless.prefs text, WPA key (IEEE 802.11i
#      Annex H) and signal/security modules.
#      562 with netprobe_pcmcia_kind: InstallNetProbe calls a PC Card an
#      NE2000 by anxnet.device's rule, less the 802.11 cards.
#      563 with NetWirelessPrefs' font layout and hidden passphrase.
#      565 with application_memory: the port arena allocation and the
#      link-time library override, one per arena size.
#      566 with ssh_console_text: the ssh client's UTF-8 conversion and OSC
#      filter (all hosts).
#      567 with text_codeset: the shared codeset <-> UTF-8 module (all hosts).
#      569 with tools_refcompat_quiet and tools_refcompat_reference: the
#      AmigaDOS Command Reference QUIET return code and templates.
#      570 with tools_refcompat_arpfile: arp FILE's record rules.
#      571 with tools_refcompat_onlink: DONTROUTE's on-link rule, 127/8.
#      572 with tools_refcompat_addif: AddNetInterface's TIMEOUT tool type
#      and its per-launch Workbench log name.
#      573 with dhcp_request_restart_regression (#306): REQUESTING gives up
#      after the retransmission window and starts again with a new XID.
#      574 with soak_orphan_baton_identity: reject retained or invalid baton
#      ownership without mistaking a valid recycled pool slot for the orphan.
#      575 with addrinfo_dns_policy: default IPv4 LAN DNS query policy and
#      source-aware ordering of A/AAAA answers (x86_64 shim only).
#      576 with arp_lan_chatter (#354): ARP between other hosts leaves the
#      peer's entry in place (all hosts).
#      578 with adopt_suspend_clean and adopt_suspend_latched: the suspend
#      clears the run signal with SetSignal() only when it is latched.
#      584 with netdev_tx (the write path and its pump) and the _no_batch
#      builds of sana2_tx, sana2_device, netdev_cmds and netdev_extension:
#      the configuration without AMINETXDUO_TX_BATCH (all hosts).
#      589 with netsim_tcp_clean, _bottleneck, _loss, _reverse and _shallow
#      (#354): two NetX Duo stacks over a simulated link (all hosts).
#      590 with netsim_tcp_shallow150k (#354): the 150 KB queue a repair
#      retransmission was lost in (all hosts).
#      591 with netsim_tcp_wan (#354): 300 Mbit/s at 40 ms both ways, the
#      receive window autotuning grows (all hosts).
#      592 with tooltz_locale_zone (#362): the zone sntp takes from Locale,
#      never saved, saved east and saved west (all hosts).
#      593 with netenv_configuration (#402): IPv4/IPv6 projection and
#      changed-value publication/withdrawal (all hosts).
#      594 with config_devs_redirect: the NetInterfaces drawer each install
#      layout reads, a stale drawer outside DEVS: included (all hosts).
#      595 with bsd_job_lock (#383): an interface job blocked in its driver
#      leaves OpenLibrary and the status calls free (x86_64 only).
#      596 with toolchain_lock_order_gate: static lock-order and
#      lock-across-blocking-call checker regression tests (all hosts).
#      597 with ptp (#437): point-to-point next hop, host route and default
#      route against the real route lookup (all hosts).
#      598 with ptp6: a point-to-point link-local without a MAC, no DAD, no
#      router solicitation, no address resolution (all hosts).
#      599 with af_inet6_23: AF_INET6 == 23 beside 28 at every family
#      entry and exit (x86_64 only).
#      600 with addif_link (#457): AddNetInterface holds a Wi-Fi interface
#      back until the card has joined (all hosts).
#      605 with updver_order, updmanifest_refusals, updsig_ed25519 and
#      fuzz_updmanifest_{seeds,sweep} (#497): the updater's version order,
#      manifest parser and signature check (all hosts).
#      606 with updcheck_verdict (#497): UpdateAmiNetXDuo CHECK's settings,
#      flavour, URLs, date and verdict over signed manifests (all hosts).
#      608 with updinstall_select and updinstall_journal (#497):
#      UpdateAmiNetXDuo INSTALL's receipt, three-way selection, container
#      headers, journal, and the swap cut after every step (all hosts).
#      609 with updinstall_trial (#497): UpdateAmiNetXDuo BOOT's rollback
#      and CONFIRM's commit cut after every step, the state and the
#      Uninstall record (all hosts).
#      612 with updkeys_release, updkeys_testkey and
#      updverify_refuses_test_key (#497): the release build holds the
#      release key only, the scenario build the TEST key only (all hosts).
#      616 with updverify_refuses_long_sig, _refuses_long_manifest,
#      _cmp_newer and _cmp_older (#497): the host check keeps the tool's
#      limits and its version order (all hosts).
#      617 with compat_clock: ami_millis() over an E-Clock reading a CIA
#      period behind the one before it, and across a real wrap (all hosts).
#      621 with httppng_stored_deflate, httpagent_endpoints,
#      httpagent_api_json and amiga_client_stub: the /screen.png writer, the
#      routes, parameters, job states and /api listing of httpd's endpoints,
#      and tools/amiga against a stub server (all hosts).
#      622 with httprtgcvt_rows: the console's card-to-wire pixel conversion
#      against a per-pixel reference (all hosts).
#      621: perf_prof_report and perf_profreport become one test,
#      perf_geiger_report, when both report tools they checked are replaced
#      by Geiger's geiger-report (all hosts).
HOST_TESTS_EXPECTED=621
case "$(uname -m)" in
    x86_64|amd64) ;;
    # test_inet, test_route, test_expunge, test_expunge_cork, test_select,
    # test_rxdirect, test_sockopt, test_sockopt_cork, test_neighbour, test_dhcp6,
    # test_ifdevices, test_usergroup_hold, test_bind_share and test_handoff
    # (8ff3cc92), test_mcast_loop, test_mcast_epoch, test_scope_epoch,
    # test_raw_mcast_send, test_accept_refused (#52), test_closing_forget
    # (#53), test_netmon (F-050), test_icmp6_filter_nocmsg (F-036),
    # test_nx_nest (F-042), test_aam_delete (F-029),
    # test_unbracketed_close (F-059), test_raw_hdrincl6 (F-061),
    # test_deferred_release (F-059), test_hostsource (F-088),
    # test_raw_v6_lock (N-036), test_netstatus_order (N-077), and
    # test_addrinfo_dns, test_tcp_autotune and test_joblock (#383),
    # test_af_inet6_23, all
    # x86_64-only for
    # the reason in
    # tests/bsdsocket/CMakeLists.txt:
    # elsewhere the host's LONG is eight bytes and no structure in them has
    # the target's shape.
    # Subtract the x86_64-only bsdsocket fixtures here.
    *) HOST_TESTS_EXPECTED=$((HOST_TESTS_EXPECTED - 34)) ;;
esac
# The conflict-drain fixture uses Linux's MAP_32BIT, not merely x86_64.
# Darwin arm64 registers 543; Darwin x86_64 registers 575 on this tree.
case "$(uname -s):$(uname -m)" in
    Linux:x86_64|Linux:amd64) ;;
    *) HOST_TESTS_EXPECTED=$((HOST_TESTS_EXPECTED - 1)) ;;
esac

# The on-Amiga harnesses this stage runs.  Verified 2026-07-25 against
# Kickstart 3.1, identical check counts on both.  Deliberately NOT here:
#   netstack_test, and the bsdsocktest conformance suite, both of which need
#   DEVS:a2065.device, Commodore's driver, not redistributable, so those
#   stay on a machine that has one (see tools/ci.sh emulator + a real ROM).
#
# tools/smoke/crashtest and tools/smoke/gurutest are excluded on purpose: they
# fault deliberately, so a nonzero exit is their success condition and this
# loop would read it as a failure.
EMULATOR_TESTS=(
    "tests/bracket/bracket_invariants:150"
    "tools/smoke/smoke:90"
    "tools/smoke/lifecycle:120"
    "tools/smoke/KernelStop:150"
    # The 68000 arm below is the whole point of this one: it is the only machine
    # in the matrix that raises an Address Error rather than tolerating an
    # unaligned word, so it is the only one where the alignment fixes can fail.
    "tools/smoke/alignprobe:90"
    "tests/ram_driver/ram_driver_test:120"
    "tests/mbuf_bpf/mbuf_bpf_test:180"
    "tests/soak/soak_test:240"
    # The fused port-I/O drain and Internet-checksum routine used by the
    # 3c589 receive path.  This has to run in a guest: the host cannot execute
    # the m68k assembly, and a cross build only proves that it assembled.
    # IoSumDrill checks every tail residue, including the three-byte DHCP
    # payload case that exposed the original checksum defect.
    "tests/tools/IoSumDrill:90"
    # The dual stack over the same simulated wire ram_driver_test uses: two
    # NX_IP instances, both ends inside the emulator, so it needs no card, no
    # driver and nothing outside the guest.  85 checks in 18 s on the 68020
    # arm, measured 2026-08-20.
    #
    # It had been built by the `default` cross configuration since milestone 8
    # and executed by nothing: its CMakeLists names an amiberry-run.sh command
    # line to type by hand, and a command line in a comment is not a gate.
    # Only built with IPv6 on, which `default` is.
    "tests/ipv6/ipv6_test:120"
)

FAILED=()
STAGES_RUN=()
# Work this run did NOT do.  A `note "... skipped"` in the middle of a hundred
# lines of build output is not a recorded status: it scrolls past and the
# summary still says "all green", so a runner missing gcc-multilib or cppcheck
# reported the same result as one that ran everything.  These are collected and
# listed under their own heading at the end.
SKIPPED=()

# What a stage returns when it tested NOTHING: it reached its own gate, the
# gate said no, and no assertion in it ran.  Distinct from 0, which every such
# stage used to return, and from a failure.  See EXIT CODES at the top.
NOTHING=77

hr()   { printf '\n\033[1m======== %s\033[0m\n' "$*"; }
note() { printf '  %s\n' "$*"; }
fail() { FAILED+=("$1"); printf '\033[31m!! FAILED: %s\033[0m\n' "$1" >&2; }
skip() { SKIPPED+=("$1"); printf '\033[33m-- SKIPPED: %s\033[0m\n' "$1" >&2; }

# A skip for an input the lab supplies (~/amiga-assets/env.sh).  On the lab
# rig (AMINETXDUO_LAB_RIG=1, set by emulator.yml) a missing one is a broken
# rig, not an absent ingredient, so it fails; returns 1 when it did (#56).
lab_skip() {
    if [ "${AMINETXDUO_LAB_RIG:-}" = 1 ]; then
        fail "$* [AMINETXDUO_LAB_RIG=1: the lab supplies this, so it is required]"
        return 1
    fi
    skip "$*"
}

# ------------------------------------------------------------ submodules ----

stage_submodules() {
    # .git/modules/<name>/config keeps the url it was cloned with, so a
    # checkout made before .gitmodules moved third_party/threadx from
    # eclipse-threadx to our fork still fetches upstream, and every pin of
    # ours reads as an object no ref reaches.  Cheap, offline, idempotent;
    # unconditional because the headers being present is exactly the case
    # where nothing else would ever fix it.
    git submodule sync --recursive > /dev/null 2>&1 || true

    if [ ! -f third_party/threadx/common/inc/tx_api.h ] ||
       [ ! -f third_party/netxduo/common/inc/nx_api.h ]; then
        hr "submodules"
        git submodule update --init --recursive
    fi

    # The headers being present says nothing about which commit they came
    # from.  A checkout with third_party/netxduo behind the recorded pin
    # compiles, and fails on a symbol the fork added -- `implicit declaration
    # of nx_mld_enable`, which reads as a defect in our source and costs a
    # morning.  This is that, plus the pin itself: an id no submodule ever
    # produced, or one no ref reaches any more, so a fresh clone cannot get
    # it.  Before the build, because everything after it is meaningless if
    # the answer is no.
    grc=0
    tools/check-gitlinks.sh > "$BUILD/gitlinks.log" 2>&1 || grc=$?
    case "$grc" in
        0) note "gitlinks: $(sed -n 's/^gitlinks=clean //p' "$BUILD/gitlinks.log")" ;;
        2) note "gitlinks: $(sed -n 's/^gitlinks=skipped //p' "$BUILD/gitlinks.log")" ;;
        *) hr "submodules"
           cat "$BUILD/gitlinks.log"
           echo "a recorded submodule commit is wrong or not checked out,\
 or a submodule has modified files (tools/check-gitlinks.sh)" >&2
           exit 1 ;;
    esac
}

# ------------------------------------------------------------- toolchain ----

stage_toolchain() {
    hr "toolchain"
    if [ -n "${AMIGA_TOOLCHAIN_ROOT:-}" ] && [ -x "$AMIGA_TOOLCHAIN_ROOT/bin/m68k-amigaos-gcc" ]; then
        note "using AMIGA_TOOLCHAIN_ROOT=$AMIGA_TOOLCHAIN_ROOT"
    elif AMIGA_TOOLCHAIN_QUIET=1 . tools/amiga-toolchain.sh 2>/dev/null; then
        note "found $AMIGA_TOOLCHAIN_ROOT"
    else
        note "no toolchain on this machine, fetching the pinned one"
        eval "$(tools/fetch-toolchain.sh --export)"
    fi
    . tools/amiga-toolchain.sh
    export AMIGA_TOOLCHAIN_ROOT

    # A locally installed toolchain is not the toolchain CI builds with, and the
    # difference is not only the compiler: NDK header sets diverge.  A green
    # cross build here against an NDK that declares SetRexxVarFromMsg said
    # nothing about CI, whose pinned NDK does not, which is how v0.13.0 got
    # tagged on code that did not compile.  Warn rather than override: building
    # against what you have installed is usually what you want locally.
    # Resolved with pwd -P, because the pinned tree is normally reached through
    # a `current` symlink: comparing the strings reports the pinned toolchain as
    # not pinned, and a warning that fires when nothing is wrong gets ignored.
    local pinned have
    pinned=$(tools/fetch-toolchain.sh --print-root 2>/dev/null || true)
    [ -d "$pinned" ] && pinned=$(cd "$pinned" && pwd -P)
    have=$(cd "$AMIGA_TOOLCHAIN_ROOT" && pwd -P)
    if [ -n "$pinned" ] && [ "$have" != "$pinned" ]; then
        note "NOT the pinned toolchain CI uses ($pinned)"
        note "  NDK header sets differ, a green build here can still fail CI"
    fi
}

# ------------------------------------------------------------------ host ----

stage_host() {
    hr "host tests"

    if tools/ci-policy-selftest.sh > "$BUILD/ci-policy-selftest.log" 2>&1; then
        note "$(tail -1 "$BUILD/ci-policy-selftest.log")"
    else
        cat "$BUILD/ci-policy-selftest.log"
        fail "CI scheduling policy selftest"
        return 1
    fi

    # The verdict the fourteen on-Amiga harnesses share, against ten fixtures
    # including a missing transcript and a check count under the floor.  It
    # needs no emulator, so it runs here: an assertion that stopped firing in
    # verdict_guest() would stop firing in all fourteen at once, and every one
    # of those needs a ROM to notice.
    if tools/test-verdict-selftest.sh > "$BUILD/verdict-selftest.log" 2>&1; then
        note "test-verdict selftest: $(sed -n 's/^verdict-selftest: //p' \
              "$BUILD/verdict-selftest.log")"
    else
        cat "$BUILD/verdict-selftest.log"
        fail "tools/test-verdict.sh selftest"
        return 1
    fi

    # Which CI run a release is cut from: a docs-only push builds no
    # candidate, so the selector must find the run that uploaded one.
    if tools/check-ci-success-selftest.sh > "$BUILD/ci-success-selftest.log" 2>&1; then
        note "release run selector: $(sed -n \
              's/^check_ci_success_selftest=PASS //p' \
              "$BUILD/ci-success-selftest.log")"
    else
        cat "$BUILD/ci-success-selftest.log"
        fail "tools/check-ci-success.sh selftest"
        return 1
    fi

    tools/check-emulator-success-selftest.sh || {
        fail "emulator release evidence selftest"
        return 1
    }

    # Every submodule commit a release adds or drops is in a reviewed
    # manifest: throwaway repos, a forward and a non-ancestor move.
    if tools/check-submodule-delta-selftest.sh > "$BUILD/submodule-delta-selftest.log" 2>&1; then
        note "submodule delta gate: $(sed -n \
              's/^check_submodule_delta_selftest=PASS //p' \
              "$BUILD/submodule-delta-selftest.log")"
    else
        cat "$BUILD/submodule-delta-selftest.log"
        fail "tools/check-submodule-delta.sh selftest"
        return 1
    fi

    # A gitlink moves back only as a reviewed replacement: the exact move in a
    # release manifest, every dropped commit with a reviewer.
    if tools/check-gitlinks-selftest.sh > "$BUILD/gitlinks-selftest.log" 2>&1; then
        note "gitlink backward-move rule: $(sed -n \
              's/^check_gitlinks_selftest=PASS //p' "$BUILD/gitlinks-selftest.log")"
    else
        cat "$BUILD/gitlinks-selftest.log"
        fail "tools/check-gitlinks.sh selftest"
        return 1
    fi

    # The exact PC-relative relocation check every image link runs: a crafted
    # link with a bra.l moved 14 bytes short onto another function's entry.
    if tools/check-pcrel-exact-selftest.sh > "$BUILD/pcrel-exact-selftest.log" 2>&1; then
        note "pcrel exact check: $(sed -n \
              's/^check_pcrel_exact_selftest=PASS //p' "$BUILD/pcrel-exact-selftest.log")"
    else
        cat "$BUILD/pcrel-exact-selftest.log"
        fail "tools/check-pcrel-exact.py selftest"
        return 1
    fi

    # Supplied PCMCIA binaries keep their complete sources and notices, and
    # compacting the shipped Installer preserves every token and line number.
    if python3 install/test/test_pcmcia_package.py > "$BUILD/pcmcia-package.log" 2>&1; then
        note "PCMCIA redistribution and Installer packing: PASS"
    else
        cat "$BUILD/pcmcia-package.log"
        fail "install/test/test_pcmcia_package.py"
        return 1
    fi

    # The installer must not move a live library aside before it has the new
    # one on the disk.  Text order, so it costs nothing and runs everywhere.
    if tools/check-installer-transaction.sh > "$BUILD/installer-txn.log" 2>&1; then
        note "$(sed -n 's/^installer_txn=/installer transaction: /p' \
              "$BUILD/installer-txn.log" | head -1)"
    else
        cat "$BUILD/installer-txn.log"
        fail "tools/check-installer-transaction.sh"
        return 1
    fi

    # A name server withdrawn from the NetX client takes the cache with it,
    # at every removal site.  Text order, like the installer check above; the
    # module is not in the host tier, so a unit test could not see it.
    if tools/check-dns-cache-flush.sh > "$BUILD/dns-cache-flush.log" 2>&1; then
        note "$(sed -n 's/^dns_cache_flush=/dns cache flush: /p' \
              "$BUILD/dns-cache-flush.log" | head -1)"
    else
        cat "$BUILD/dns-cache-flush.log"
        fail "tools/check-dns-cache-flush.sh"
        return 1
    fi

    # The SocketBaseTagList() surface, counted rather than claimed: one of
    # Roadshow's 52 codes is unanswered, and docs/GAPS.md carried the wrong
    # arithmetic for both sides until this was written.
    if tools/check-sbtc-tags.sh > "$BUILD/sbtc-tags.log" 2>&1; then
        note "$(sed -n 's/^sbtc_tags //p' "$BUILD/sbtc-tags.log" | head -1)"
    else
        cat "$BUILD/sbtc-tags.log"
        fail "tools/check-sbtc-tags.sh"
        return 1
    fi

    # No delay in the netdev cores may be a counted loop again.  The unit test
    # beside it proves the wait primitive measures time; this proves the call
    # sites go through it, which is the half a unit test cannot see.  Source
    # only, so it runs here rather than per-configuration in the cross stage.
    if tools/check-netdev-delays.sh > "$BUILD/netdev-delays.log" 2>&1; then
        note "netdev delays: $(sed -n 's/^netdev_delays=//p' "$BUILD/netdev-delays.log")"
    else
        cat "$BUILD/netdev-delays.log"
        fail "a delay in src/netdev counts bus reads instead of measuring time"
        return 1
    fi

    # The receive re-arm's hoisted request fields are still hoistable: nothing
    # in src/netdev writes them during the round trip, and post_slot still
    # restores the ones Exec and the device do write.  Source only, and the
    # host tier cannot see it -- its BeginIO() is a no-op stub, so it never
    # writes anything back for the next re-arm to find.
    if tools/check-rearm-invariants.sh > "$BUILD/rearm-invariants.log" 2>&1; then
        note "rearm invariants: ok"
    else
        cat "$BUILD/rearm-invariants.log"
        fail "the receive re-arm hoisted a request field the device now writes"
        return 1
    fi

    # The mDNS responder still gives the machine back between resource records.
    # A record is up to four walks of the peer cache, and draining a burst in
    # one mutex-held pass stopped every acknowledgment leaving the machine for
    # 100-500 ms at a time.  The yield has to sit at the head of each section
    # loop; several paths through a record body continue past the bottom of it.
    if tools/check-mdns-yield.sh > "$BUILD/mdns-yield.log" 2>&1; then
        note "mdns yield: $(sed -n 's/^mdns_yield=//p' "$BUILD/mdns-yield.log")"
    else
        cat "$BUILD/mdns-yield.log"
        fail "the mDNS responder no longer yields between resource records"
        return 1
    fi

    # Which toolchain a build picks, against a fake cache.  The emulator tier
    # ran under GCC 15.2 for three releases: <cache>/current addressed a tree
    # that was not the pin, and both resolvers took it on "it runs" alone.
    # The check needs no toolchain and no network, and the failure it covers
    # was invisible everywhere except one generated-header diff.
    if tools/toolchain-resolve-selftest.sh > "$BUILD/tcresolve.log" 2>&1; then
        note "toolchain resolve selftest: $(sed -n \
              's/^toolchain_resolve_selftest=//p' "$BUILD/tcresolve.log")"
    else
        cat "$BUILD/tcresolve.log"
        fail "the toolchain resolvers accept a cache that is not the pin"
        return 1
    fi

    # CMake cannot switch a compiler in place, but every CI-owned build tree
    # follows the pinned compiler.  The refresh path is normally exercised
    # only on the first run after a pin update, so prove both its destructive
    # and no-op decisions explicitly on disposable fixtures every time.
    if tools/cmake-toolchain-cache-selftest.sh > \
            "$BUILD/cmake-cache-selftest.log" 2>&1; then
        note "CMake cache selftest: $(sed -n \
              's/^cmake_cache_selftest=PASS //p' \
              "$BUILD/cmake-cache-selftest.log")"
    else
        cat "$BUILD/cmake-cache-selftest.log"
        fail "the pinned-compiler CMake cache refresh is unsafe"
        return 1
    fi

    if tools/classicwb-identity-selftest.sh > \
            "$BUILD/classicwb-identity.log" 2>&1; then
        note "$(cat "$BUILD/classicwb-identity.log")"
    else
        cat "$BUILD/classicwb-identity.log"
        fail "tools/classicwb-identity-selftest.sh"
        return 1
    fi

    # WHICH ADDRESS THE LAUNCHER REACHES THE GUEST ON.  A guest on a segment
    # whose DHCP does not answer serves on the address it took by SLAAC, and
    # every URL the launcher printed named the 169.254 one it fell back to.
    if tools/classicwb-serve-selftest.sh > \
            "$BUILD/classicwb-serve.log" 2>&1; then
        note "classicwb serve selftest: $(sed -n 's/^checks=//p' \
              "$BUILD/classicwb-serve.log")"
    else
        cat "$BUILD/classicwb-serve.log"
        fail "tools/classicwb-serve-selftest.sh"
        return 1
    fi

    if tests/perf/peercap-selftest.sh > "$BUILD/peercap-selftest.log" 2>&1; then
        note "$(sed -n 's/^peercap-selftest: /peercap selftest: /p' \
              "$BUILD/peercap-selftest.log")"
    else
        cat "$BUILD/peercap-selftest.log"
        fail "tests/perf/peercap-selftest.sh"
        return 1
    fi

    if tests/tools/peersender-selftest.sh > "$BUILD/peersender-selftest.log" 2>&1
    then
        note "$(sed -n 's/^peersender-selftest: /peer sender selftest: /p' \
              "$BUILD/peersender-selftest.log")"
    else
        cat "$BUILD/peersender-selftest.log"
        fail "tests/tools/peersender-selftest.sh"
        return 1
    fi

    # THAT TWO RUNS ON ONE MACHINE CANNOT TAKE THE SAME THING.  The emulator
    # harnesses used to hash a run tag into 900 serial-port slots, so two
    # checkouts running the same arm always collided and one guest was driven
    # by the other's reader: no crash, just a transcript describing a machine
    # the arm never booted, and two red rows in a release gate that were not
    # defects.  The allocator that replaced it is only worth what its
    # exclusion is worth, and that is a claim a host stage can check -- it
    # needs no emulator, no ROM and no network.
    # Exit 3 is "a claim could not be evaluated on this host", which is not
    # the same as a claim that failed, and must not read as either.
    rlrc=0
    tools/emu-rig-lock-selftest.sh > "$BUILD/rig-lock-selftest.log" 2>&1 || rlrc=$?
    case "$rlrc" in
        0) note "rig lock selftest: $(sed -n 's/^rig_lock_selftest=//p' \
                 "$BUILD/rig-lock-selftest.log")" ;;
        3) cat "$BUILD/rig-lock-selftest.log"
           rlwhy=$(sed -n 's/.*reason=//p' "$BUILD/rig-lock-selftest.log" \
                   | head -1)
           skip "rig lock selftest: unproven on this host\
${rlwhy:+ -- }${rlwhy:-, see the log above}" ;;
        *) cat "$BUILD/rig-lock-selftest.log"
           fail "two runs on one host can take the same port, name or address"
           return 1 ;;
    esac

    # AND THAT tools/amiberry-run.sh TAKES IT: two bridged boots of one arm
    # from two checkouts, against a stub emulator, must not overlap or share a
    # MAC.  2026-10-01 had both, and the A/B it voided was read as a result.
    brrc=0
    tools/bridge-lock-selftest.sh > "$BUILD/bridge-selftest.log" 2>&1 \
        || brrc=$?
    case "$brrc" in
        0) note "bridge selftest: one bridged guest per host, MAC per run" ;;
        3) cat "$BUILD/bridge-selftest.log"
           skip "bridge selftest: unproven on this host (needs flock, python3)" ;;
        *) cat "$BUILD/bridge-selftest.log"
           fail "two bridged guests can boot at once on one host"
           return 1 ;;
    esac

    # THAT EVERY ROW IN install/ARCHIVE-MANIFEST STILL NAMES A REAL COPY.  The
    # other half of that gate needs a staged tree and runs inside
    # dist/make-dist.sh, before the archive is made; this half is source
    # against source and belongs here, where it goes red on the commit that
    # deletes a copyfiles rather than on the release that ships without it.
    #
    # The gate exists because nothing compared the archive to the installer:
    # anxnet.device was packed by eleven releases and installed by none, and
    # three drawer icons after it.
    if tools/check-archive-installed.sh > "$BUILD/archive-installed.log" 2>&1; then
        note "archive manifest: $(sed -n 's/^archive_rows=/rows /p' \
              "$BUILD/archive-installed.log")"
    else
        cat "$BUILD/archive-installed.log"
        fail "install/ARCHIVE-MANIFEST claims an install the Installer script\
 no longer performs (tools/check-archive-installed.sh)"
        return 1
    fi

    # The same argument one level down, for the harnesses that grade a
    # transcript rather than a check count.  run-addifup.sh is the gate for
    # "AddNetInterface never came back" and runs on one self-hosted runner, so
    # an assertion of its that stopped firing would be invisible here; these
    # selftests drive the graders against transcripts that stand for runs
    # nobody can produce on demand.
    # And that every harness has a home, and that the home is real.  A test
    # nothing invokes reads exactly like a test that passes.
    if tools/check-harnesses.sh > "$BUILD/check-harnesses.log" 2>&1; then
        note "harnesses: $(sed -n 's/^harnesses_wired=/wired /p' \
              "$BUILD/check-harnesses.log")$(sed -n 's/^harnesses_manual=/, manual /p' \
              "$BUILD/check-harnesses.log")$(sed -n 's/^harnesses_unwired=/, of those unwired /p' \
              "$BUILD/check-harnesses.log")$(sed -n 's/^harnesses_red=/ and red /p' \
              "$BUILD/check-harnesses.log")"
        # A wired row whose runner only fires nightly is not the same claim as
        # one tools/ci.sh makes on demand, and the manifest cannot say so.
        note "  $(sed -n 's/^harnesses_ondemand=/of the wired, on a runner that does not fire on a push: /p' \
              "$BUILD/check-harnesses.log")"
    else
        cat "$BUILD/check-harnesses.log"
        fail "tests/HARNESSES does not match the tree (tools/check-harnesses.sh)"
        return 1
    fi

    # hwshell.py drives the real A1200's /shell, where no runner reaches.  A
    # stand-in /shell checks its wire: Ctrl-C is the `break` word, never a
    # 0x03 byte left in the Shell's input, and every command's RC comes back.
    if python3 tests/tools/test-hwshell.py > "$BUILD/test-hwshell.log" 2>&1; then
        note "hwshell: $(grep -c '=ok$' "$BUILD/test-hwshell.log") checks"
    else
        cat "$BUILD/test-hwshell.log"
        fail "tests/tools/hwshell.py against a stand-in /shell (tests/tools/test-hwshell.py)"
        return 1
    fi

    # Inventory drift and transcript negatives run on every host CI invocation.
    # Native stack/crash execution belongs to the licensed-ROM emulator tier.
    if python3 -B tests/tools/cli/matrix.py --check > "$BUILD/cli-inventory.log" 2>&1 &&
       python3 -B tests/tools/cli/test_suite.py > "$BUILD/cli-accounting.log" 2>&1 &&
       python3 -B tests/tools/cli/test_host_report.py > "$BUILD/cli-host-report.log" 2>&1; then
        note "$(cat "$BUILD/cli-inventory.log")"
    else
        cat "$BUILD/cli-inventory.log" "$BUILD/cli-accounting.log" "$BUILD/cli-host-report.log"
        fail "shipped CLI inventory or crash verdict accounting"
        return 1
    fi

    # And that the backlog still points at the tree it describes.  A row whose
    # file has moved sends a reader to a directory that does not have it --
    # `rfbbench` cannot price the banded path named tests/perf/rfbbench.c for
    # months after it became src/rfb/host/rfbbench.c, while the defect it
    # describes stayed real.  This cannot tell you a row was FIXED and never
    # retired, which is the more common rot and the more expensive one; it
    # catches the half a script can.
    if tools/check-backlog.sh > "$BUILD/check-backlog.log" 2>&1; then
        note "backlog: $(sed -n 's/^backlog_rows=/rows /p' "$BUILD/check-backlog.log")"
    else
        cat "$BUILD/check-backlog.log"
        fail "docs/BACKLOG.md cites something that is not there (tools/check-backlog.sh)"
        return 1
    fi

    # The sweep's nine-card table is not the list of supported cards, and it
    # reads as though it were.  A core added to netdev_cards[] without a board
    # to boot it or a reason it cannot be booted is coverage that shrank
    # without saying so, on the only cross-core check there is.
    if tools/check-card-coverage.sh > "$BUILD/card-coverage.log" 2>&1; then
        note "card coverage: $(sed -n 's/^card_coverage_supported=/supported /p' \
                               "$BUILD/card-coverage.log") $(sed -n \
              's/^card_coverage_swept=/swept /p' "$BUILD/card-coverage.log")"
    else
        cat "$BUILD/card-coverage.log"
        fail "a card in netdev_cards[] is neither swept nor declared" \
             "(tools/check-card-coverage.sh)"
        return 1
    fi

    # A rule is a gate, a behaviour is a test, open work is a backlog row.
    # Narrative in docs/*.md is none of those, so it has a ceiling.
    if tools/check-doc-budget.sh > "$BUILD/doc-budget.log" 2>&1; then
        note "doc budget: $(sed -n 's/^doc_total_lines=/lines /p' \
              "$BUILD/doc-budget.log") of $(sed -n 's/^doc_total_max=//p' \
              "$BUILD/doc-budget.log")"
    else
        cat "$BUILD/doc-budget.log"
        fail "docs/*.md is over its line budget (tools/check-doc-budget.sh)"
        return 1
    fi

    # And that none of the gates above was quietly unwired.
    if tools/check-gates-wired.sh > "$BUILD/gates-wired.log" 2>&1; then
        note "gates: $(sed -n 's/^gates_wired=PASS /wired, /p' \
              "$BUILD/gates-wired.log")"
    else
        cat "$BUILD/gates-wired.log"
        fail "a gate call site is missing (tools/check-gates-wired.sh)"
        return 1
    fi

    # The release workflow builds the published notes out of CHANGELOG.md, so a
    # paragraph written there is a paragraph on the release page.
    if tools/check-changelog-prose.sh > "$BUILD/changelog-prose.log" 2>&1; then
        note "changelog: $(sed -n 's/^changelog_prose=PASS /facts only, /p' \
              "$BUILD/changelog-prose.log")"
    else
        cat "$BUILD/changelog-prose.log"
        fail "CHANGELOG.md is carrying prose (tools/check-changelog-prose.sh)"
        return 1
    fi

    # No harness may build a guest binary for a newer CPU than the machine it
    # then points that binary at.  It costs a day every time: the program stops
    # in its own C constructor, no serial, no stdout.txt, and it reads as "the
    # stack does not work on a 68000".
    #
    # THE LINT EXISTED AND NOTHING RAN IT, which is the state its own three
    # case studies were found in.  It was also red on `main`, on three scripts
    # that hardcode -m68000 -- the SAFE direction, which runs on every machine
    # in the matrix and is never this bug; it flags -m68020 and newer now.
    if tools/lint-guest-arch.sh > "$BUILD/guest-arch.log" 2>&1; then
        note "guest arch: $(sed -n 's/^guest-arch: //p' "$BUILD/guest-arch.log")"
    else
        cat "$BUILD/guest-arch.log"
        fail "a harness builds a guest binary for a newer CPU than the machine\
 it runs it on (tools/lint-guest-arch.sh)"
        return 1
    fi

    # The release workflow packages only an exact SHA already accepted by CI.
    # Keep the local preflight and that workflow contract in agreement.
    if tools/check-release-ready.sh --list > "$BUILD/release-ready.log" 2>&1; then
        note "release job set: exact-SHA CI verdict + package-only publish"
    else
        cat "$BUILD/release-ready.log"
        fail "tools/check-release-ready.sh no longer describes the release gate"
        return 1
    fi

    # Every drawer in the archive has one preset consumed by CI, the candidate
    # builder and the packer; none carries another hand-written option list.
    if tools/check-shipping-config.sh > "$BUILD/shipping-config.log" 2>&1; then
        note "shipping config: $(grep -c '^declared_.*=CMakePresets.json' \
              "$BUILD/shipping-config.log") drawers, one declaration each"
    else
        cat "$BUILD/shipping-config.log"
        fail "a shipped drawer is built in a configuration no cross arm compiles"
        return 1
    fi

    # And every option() the root CMakeLists declares is compiled on BOTH sides
    # by CROSS_CONFIGS.  RXPROBE=ON was a -Werror failure for as long as it took
    # someone to build it by hand; eighteen options were in that state at once.
    if tools/check-option-coverage.sh > "$BUILD/option-coverage.log" 2>&1; then
        note "option coverage: $(sed -n 's/^option_covered=/covered /p' \
              "$BUILD/option-coverage.log") of $(sed -n 's/^option_total=//p' \
              "$BUILD/option-coverage.log"), allowed $(sed -n \
              's/^option_allowed_count=//p' "$BUILD/option-coverage.log")"
    else
        cat "$BUILD/option-coverage.log"
        fail "a declared build option is compiled by no cross arm\
 (tools/check-option-coverage.sh)"
        return 1
    fi

    # An arm nothing runs is the same defect one layer up: cpu68060 and if2
    # were in CROSS_CONFIGS and in no workflow matrix.
    if tools/check-ci-arm-coverage.sh > "$BUILD/ci-arm-coverage.log" 2>&1; then
        note "ci arm coverage: $(sed -n 's/^ci_arms=/arms /p' \
              "$BUILD/ci-arm-coverage.log")"
    else
        cat "$BUILD/ci-arm-coverage.log"
        fail "a cross arm is declared and run by no CI job\
 (tools/check-ci-arm-coverage.sh)"
        return 1
    fi

    # And a STAGE nothing runs is the same defect one layer up again:
    # stage_rate is the only gate that measures a byte per second and no
    # workflow had ever called it, which is how the 5.5% transmit regression
    # in 0.26.3 shipped.
    if tools/check-stage-coverage.sh > "$BUILD/stage-coverage.log" 2>&1; then
        note "stage coverage: $(sed -n 's/^stages=/stages /p' \
              "$BUILD/stage-coverage.log")"
    else
        cat "$BUILD/stage-coverage.log"
        fail "a ci.sh stage is declared and invoked by no workflow\
 (tools/check-stage-coverage.sh)"
        return 1
    fi

    # ...AND WIRED IS NOT RUN.  check-stage-coverage above asks whether a
    # workflow NAMES each stage; it is green on emulator.yml, which names
    # sixteen of them and has 0 successes in its last 20 runs.  This asks the
    # question none of the wiring gates ask -- did the thing that calls it
    # finish -- and carries the sixteen as a declared baseline so a
    # SEVENTEENTH going dark, or one of them coming back, is the failure.
    #
    # It needs gh and the network.  When they are absent this is a SKIP through
    # ci.sh's own mechanism, so it lands in the summary's skipped list rather
    # than vanishing into an exit 0 nobody reads.
    if tools/check-stage-freshness.sh > "$BUILD/stage-freshness.log" 2>&1; then
        if grep -q "^stage_freshness=SKIPPED" "$BUILD/stage-freshness.log"; then
            skip "stage freshness: no gh cli here, so nothing checked whether\
 the workflows behind these stages still finish"
        else
            note "stage freshness: $(sed -n 's/^stage_freshness_total //p' \
                  "$BUILD/stage-freshness.log")"
        fi
    else
        cat "$BUILD/stage-freshness.log"
        fail "a stage's workflow has stopped finishing, or a dead one revived\
 (tools/check-stage-freshness.sh)"
        return 1
    fi

    # The SANA-II reader's per-drain sweep is skipped on a counter, and a
    # counter that stops matching the flag it shadows stops the ring being
    # refilled with no error anywhere.  One writer, enforced here.
    if tools/check-rx-posted.sh > "$BUILD/rx-posted.log" 2>&1; then
        note "rx posted: $(sed -n 's/^rx_posted=/rx_posted /p' \
              "$BUILD/rx-posted.log")"
    else
        cat "$BUILD/rx-posted.log"
        fail "the SANA-II posted flag is written outside its owner block\
 (tools/check-rx-posted.sh)"
        return 1
    fi

    # Which vectors each profile answers with a stub.  Generated from the
    # vector table, the #ifdef in the file that defines each one, and the arm
    # lines below; a stale table is a diff rather than a surprise.
    if tools/check-lvo-matrix.sh > "$BUILD/lvo-matrix.log" 2>&1; then
        note "lvo matrix: $(sed -n 's/^lvo_matrix_rows=/rows /p' \
              "$BUILD/lvo-matrix.log")"
    else
        cat "$BUILD/lvo-matrix.log"
        fail "tests/profiles/lvo-matrix.tsv is stale\
 (tools/check-lvo-matrix.sh --write)"
        return 1
    fi

    # An LVO may destroy d0, d1, a0 and a1, and an inline-asm call that lists
    # one only as an input lets GCC reuse what the call overwrote: #68 passed
    # a stale recvfrom address and got EFAULT.  Every such call, src/ and
    # tests/ alike, names all four as outputs or clobbers (#70).
    if tools/check-lvo-clobbers.sh > "$BUILD/lvo-clobbers.log" 2>&1; then
        note "lvo clobbers: $(sed -n 's/^lvo_clobbers=ok statements=\([0-9]*\).*/\1 asm calls/p' \
              "$BUILD/lvo-clobbers.log")"
    else
        cat "$BUILD/lvo-clobbers.log"
        fail "an inline-asm LVO call leaves a scratch register off its\
 outputs and clobbers (tools/check-lvo-clobbers.sh)"
        return 1
    fi

    # -mregparm=3 passes our own arguments in registers; everything the
    # compiler does not see on both sides -- assembly, its own runtime calls,
    # the OS, another binary -- has to say it wants the stack.  GCC accepts a
    # pointer of either convention for the other without a word, and six of
    # these shipped one at a time (#123-#126).
    if tools/check-call-abi.sh > "$BUILD/call-abi.log" 2>&1; then
        note "call abi: $(sed -n 's/^call_abi=ok files=\([0-9]*\).*/\1 files/p' \
              "$BUILD/call-abi.log")"
    else
        cat "$BUILD/call-abi.log"
        fail "a call crosses a calling-convention boundary unpinned\
 (tools/check-call-abi.sh)"
        return 1
    fi

    # An option's OFF side must define every function its ON side does.  The
    # link only notices on the arm that turns the option off, which is the arm
    # nobody builds locally; raw.c cost three of them in one sitting.
    if tools/check-option-stubs.sh > "$BUILD/option-stubs.log" 2>&1; then
        note "option stubs: $(sed -n 's/^option_stubs_files=/files /p' \
              "$BUILD/option-stubs.log") checked"
    else
        cat "$BUILD/option-stubs.log"
        fail "an option's off side is missing a stub its on side defines\
 (tools/check-option-stubs.sh)"
        return 1
    fi

    # A slot that is removed is cleared in every field: slots are reused, and
    # what a removal leaves behind is what the next interface in that slot
    # starts life believing about itself.
    if tools/check-slot-clear.sh > "$BUILD/slot-clear.log" 2>&1; then
        note "$(sed -n 's/^slot_clear=PASS /slot clear: /p' "$BUILD/slot-clear.log")"
    else
        cat "$BUILD/slot-clear.log"
        fail "a removed interface slot keeps state the next one inherits\
 (tools/check-slot-clear.sh)"
        return 1
    fi

    # A NetX Duo or ThreadX status thrown away with a bare (VOID) cannot be
    # told from a defect by reading it, and two of the 49 that were there
    # were defects.  include/aminetxduo/nxstatus.h names what a discard can
    # be; this refuses one that names nothing.
    if tools/check-nx-status.sh > "$BUILD/nx-status.log" 2>&1; then
        note "$(sed -n 's/^nx_status=PASS /nx status: /p' "$BUILD/nx-status.log")"
    else
        cat "$BUILD/nx-status.log"
        fail "a NetX Duo or ThreadX status is discarded without a reason\
 (tools/check-nx-status.sh)"
        return 1
    fi

    local st log
    for st in tests/*/*-verdict-selftest.sh; do
        [ -x "$st" ] || continue
        log="$BUILD/$(basename "$st" .sh).log"
        if "$st" > "$log" 2>&1; then
            note "$(basename "$st"): $(sed -n 's/^.*selftest: //p' "$log")"
        else
            cat "$log"
            fail "$st"
            return 1
        fi
    done

    cmake -S . -B "$BUILD/host" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_PROJECT_INCLUDE="$ROOT/cmake/ci-warnings.cmake" \
        > "$BUILD/host-configure.log" 2>&1 || {
            tail -30 "$BUILD/host-configure.log"; fail "host configure"; return 1; }

    # Not `--target all`: most of the tree is AmigaOS code that has no meaning
    # on the host, so only the test executables are asked for.
    local targets
    targets=$(host_test_targets "$BUILD/host") || return 1
    # shellcheck disable=SC2086
    cmake --build "$BUILD/host" --parallel "$JOBS" \
        --target $targets || { fail "host build"; return 1; }

    ( cd "$BUILD/host" && ctest --output-on-failure --parallel "$JOBS" ) \
        2>&1 | tee "$BUILD/host-ctest.log"
    [ "${PIPESTATUS[0]}" = 0 ] || { fail "ctest"; return 1; }

    tools/check-test-duration.sh "$BUILD/host-ctest.log" ||
        { fail "a host test runs too long"; return 1; }

    # Against the number of TESTS, not the number of BUILD TARGETS.  Several
    # targets register more than one ctest case, so comparing 45 registered
    # tests against 36 targets left nine of them free to disappear without the
    # gate noticing.  Same shape as the host32 stage below.
    local n want
    want="$HOST_TESTS_EXPECTED"
    n=$( (cd "$BUILD/host" && ctest -N 2>/dev/null | sed -n 's/^Total Tests: //p') )
    note "$n tests registered (expected $want)"
    if [ "${n:-0}" -lt "$want" ]; then
        fail "only $n tests registered, expected $want: tests have gone missing"
        return 1
    fi
    if [ "${n:-0}" -gt "$want" ]; then
        fail "$n tests registered, expected $want: tests were added without" \
             "raising HOST_TESTS_EXPECTED in tools/ci.sh, and every one of" \
             "them is slack the next removal can hide in"
        return 1
    fi

    # THE STAMP .githooks/pre-push READS.  It records the CONTENT of the
    # tracked files this stage passed on, not the commit, so running the stage
    # and then committing that same content still counts.  Written last, and
    # only here: every `return 1' above leaves the old stamp -- which no longer
    # matches -- so a stage that failed refuses the push exactly like one that
    # never ran.
    if tools/tree-stamp.sh > "$BUILD/host-stage.ok" 2>/dev/null &&
       [ -s "$BUILD/host-stage.ok" ]; then
        note "host stage stamped: $(cut -c1-16 < "$BUILD/host-stage.ok")..."
    else
        rm -f "$BUILD/host-stage.ok"
        fail "the tree stamp could not be written (tools/tree-stamp.sh)"
        return 1
    fi
}

# --------------------------------------------------------------- host32 ----

# The three host targets that need a 32-bit host, for different reasons.
#
#   fuzz_mdns         NetX Duo's mDNS cache keeps pointers in ULONG slots, so
#                     it is only coherent where sizeof(void*) == 4.
#   fuzz_tls_crypto   ami_tls_crypto.c and
#                     nx_secure_tls_process_certificate_verify.c both cast a
#                     pointer to a 32-bit ULONG, and in the second one that
#                     cast is the signature bounds check under test.
#   test_tls_x509     NetX Secure's ECDSA implementation similarly performs
#                     pointer arithmetic through ULONG.  Its other checks run
#                     at both widths; the real ECDSA verification must run
#                     here, where ULONG and pointers have the target's shape.
#   test_tcp_handler  tcp_handler.c reaches a struct FileHandle through
#                     BADDR(dp_Arg1) and hands its session back through
#                     fh_Arg1, both LONG.  A pointer survives that round trip
#                     only where a pointer is four bytes.
#   test_transfer     transfer.c's eleven _Static_asserts pin struct iovec and
#                     struct msghdr to the 4.4BSD shape.  At this width they
#                     hold against glibc's own definitions, unmodified, so the
#                     file compiles here with nothing weakened.
#
# The fuzzers read bytes chosen by someone else: unauthenticated multicast and
# a TLS server's handshake before any key exists to check it against.  The
# X.509 harness supplies deterministic verification coverage at the same
# target-compatible width.  The last two are the socket sources that were
# outside the host tier until 2026-08-27, both for the same reason: they are
# the ones whose pointer round trips through 32-bit slots are load-bearing.
HOST32_TEST_TARGETS=(fuzz_mdns fuzz_tls_crypto tls_rsa_key_regression test_tls_x509
                     test_tcp_handler test_transfer test_cork test_cork_fast
                     test_transfer_no_gso test_cork_no_gso test_cork_fast_no_gso
                     test_oob_filter tls_rsa_bounds tls_rsa_modulus_parity)
HOST32_TEST_REGEX='(fuzz_mdns|fuzz_tls_crypto)_(seeds|sweep(_[0-9]+)?)$|^tls_rsa_key_regression$|tls_x509_checks$|^tcp_handler_packets$|^transfer_scatter_gather(_no_gso)?$|^cork_small_writes(_fastpath)?(_no_gso)?$|^oob_filter_payload_guard$|^tls_rsa_bounds$|^tls_rsa_modulus_parity$'
# 7 until fuzz_tls_crypto_sweep was split into four streams to get under the
# ten-second budget; 10 then, 13 once fuzz_mdns_sweep followed it at 9.31 s of
# that budget, and 21 when four streams each turned out to still be 8.14 s on
# the runner and became eight.  BOTH live inside the 32-bit-only block in
# tests/fuzz/CMakeLists.txt, so neither split moves HOST_TESTS_EXPECTED --
# which is how the first attempt at this failed, locally and not on a runner.
# 23 with cork_small_writes and its _fastpath arm: cork.c with transfer.c
# around it, whose ABI asserts make it 32-bit, as test_transfer is.
# 24 with tls_rsa_key_regression (F-276), ami_tls_crypto.c as fuzz_tls_crypto.
# 25 with oob_filter_payload_guard (N-074), oob.c as a 32-bit target.
# 26 with tls_rsa_bounds (N-146), both RSA methods' modulus, output and
# scratch bounds; 32-bit for tls_rsa_key_regression's reason.
# 27 with tls_rsa_modulus_parity (N-171), ours refusing an even modulus
# before any exponentiation; the same reason.
# 30 with GSO-disabled transfer and both cork paths, alongside the default builds.
HOST32_TESTS_EXPECTED=30

stage_host32() {
    hr "host tests (32-bit: mDNS, TLS crypto, X.509, TCP:, transfer)"

    if ! (echo 'int main(void){return 0;}' > "$BUILD/m32probe.c" &&
          "${CC:-cc}" -m32 "$BUILD/m32probe.c" -o "$BUILD/m32probe") 2>/dev/null; then
        skip "host32: no -m32 on this host (needs gcc-multilib on Debian/Ubuntu),\
 the mDNS, TLS-crypto, X.509, TCP: handler and transfer tests did not run"
        return "$NOTHING"
    fi

    cmake -S . -B "$BUILD/host32" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_FLAGS=-m32 -DCMAKE_CXX_FLAGS=-m32 -DCMAKE_EXE_LINKER_FLAGS=-m32 \
        > "$BUILD/host32-configure.log" 2>&1 || {
            tail -30 "$BUILD/host32-configure.log"; fail "host32 configure"; return 1; }

    cmake --build "$BUILD/host32" --parallel "$JOBS" \
        --target "${HOST32_TEST_TARGETS[@]}" \
        || { fail "host32 build"; return 1; }

    ( cd "$BUILD/host32" && ctest --output-on-failure --parallel "$JOBS" \
           -R "$HOST32_TEST_REGEX" ) 2>&1 | tee "$BUILD/host32-ctest.log"
    [ "${PIPESTATUS[0]}" = 0 ] || { fail "host32 ctest"; return 1; }

    tools/check-test-duration.sh "$BUILD/host32-ctest.log" ||
        { fail "a 32-bit host test runs too long"; return 1; }

    # An empty or incomplete selection here would otherwise pass as a green
    # stage that tested nothing.  The two fuzzers register two cases each and
    # the X.509, TCP: handler and transfer harnesses register one apiece.
    local n want
    want="$HOST32_TESTS_EXPECTED"
    n=$( (cd "$BUILD/host32" && ctest -N -R "$HOST32_TEST_REGEX" 2>/dev/null | sed -n 's/^Total Tests: //p') )
    note "$n 32-bit test(s) registered"
    [ "${n:-0}" -ge "$want" ] || {
        fail "host32 registered $n tests, expected $want"; return 1; }
}

# -------------------------------------------------------------- sanitize ----

# The host tier again, both widths, built under -fsanitize=address,undefined
# with recovery off and leaks fatal.  The target cannot run a sanitizer, so
# this is the only place a stray write in the portable stack sources faults
# instead of corrupting another task.  Gated like analyze: out of the default
# stage list, run by naming it or by AMINETXDUO_SANITIZE=1, and CI does both,
# so nothing lands unsanitized.

stage_sanitize() {
    # Not in the default stage list, and that is all the gating there is.
    # Naming the stage runs it; so does AMINETXDUO_SANITIZE=1, which the main
    # loop turns into a named stage.  A second refusal in here made both forms
    # of the ask do nothing, which is what stage_analyze's comment describes.
    hr "sanitizers (host, 64-bit)"

    # Leak reports fail the run wherever the runtime has a detector.  Linux
    # ASan turns LSan on by itself; macOS carries the detector but off, and on
    # some Apple toolchains it is absent entirely, so probe rather than assume:
    # asking for a detector that is not there aborts every test at startup.
    local leakopt="" probe="$BUILD/sanprobe"
    if echo 'int main(void){return 0;}' > "$probe.c" &&
       "${CC:-cc}" -fsanitize=address "$probe.c" -o "$probe" 2>/dev/null &&
       ASAN_OPTIONS=detect_leaks=1 "$probe" >/dev/null 2>&1; then
        leakopt="detect_leaks=1"
    else
        case "$(uname -s)" in
            Linux) leakopt="detect_leaks=1" ;;   # on by default anyway
            *) skip "sanitize: no leak detector in this host's ASan runtime,\
 leaks were NOT checked here (the Linux runner checks them)" ;;
        esac
    fi
    export ASAN_OPTIONS="${leakopt:+$leakopt:}${ASAN_OPTIONS:-}"
    export UBSAN_OPTIONS="print_stacktrace=1:${UBSAN_OPTIONS:-}"

    cmake -S . -B "$BUILD/san" \
        -DCMAKE_BUILD_TYPE=Release \
        -DAMINETXDUO_SANITIZE=ON \
        -DCMAKE_PROJECT_INCLUDE="$ROOT/cmake/ci-warnings.cmake" \
        > "$BUILD/san-configure.log" 2>&1 || {
            tail -30 "$BUILD/san-configure.log"; fail "sanitize configure"; return 1; }
    note "$(grep -o 'sanitize: .*' "$BUILD/san-configure.log" | head -1)"

    local targets
    targets=$(host_test_targets "$BUILD/san") || return 1
    # shellcheck disable=SC2086
    cmake --build "$BUILD/san" --parallel "$JOBS" \
        --target $targets || { fail "sanitize build"; return 1; }

    ( cd "$BUILD/san" && ctest --output-on-failure --parallel "$JOBS" ) \
        2>&1 | tee "$BUILD/san-ctest.log"
    [ "${PIPESTATUS[0]}" = 0 ] || { fail "sanitize ctest"; return 1; }

    # The arm the budget is really for: everything here is three times the
    # host arm, so it is where a case grows past ten seconds first.
    tools/check-test-duration.sh "$BUILD/san-ctest.log" ||
        { fail "a sanitizer test runs too long"; return 1; }

    # Exact, both directions, for stage_host's reason: a gate that drifts
    # below what it guards has already failed.
    local n want
    want="$HOST_TESTS_EXPECTED"
    n=$( (cd "$BUILD/san" && ctest -N 2>/dev/null | sed -n 's/^Total Tests: //p') )
    note "$n sanitized tests ran (expected $want)"
    if [ "${n:-0}" -ne "$want" ]; then
        fail "sanitize registered $n tests, expected $want"
        return 1
    fi

    hr "sanitizers (host, 32-bit)"

    # m68k is ILP32, and the host32 drivers exist for the type-width
    # assumptions a 64-bit build cannot represent, so they get sanitized too.
    if ! (echo 'int main(void){return 0;}' > "$BUILD/m32probe.c" &&
          "${CC:-cc}" -m32 "$BUILD/m32probe.c" -o "$BUILD/m32probe") 2>/dev/null; then
        skip "sanitize32: no -m32 on this host (needs gcc-multilib on\
 Debian/Ubuntu), the 32-bit tier was not sanitized here"
        return 0
    fi

    cmake -S . -B "$BUILD/san32" \
        -DCMAKE_BUILD_TYPE=Release \
        -DAMINETXDUO_SANITIZE=ON \
        -DCMAKE_C_FLAGS=-m32 -DCMAKE_CXX_FLAGS=-m32 -DCMAKE_EXE_LINKER_FLAGS=-m32 \
        > "$BUILD/san32-configure.log" 2>&1 || {
            tail -30 "$BUILD/san32-configure.log"; fail "sanitize32 configure"; return 1; }

    # The configure degrades to UBSan alone where -m32 has no ASan runtime.
    # That is a recorded gap, not a quiet one.
    local mode
    mode=$(grep -o 'sanitize: .*' "$BUILD/san32-configure.log" | head -1)
    note "$mode"
    case "$mode" in
        *undefined\ only*) skip "sanitize32: no 32-bit ASan runtime on this\
 host, the 32-bit tier ran under UBSan alone" ;;
    esac

    cmake --build "$BUILD/san32" --parallel "$JOBS" \
        --target "${HOST32_TEST_TARGETS[@]}" \
        || { fail "sanitize32 build"; return 1; }

    ( cd "$BUILD/san32" && ctest --output-on-failure --parallel "$JOBS" \
           -R "$HOST32_TEST_REGEX" ) 2>&1 | tee "$BUILD/san32-ctest.log"
    [ "${PIPESTATUS[0]}" = 0 ] || { fail "sanitize32 ctest"; return 1; }

    # Where fuzz_tls_crypto_sweep was 16.15 s: the budget is per ARM, and
    # wiring it into two of the four left the slowest test in the tree
    # unwatched.
    tools/check-test-duration.sh "$BUILD/san32-ctest.log" ||
        { fail "a 32-bit sanitizer test runs too long"; return 1; }

    local n32 want32
    want32="$HOST32_TESTS_EXPECTED"
    n32=$( (cd "$BUILD/san32" && ctest -N -R "$HOST32_TEST_REGEX" 2>/dev/null | sed -n 's/^Total Tests: //p') )
    note "$n32 sanitized 32-bit tests ran (expected $want32)"
    if [ "${n32:-0}" -ne "$want32" ]; then
        fail "sanitize32 registered $n32 tests, expected $want32"
        return 1
    fi
}

# ----------------------------------------------------------------- cross ----

stage_cross() {
    # Compile the native crash supervisor even when the licensed emulator
    # tier is not available on a PR runner.
    bash tests/tools/cli/build.sh "$BUILD/cli-helpers" || {
        fail "CLI crash supervisor/control cross build"
        return 1
    }
    local entry name opts

    # The Developer drawer's inline/proto/pragma headers are committed, so
    # packaging never needs sfdc, which means nothing would notice them
    # drifting from the SFD they came from.  This is what notices.
    if [ -x "${AMIGA_TOOLCHAIN_ROOT:-}/bin/sfdc" ] || command -v sfdc >/dev/null; then
        if tools/gen-developer.sh --check > "$BUILD/gen-developer.log" 2>&1; then
            note "Developer drawer headers match developer/sfd/aminetxduo_lib.sfd"
        else
            cat "$BUILD/gen-developer.log"
            fail "Developer drawer headers are stale (tools/gen-developer.sh)"
        fi
    else
        skip "cross: no sfdc, the Developer drawer headers were NOT checked\
 against developer/sfd/aminetxduo_lib.sfd"
    fi

    # Same argument one file over, and it had already gone wrong.  The LVO
    # table is generated from the NDK pragmas, and the four RFC 3493 if_*
    # vectors at -0x372..-0x384 had been added to the OUTPUT by hand, so the
    # generator no longer reproduced its own files: the next regeneration
    # would have silently deleted four shipped LVOs.  Nothing ran --check,
    # which is why nothing said so.  This runs it.
    if python3 tools/gen_vectors.py \
           --ndk "$AMIGA_TOOLCHAIN_ROOT/m68k-amigaos/ndk-include" \
           --check > "$BUILD/gen-vectors.log" 2>&1; then
        note "LVO table reproduces: $(tail -1 "$BUILD/gen-vectors.log")"
    else
        cat "$BUILD/gen-vectors.log"
        fail "src/bsdsocket/bsdsocket_vectors.[ch] do not match\
 tools/gen_vectors.py"
    fi

    # AMINETXDUO_CI_CROSS=default builds just one, what the emulator tier
    # needs, and what you want when bisecting.  A NAME THAT MATCHES NOTHING IS
    # AN ERROR: it used to skip every configuration and report green,
    # so `AMINETXDUO_CI_CROSS=deafult tools/ci.sh cross` compiled nothing at
    # all and said so nowhere.
    if [ -n "${AMINETXDUO_CI_CROSS:-}" ]; then
        local want unknown=""
        for want in $AMINETXDUO_CI_CROSS; do
            case " ${CROSS_CONFIGS[*]%%:*} " in
                *" $want "*) ;;
                *) unknown="$unknown $want" ;;
            esac
        done
        if [ -n "$unknown" ]; then
            hr "cross builds"
            echo "AMINETXDUO_CI_CROSS names no such configuration:$unknown" >&2
            echo "known:  ${CROSS_CONFIGS[*]%%:*}" >&2
            fail "AMINETXDUO_CI_CROSS=$AMINETXDUO_CI_CROSS matched nothing;\
 nothing was built"
            return 1
        fi
    fi

    for entry in "${CROSS_CONFIGS[@]}"; do
        name="${entry%%:*}"
        opts="${entry#*:}"

        if [ -n "${AMINETXDUO_CI_CROSS:-}" ]; then
            case " $AMINETXDUO_CI_CROSS " in
                *" $name "*) ;;
                *) continue ;;
            esac
        fi

        hr "cross build: $name ${opts:-(default)}"

        # A CACHED -D OUTLIVES ITS ARM, AND THAT IS HOW AN ARM BUILDS A
        # CONFIGURATION NOBODY ASKS FOR.  cmake is re-run with $opts below
        # every time, so any value still PASSED is current.  A value DROPPED
        # from CROSS_CONFIGS is not passed at all, and CMake keeps the cached
        # one forever: `cmake -B dir -DAMINETXDUO_DHCP=OFF` then `cmake -B dir`
        # leaves AMINETXDUO_DHCP:BOOL=OFF.
        #
        # micro carried -DAMINETXDUO_DHCP=OFF until DHCP came back to it.
        # Every reused build/ci/micro went on building DHCP off and reporting
        # itself as micro -- 156,260 bytes against the 167,984 a fresh
        # configure of the same arm produces.  A size taken out of such a
        # directory is of a configuration that does not exist.
        #
        # The option set is the directory's identity, so record it beside the
        # directory and start over when it changes.  This subsumes the CPU
        # case: AMINETXDUO_CPU=any and =68000 derive the same -m68000 and
        # cannot be told apart by their flags, but they are different $opts.
        optsig="$BUILD/$name.opts"
        if [ -d "$BUILD/$name" ] &&
           [ "$(cat "$optsig" 2>/dev/null || true)" != "$opts" ]; then
            note "arm options changed since this directory was configured;\
 configuring it fresh"
            # ${var:?} on both halves: shellcheck SC2115, and it is a real
            # guard -- an empty BUILD or name here would `rm -rf /`.
            rm -rf "${BUILD:?}/${name:?}"
        fi

        refresh_cmake_compiler_cache \
            "$BUILD/$name" "$AMIGA_TOOLCHAIN_ROOT/bin/m68k-amigaos-gcc" \
            "cross/$name"

        # shellcheck disable=SC2086
        cmake -S . -B "$BUILD/$name" \
            -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-m68k-amigaos.cmake \
            -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_PROJECT_INCLUDE="$ROOT/cmake/ci-warnings.cmake" \
            $opts > "$BUILD/$name-configure.log" 2>&1 || {
                tail -30 "$BUILD/$name-configure.log"; fail "configure $name"; continue; }

        # Only after a configure that succeeded: a failed one leaves the
        # directory in whatever state it reached, and claiming it is this
        # arm's would skip the wipe next time.
        printf '%s\n' "$opts" > "$optsig"

        if cmake --build "$BUILD/$name" --parallel "$JOBS" > "$BUILD/$name-build.log" 2>&1; then
            note "built clean"

            # And that no runtime helper became a call to itself.  It links,
            # exports the right symbol, and eats the stack; see the script.
            # And that the per-frame receive helpers are still inlined.  Only
            # the arm that keeps its symbols can answer; every other one skips.
            if tools/check-hot-calls.sh "$BUILD/$name" \
                    > "$BUILD/$name-hot-calls.log" 2>&1; then
                note "$(sed -n 's/^hot_calls=PASS /hot receive calls: /p' \
                      "$BUILD/$name-hot-calls.log" | head -1)"
            elif grep -q 'hot_calls=skipped' "$BUILD/$name-hot-calls.log"; then
                : # stripped or no toolchain: the instr arm is the one that answers
            else
                cat "$BUILD/$name-hot-calls.log"
                fail "a per-frame receive helper is no longer inlined ($name)"
            fi

            if tools/check-rt-recursion.sh "$BUILD/$name" \
                    > "$BUILD/$name-rt-recursion.log" 2>&1; then
                note "$(sed -n 's/^rt_recursion=/runtime helpers: /p' \
                      "$BUILD/$name-rt-recursion.log" | head -1)"
            elif grep -q 'rt_recursion=skipped' "$BUILD/$name-rt-recursion.log"; then
                skip "cross: $(cat "$BUILD/$name-rt-recursion.log")"
            else
                cat "$BUILD/$name-rt-recursion.log"
                fail "a compiler runtime helper calls itself ($name)"
            fi

            # And that no shipped image took libgcc's 64-bit helpers instead of
            # the dispatched ones.  It links and runs either way; the only
            # evidence is the linker map.
            if tools/check-rt-helpers.sh "$BUILD/$name" \
                    > "$BUILD/$name-rt-helpers.log" 2>&1; then
                note "$(sed -n 's/^rt_helpers=/runtime helper source: /p' \
                      "$BUILD/$name-rt-helpers.log" | head -1)"
            elif grep -q 'rt_helpers=skipped' "$BUILD/$name-rt-helpers.log"; then
                skip "cross: $(cat "$BUILD/$name-rt-helpers.log")"
            else
                cat "$BUILD/$name-rt-helpers.log"
                fail "a shipped image takes libgcc's 64-bit helpers ($name)"
            fi

            # And that the event ring's sentences are outside every resident
            # image while the ami_log() tier is inside it.  The ring answers a
            # user who has only ShowNetStatus; the serial tier answers one who
            # can capture RawPutChar.  They are different mechanisms and the
            # moment a ring message is written as prose in a library, the ring
            # is a worse serial log rather than a second answer.  Every
            # configuration, because an image is only as small as its largest
            # build.
            if tools/check-no-diag-strings.sh "$BUILD/$name" \
                    > "$BUILD/$name-diag-strings.log" 2>&1; then
                note "$(sed -n 's/^diag_strings=/diagnostic strings: /p' \
                      "$BUILD/$name-diag-strings.log" | head -1)"
            elif grep -q 'diag_strings=skipped' "$BUILD/$name-diag-strings.log"; then
                skip "cross: $(grep 'diag_strings=skipped' \
                      "$BUILD/$name-diag-strings.log" | head -1)"
            else
                cat "$BUILD/$name-diag-strings.log"
                fail "a diagnostic sentence is in a shipped image ($name)"
            fi

            # And that bsdsocket.library's memcpy is net68k's.  The link
            # succeeds with libc's, which is how every -flto build up to
            # 0.28.3 shipped a byte loop as the recv() copy; only the map
            # says which one came in.
            if tools/check-memcpy-hook.sh "$BUILD/$name" \
                    > "$BUILD/$name-memcpy-hook.log" 2>&1; then
                note "$(sed -n 's/^memcpy_hook=/memcpy hook: /p' \
                      "$BUILD/$name-memcpy-hook.log" | head -1)"
            else
                cat "$BUILD/$name-memcpy-hook.log"
                fail "bsdsocket.library links libc's memcpy ($name)"
            fi

            # And how big the resident images came out.  bsdsocket.library and
            # anxnet.device are open for the life of the machine, so their
            # size is RAM; nothing above measures it, which is how 0.26.0
            # shipped 27,948 bytes of serial-log sentences past a green gate.
            if tools/check-image-size.sh "$BUILD/$name" \
                    > "$BUILD/$name-image-size.log" 2>&1; then
                note "$(sed -n 's/^image_size=PASS /resident images: /p' \
                      "$BUILD/$name-image-size.log" | head -1)"
            elif grep -q 'image_size=skipped' "$BUILD/$name-image-size.log"; then
                : # a build that does not ship, or has no images
            else
                cat "$BUILD/$name-image-size.log"
                fail "a resident image is over its budget ($name)"
            fi

            # And the allocation behind them.  sizeof(AmiNetStack) is what
            # running the stack costs for as long as the machine is up; the
            # 2026-09-05 campaign cut the minimal drawer's by 78 per cent with
            # nothing in front of it the whole way.
            if tools/check-ram-size.sh "$BUILD/$name" \
                    > "$BUILD/$name-ram-size.log" 2>&1; then
                note "$(sed -n 's/^ram_size=PASS /resident allocation: /p' \
                      "$BUILD/$name-ram-size.log" | head -1)"
            elif grep -q 'ram_size=skipped' "$BUILD/$name-ram-size.log"; then
                : # a build that does not ship, or has no compile database
            else
                cat "$BUILD/$name-ram-size.log"
                fail "sizeof(AmiNetStack) is over its budget ($name)"
            fi

            # And that every image the configuration produced would actually
            # be relocated by LoadSeg.  THE WHOLE TREE, not the four the
            # deploy carries: the libraries have linked --gc-sections all
            # along, and it was tests/ -- ten images under the LTO
            # configuration the release is now built with, plus AtfTcpSocket
            # in both arms -- that came out at 10 or 12 loadable hunks and
            # zero HUNK_RELOC32.  Those link, pass every host test, and jump
            # into low memory on the machine.  A test tier that produces
            # silently dead binaries cannot gate a release, and nothing here
            # could tell, because a link-success check cannot see an address
            # that was never fixed up.  Every configuration, because the
            # shape depends on the flags: -flto reaches it one way and a
            # program linking none of our code reaches it another.
            if tools/check-hunk-relocs.sh "$BUILD/$name" \
                    > "$BUILD/$name-hunk-relocs.log" 2>&1; then
                note "$(sed -n 's/^hunk_relocs=/relocation tables: /p' \
                      "$BUILD/$name-hunk-relocs.log" | head -1)"
            elif grep -q 'hunk_relocs=skipped' "$BUILD/$name-hunk-relocs.log"; then
                skip "cross: $(grep 'hunk_relocs=skipped' \
                      "$BUILD/$name-hunk-relocs.log" | head -1)"
            else
                cat "$BUILD/$name-hunk-relocs.log"
                fail "an image links with no relocation table ($name)"
            fi
        else
            # `|| tail`, not a bare pipeline.  Under `set -euo pipefail` the
            # grep exits 1 when nothing matches and 141 when head -20 closes
            # the pipe on a broad break, and either one killed the shell here
            # before `fail` recorded anything, before the remaining configs
            # were attempted and before the summary printed.  The fallback also
            # gives this path the log tail the configure path above already has,
            # so a failure is never reported with no output at all.
            grep -E "error:|Error" "$BUILD/$name-build.log" | head -20 \
                || tail -30 "$BUILD/$name-build.log"
            fail "build $name"
        fi
    done

}

# ----------------------------------------------------------- stackframes ----

stage_stackframes() {
    # The stack every path in the shipping libraries needs, against a budget.
    # Its own build: -fstack-usage and -save-temps=obj change no code but are
    # in no configuration above, and the frames this bounds -- the DHCP/RA
    # absorb among them -- grew from 1280 to 1412 unobserved, because nothing
    # that did not need a guest ever looked at them.
    if tools/check-stack-frames.sh "$BUILD/stackframes" \
            > "$BUILD/stack-frames.log" 2>&1; then
        note "$(sed -n 's/^stack_frames=/stack frames: /p' \
              "$BUILD/stack-frames.log" | head -1)"
    elif grep -q 'stack_frames=skipped' "$BUILD/stack-frames.log"; then
        skip "cross: $(grep 'stack_frames=skipped' \
              "$BUILD/stack-frames.log" | head -1)"
    else
        cat "$BUILD/stack-frames.log"
        fail "a path outgrew its stack budget"
    fi
}

# ----------------------------------------------------------- conformance ----

stage_conformance() {
    hr "conformance suite (build only)"
    # It is a submodule and it compiles for m68k, so it belongs in the build
    # tier even though running it needs an emulator AND a2065.device.
    if [ ! -e third_party/bsdsocktest/.git ]; then
        skip "conformance: third_party/bsdsocktest is not checked out, the suite\
 was not built"
        return "$NOTHING"
    fi
    # -b, or conf_launcher is silently left out. build.sh looks for the crash
    # guard in build/cm, which this script never produces; without the flag it
    # printed one line on stderr, exited 0, and the next
    # tests/conformance/run-conformance.sh stopped with "missing
    # conf_launcher" -- a build stage that reported success and had not built
    # the thing the run needs.
    tests/conformance/build.sh -b "$BUILD/default" \
        > "$BUILD/conformance.log" 2>&1 || {
        tail -30 "$BUILD/conformance.log"; fail "conformance build"; return 1; }
    if [ ! -f build/bsdsocktest/conf_launcher ]; then
        tail -5 "$BUILD/conformance.log"
        fail "conformance: conf_launcher was not built, so\
 tests/conformance/run-conformance.sh cannot start the suite. It needs\
 $BUILD/default/src/common/libaminetxduo_common.a,\
 which the cross stage produces -- run that first."
        return 1
    fi
    note "$(grep -c '  CC ' "$BUILD/conformance.log" || true) translation units"
    note "build/bsdsocktest/bsdsocktest, build/bsdsocktest/conf_launcher"
}

# -------------------------------------------------------------- the web ----

stage_clientshims() {
    hr "the SSH/SCP port's shims, with the prototype gate on"

    local toolchain_root
    toolchain_root=$(tools/fetch-toolchain.sh --print-root) || return 1
    if ! python3 tools/toolchain-allocator-selftest.py "$toolchain_root" > "$BUILD/tcallocator.log" 2>&1; then
        cat "$BUILD/tcallocator.log"
        fail "toolchain allocator positive/negative controls"
        return 1
    fi
    if ! python3 tools/toolchain-branch-selftest.py "$toolchain_root" > "$BUILD/tcbranch.log" 2>&1; then
        cat "$BUILD/tcbranch.log"
        fail "toolchain branch/indexed PC8 controls"
        return 1
    fi

    local rc=0

    tools/check-client-shims.sh > "$BUILD/client-shims.log" 2>&1 || rc=$?
    if [ "$rc" -eq 0 ]; then
        note "$(sed -n 's/^client_shims=/client shims: /p' \
              "$BUILD/client-shims.log" | head -1)"
    else
        cat "$BUILD/client-shims.log"
        fail "a port shim defines a function nothing declares" \
             "(tools/check-client-shims.sh)"
        return 1
    fi
}

stage_web() {
    hr "httpd's pages"

    #
    # src/tools/web/{shell,console,files}.html are COMMITTED
    # and the m68k build only copies them, so nothing about `cmake --build`
    # needs node.  The price of that is that a file can drift from the
    # TypeScript it was generated from, and a page a commit behind its sources
    # is a page whose bug is already fixed in a source nobody rebuilt.  This is
    # the check that catches it.
    #
    # All three pages, each by its own builder: they share no bundle -- the Shell's
    # carries a vendored terminal and two webfonts, the console's carries a
    # planar decoder, and the file manager speaks WebDAV -- and checking fewer
    # than all three would let the omitted one rot exactly as far.
    #
    # esbuild comes from npm and this may be a runner with no network, so a
    # missing node_modules is a SKIP with the command to fix it -- but a node
    # that is present and a page that does not match is a FAILURE.
    #
    if ! command -v node > /dev/null; then
        skip "web: node is not installed, the browser pages were not\
 checked against their sources (node tools/web/build.mjs --check)"
        return "$NOTHING"
    fi

    if [ ! -d tools/web/node_modules/esbuild ] ||
       [ ! -d tools/web/node_modules/@codemirror/commands ] ||
       [ ! -d tools/web/node_modules/@codemirror/search ] ||
       [ ! -d tools/web/node_modules/@codemirror/state ] ||
       [ ! -d tools/web/node_modules/@codemirror/view ]; then
        if ! (cd tools/web && npm ci --silent --no-audit --no-fund) \
                > "$BUILD/web-npm.log" 2>&1; then
            tail -5 "$BUILD/web-npm.log"
            skip "web: npm could not install the bundler, the pages were not\
 checked (cd tools/web && npm ci)"
            return "$NOTHING"
        fi
    fi

    if node tools/web/build.mjs --check > "$BUILD/web.log" 2>&1; then
        note "$(cat "$BUILD/web.log")"
    else
        cat "$BUILD/web.log"
        fail "web (shell.html does not match src/tools/web/client)"
        return 1
    fi

    if node tools/web/build-console.mjs --check \
            > "$BUILD/web-console.log" 2>&1; then
        note "$(cat "$BUILD/web-console.log")"
    else
        cat "$BUILD/web-console.log"
        fail "web (console.html does not match src/tools/web/client/console)"
        return 1
    fi

    if node tools/web/build-files.mjs --check \
            > "$BUILD/web-files.log" 2>&1; then
        note "$(cat "$BUILD/web-files.log")"
    else
        cat "$BUILD/web-files.log"
        fail "web (files.html does not match src/tools/web/client/files)"
        return 1
    fi

    # The typings are the half esbuild does not do: it strips the types and
    # never reads them.
    if (cd tools/web && ./node_modules/.bin/tsc \
            -p ../../src/tools/web/tsconfig.json --noEmit) \
            > "$BUILD/web-tsc.log" 2>&1; then
        note "TypeScript clean"
    else
        cat "$BUILD/web-tsc.log"
        fail "web (tsc)"
        return 1
    fi

    #
    # THE DECODER'S OWN PIXELS, which nothing above reaches.  --check says the
    # committed page matches its TypeScript and tsc says the types agree;
    # neither runs the planar unpack.  Bit order, plane order and the padding
    # in bytesPerRow are four ways to be wrong that all draw a picture rather
    # than raise an error.  This decodes with the real modules against a
    # reference built the other way round, and covers the .pfs round trip and
    # the APNG export against a reader sharing no line with the encoder.
    #
    # It was named by no stage at all, so none of it had ever gone red in CI.
    # It builds its own bundle with the esbuild this stage already guarantees.
    #
    if node tools/web/console-selftest.mjs \
            > "$BUILD/web-console-selftest.log" 2>&1; then
        note "console selftest: $(grep -c '^ok' \
              "$BUILD/web-console-selftest.log" || true) checks passed"
    else
        cat "$BUILD/web-console-selftest.log"
        fail "web (the console decoder does not reproduce its reference\
 pixels)"
        return 1
    fi

    # The /shell prompt replay turns on one client-side branch -- whether
    # `?fresh=1` rides a given upgrade -- which tsc cannot see either: it is a
    # value in a URL, not a type.  This drives the real Wire class against a
    # stubbed WebSocket and checks first-load, reconnect and refused-retry.
    if node tools/web/wire-selftest.mjs \
            > "$BUILD/web-wire-selftest.log" 2>&1; then
        note "wire selftest: $(grep -c '^ok' \
              "$BUILD/web-wire-selftest.log" || true) checks passed"
    else
        cat "$BUILD/web-wire-selftest.log"
        fail "web (the Wire class sends fresh=1 on the wrong upgrade)"
        return 1
    fi

    # Exercise the host adapter as well as the browser pages. In particular,
    # HTTP failures are process status 2 with JSON on stderr; function-only
    # tests cannot catch a CLI caller reading the wrong stream.
    if node --test tools/web/remote-control.test.mjs \
            > "$BUILD/web-remote-control.log" 2>&1; then
        note "remote-control protocol and CLI tests passed"
    else
        cat "$BUILD/web-remote-control.log"
        fail "web (remote-control protocol or CLI contract)"
        return 1
    fi

    # And every vendored drawer is meant to be upstream's, byte for byte.
    # Each carries its own PROVENANCE: a comment block and then a plain
    # sha256sum list, which is why the comments are stripped and the rest is
    # handed to the checker as it stands.  macOS ships a sha256sum with no
    # --check, so every drawer read as edited there; shasum takes the same
    # list.
    #
    # The probe checks a line that must verify -- /dev/null's own hash -- so a
    # tool that takes --check and a tool that prints usage for it are told
    # apart by the answer, not by the name.
    local SHA256_CHECK
    local _empty=e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855
    if printf '%s  /dev/null\n' "$_empty" | sha256sum --check --status 2> /dev/null; then
        SHA256_CHECK="sha256sum --check --status"
    elif command -v shasum > /dev/null 2>&1; then
        SHA256_CHECK="shasum -a 256 --check --status"
    else
        fail "web (no sha256sum --check and no shasum, cannot verify vendored bytes)"
        return 1
    fi
    for v in src/tools/web/vendor/*/; do
        [ -f "$v/PROVENANCE" ] || continue
        if (cd "$v" && grep -v '^#' PROVENANCE | grep . |
                $SHA256_CHECK) 2> /dev/null; then
            note "vendored $(basename "$v") matches its recorded hashes"
        else
            fail "web ($v has been edited, see its PROVENANCE)"
            return 1
        fi
    done
}

# -------------------------------------------------------------- analyse ----

stage_analyze() {
    #
    # NOT IN THE DEFAULT STAGE LIST, and that is the whole of the gating now.
    # It is 2.5 minutes and it was being re-run by parallel agents told to
    # "run the full set once at the end", so it costs an explicit ask: either
    # name the stage or set AMINETXDUO_ANALYZE=1, and the main loop adds it to
    # the default list for the second.
    #
    # IT USED TO REFUSE HERE AS WELL, and that made both forms of the ask
    # do nothing.  `tools/ci.sh analyze` named the stage and got a skip
    # because the variable was unset; `AMINETXDUO_ANALYZE=1 tools/ci.sh` set
    # the variable and got a default list the stage is not in, and printed
    # "analyze NOT RUN" and "all green" in the same summary.  A gate that
    # answers an explicit request by doing nothing is worse than no gate.
    #
    hr "static analysis (cross)"

    export AMINETXDUO_ANALYZE_BUILD="$BUILD/analyze"

    if tools/analyze.sh > "$BUILD/analyze.log" 2>&1; then
        # The uncovered units are the number worth reading, so print them here
        # too rather than only in the log nobody opens on a green run.
        grep '^NOT COVERED' "$BUILD/analyze.log" | while read -r l; do note "$l"; done
        note "$(grep 'known findings' "$BUILD/analyze.log")"
    else
        cat "$BUILD/analyze.log"
        fail "analyze (-fanalyzer)"
    fi

    # cppcheck is not part of the toolchain and CI runners may not have it.
    # Say so out loud rather than passing quietly: a stage that skips without
    # a word reads as coverage it is not providing.
    if ! command -v cppcheck > /dev/null; then
        skip "analyze: cppcheck is not installed, that half of the stage did not\
 run"
        return 0
    fi
    if tools/cppcheck.sh > "$BUILD/cppcheck.log" 2>&1; then
        note "$(grep 'known findings' "$BUILD/cppcheck.log")"
    else
        cat "$BUILD/cppcheck.log"
        fail "analyze (cppcheck)"
    fi
}

# -------------------------------------------------------------- emulator ----

# Which emulator runs the guests.  Amiberry, and only Amiberry: fs-uae needs an
# X server, and the 3.1.66 build has no SLIRP, so every guest booted, ran
# nothing and timed out with no DH0:.done, which reads exactly like a crash in
# the code under test.  All eight tier-2 tests failed that way and all eight
# pass under Amiberry.
EMU_RUNNER="${AMINETXDUO_EMU_RUNNER:-tools/amiberry-run.sh}"

# ------------------------------------------------------- the LTO probe ----
#
# THE ONE HARNESS THAT NEEDS ITS OWN CONFIGURE, which is why it had no home.
# tests/crypto68k/run-lto-probe.sh refuses (exit 2) unless the build directory
# it is given was configured with AMINETXDUO_CRYPTO68K_LTO_PROBE=ON, and no
# arm in CROSS_CONFIGS turns it on -- so a row could name a runner all day and
# the runner would decline.
#
# It reproduces a real failure and nothing else does: only the FULL
# tls.library link brought back the late libcall the P-256 path lost to LTO,
# so a second static link is not the same test.  Library init runs the field
# known answers and both scalar-multiply paths in about fifteen seconds.
#
# A ROM and nothing else: no bsdsocket.library, no interface, no driver, no
# network, no peer.  Two targets are built rather than the tree, because the
# probe is a loader for tls.library and everything else in the configuration
# is the same code the `default` arm already compiled.
stage_ltoprobe() {
    hr "crypto68k LTO probe (tier 2, needs a ROM)"

    local dir="$BUILD/ltoprobe" rc=0

    if [ -z "${AMINETXDUO_KICKSTART:-}" ]; then
        lab_skip "lto probe: no AMINETXDUO_KICKSTART, so the P-256 paths in a real\
 tls.library link are unproven on this runner" || return 1
        return "$NOTHING"
    fi
    export AMINETXDUO_KICKSTART

    refresh_cmake_compiler_cache \
        "$dir" "$AMIGA_TOOLCHAIN_ROOT/bin/m68k-amigaos-gcc" ltoprobe

    cmake -S . -B "$dir" \
        -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-m68k-amigaos.cmake \
        -DCMAKE_BUILD_TYPE=Release \
        -DAMINETXDUO_CRYPTO68K_LTO_PROBE=ON \
        > "$BUILD/ltoprobe-configure.log" 2>&1 || {
            tail -30 "$BUILD/ltoprobe-configure.log"
            fail "lto probe: configure"
            return 1; }

    if ! cmake --build "$dir" --parallel "$JOBS" \
             --target tls_library crypto68k_lto_probe \
             > "$BUILD/ltoprobe-build.log" 2>&1; then
        tail -30 "$BUILD/ltoprobe-build.log"
        fail "lto probe: the tls.library link with the probe in it did not\
 build, which is itself the failure this arm exists to catch"
        return 1
    fi

    "$ROOT/tests/crypto68k/run-lto-probe.sh" -b "$dir" \
        2>&1 | tee "$BUILD/ltoprobe-run.log"
    rc="${PIPESTATUS[0]}"
    case "$rc" in
        0) note "PASS  tls.library loads and both P-256 paths answer" ;;
        2) fail "lto probe: the harness refused the build directory this stage\
 just configured -- read lto_probe_refused= above" ;;
        # The harness answers 1 both for a probe that ran and failed and for
        # an emulator that never started, and the lto_probe= line above is
        # what separates them, so it is quoted rather than interpreted here.
        *) fail "lto probe: $(sed -n 's/^lto_probe=/the probe did not pass: /p' \
                  "$BUILD/ltoprobe-run.log" | tail -1)
 -- a late libcall or a P-256 path did not survive the full tls.library link,\
 unless the line above says the run never started" ;;
    esac
    return "$rc"
}

# Geiger's two self-tests, the sampler's ground truth, on the CPU it profiles:
# geigerspin's samples must land in its kernels in proportion (--contain), and
# geigerchain's frame-pointer stacks must be the call chains it makes
# (--expect-stack).  Both run under Geiger in the guest; the profiles come
# back on DH0: and geiger-report, from the submodule, judges them here.  A
# submodule bump that breaks the sampler on a 68000 or a 68020 fails this.
emulator_geiger() {
    local arm="$1" cpuopt="$2" timeout="$3"
    local P="$BUILD/default/tools/profiler" R="$ROOT/third_party/geiger/host/geiger-report"
    local nm hd rc=0
    nm=$(sed -n 's/^CMAKE_NM:FILEPATH=//p' "$BUILD/default/CMakeCache.txt")
    for f in Geiger geigerspin geigerchain; do
        [ -f "$P/$f" ] || { fail "geiger/$arm: $f was not built"; return 1; }
    done
    # shellcheck disable=SC2086
    AMINETXDUO_RUN_TAG="ci-geiger-$arm" "$EMU_RUNNER" $cpuopt -t "$timeout" \
        -a "OUT=DH0:spin.prof DH0:geigerspin RANGES=DH0:spin.ranges" \
        "$P/Geiger" "$P/geigerspin" > "$BUILD/emu-geiger-$arm-spin.log" 2>&1 || rc=$?
    hd="$ROOT/build/amiberry-testhd-ci-geiger-$arm"
    if [ "$rc" -ne 0 ] || [ ! -s "$hd/spin.prof" ]; then
        tail -25 "$BUILD/emu-geiger-$arm-spin.log"
        fail "geiger/$arm: geigerspin did not run under Geiger (rc $rc)"
        return 1
    fi
    if python3 "$R" "$hd/spin.prof" --nm "$nm" --exe "$P/geigerspin" \
           --map "$P/geigerspin.map" --objdir "$P" --allow-unresolved \
           --contain "$hd/spin.ranges" > "$BUILD/geiger-$arm-spin.txt" 2>&1; then
        note "PASS  geiger/$arm: samples land in geigerspin's kernels, in proportion"
    else
        tail -20 "$BUILD/geiger-$arm-spin.txt"
        fail "geiger/$arm: geigerspin's samples are not where its kernels are"
    fi
    rc=0
    # shellcheck disable=SC2086
    AMINETXDUO_RUN_TAG="ci-geiger-$arm" "$EMU_RUNNER" $cpuopt -t "$timeout" \
        -a "CALLS=8 OUT=DH0:chain.prof DH0:geigerchain" \
        "$P/Geiger" "$P/geigerchain" > "$BUILD/emu-geiger-$arm-chain.log" 2>&1 || rc=$?
    if [ "$rc" -ne 0 ] || [ ! -s "$hd/chain.prof" ]; then
        tail -25 "$BUILD/emu-geiger-$arm-chain.log"
        fail "geiger/$arm: geigerchain did not run under Geiger (rc $rc)"
        return 1
    fi
    if python3 "$R" "$hd/chain.prof" --nm "$nm" --exe "$P/geigerchain" \
           --map "$P/geigerchain.map" --objdir "$P" --allow-unresolved \
           --expect-stack "chain_leaf<chain_mid<chain_outer_a<main" \
           --expect-stack "chain_leaf<chain_outer_b<main" \
           > "$BUILD/geiger-$arm-chain.txt" 2>&1; then
        note "PASS  geiger/$arm: $(grep '^stacks:' "$BUILD/geiger-$arm-chain.txt")"
    else
        tail -20 "$BUILD/geiger-$arm-chain.txt"
        fail "geiger/$arm: geigerchain's stacks are not its call chains"
    fi
}

stage_geiger() {
    hr "Geiger self-tests (tier 2)"
    [ -n "${AMINETXDUO_KICKSTART:-}" ] || { fail "no AMINETXDUO_KICKSTART"; return 1; }
    export AMINETXDUO_KICKSTART
    emulator_geiger 68020 "" 600
    AMINETXDUO_KICKSTART="${AMINETXDUO_KICKSTART_A600:-$AMINETXDUO_KICKSTART}" \
        emulator_geiger 68000 "-m A600" 1200
}

stage_emulator() {
    hr "emulator tests (tier 2)"

    # Check the emulator this stage will actually use, not a different one.
    # This asked for fs-uae while running Amiberry, so a machine with only
    # Amiberry -- which is every machine that works -- was told tier 2 could
    # not run, and the eight tests it would have passed never started.
    if [ ! -x "$EMU_RUNNER" ]; then
        fail "$EMU_RUNNER is missing, tier 2 cannot run"
        return 1
    fi
    if ! command -v amiberry >/dev/null 2>&1 &&
       [ ! -x "${AMIBERRY:-}" ] && [ ! -x "$HOME/amiberry/build/amiberry" ]; then
        fail "amiberry is not installed, tier 2 cannot run"
        return 1
    fi

    if [ -n "${AMINETXDUO_KICKSTART:-}" ]; then
        note "boot ROM: $AMINETXDUO_KICKSTART (supplied)"
    else
        fail "no AMINETXDUO_KICKSTART, this stage needs a boot ROM"
        return 1
    fi
    export AMINETXDUO_KICKSTART
    export AMINETXDUO_KICKSTART_EXT="${AMINETXDUO_KICKSTART_EXT:-}"

    # TWO MACHINES, ONE BUILD.  An A1200 and an A600, both running the build
    # that ships -- which since AMINETXDUO_CPU=any is -m68000 codegen chosen at
    # run time, so there is no separate 68000 tree to build any more and
    # nothing would be gained by one.  This is a stronger arm than the old
    # pair, not a weaker one: what executes on the 68000 is now the very
    # binary a user installs, rather than a variant nobody ships.
    #
    # The two machines still both matter.  That gap once hid a real defect in
    # this suite: soak_test's starvation floor was a constant tuned against
    # 68020 throughput, so the lowest-priority worker failed it on a 68000
    # while being perfectly healthy.
    if [ ! -d "$BUILD/default" ]; then
        fail "no $BUILD/default, run the cross stage first"
        return 1
    fi

    # Say this once, here, rather than letting four tests time out in turn.
    # An A600 booted with an A1200 ROM never reaches a Shell, and the only
    # evidence is an empty serial log, which is what a crash in the code under
    # test looks like too.
    if [ -z "${AMINETXDUO_KICKSTART_A600:-}" ]; then
        note "AMINETXDUO_KICKSTART_A600 is not set: the 68000 arm will fall back"
        note "  to AMINETXDUO_KICKSTART, and an A1200 ROM does not boot an A600."
        note "  Point it at the 40.63 A500/A600 image."
    elif [ ! -f "${AMINETXDUO_KICKSTART_A600}" ]; then
        fail "AMINETXDUO_KICKSTART_A600 is set to a file that does not exist"
        return 1
    fi

    # The green realm prototype was retired in 5f7fd3f22, including its cross
    # configuration.  Run the shipping build on both supported machines; do
    # not report that removed prototype as a skipped emulator arm.
    local entry exe timeout dir arm pair cpuopt tag budget
    for pair in default:a1200 default:a600; do
        dir="${pair%%:*}"
        arm="${pair##*:}"

        if [ ! -d "$BUILD/$dir" ]; then
            skip "emulator: no $BUILD/$dir, so the $dir arm ran no tests"
            continue
        fi

        # These budgets multiply the per-test ceilings below.  They are ceilings,
        # not fixed waits, so a passing run finishes long before them and paying
        # for headroom is free, and the hosted GitHub runner is markedly slower
        # at emulation than a dedicated box, enough to time a test out on the old
        # 68020 x1 / 68000 x2 budgets.  Doubled so a slow runner has rope.
        if [ "$arm" = "a600" ]; then
            # -m A600, not -c 68000.  Forcing cpu_type=68000 onto the default
            # A1200 makes a machine that does not exist: the quickstart puts up
            # an AGA board with a 68EC020 and the ROM to match, and the CPU line
            # then contradicts both.  It never reaches a Shell, so every test on
            # this arm timed out with an empty serial log and no DH0:.done,
            # which reads as eight broken tests rather than one bad config.
            #
            # The 68000 build itself was never the problem: it passes on the
            # A1200 arm.  A600 is a real 68000 machine and needs a 68000 ROM,
            # AMINETXDUO_KICKSTART_A600 (the 40.63 A500/A600 image); the default
            # AMINETXDUO_KICKSTART is an A1200 40.68 and will not boot one.
            cpuopt="-m A600";  tag="68000"; budget=4
        else
            cpuopt="";         tag="68020"; budget=2
        fi

        printf '\n\033[1m-- emulator: %s, %s\033[0m\n' "$tag" "$dir"

        for entry in "${EMULATOR_TESTS[@]}"; do
            exe="${entry%%:*}"
            timeout="${entry##*:}"
            # A 68000 is roughly a quarter of the 68020 here, so the same work
            # needs a longer rope before a timeout means anything.
            timeout=$(( timeout * budget ))
            printf '\n-- %s (%s, %s)\n' "$exe" "$tag" "$dir"
            if [ ! -f "$BUILD/$dir/$exe" ]; then
                fail "emulator/$dir/$tag: $exe was not built"
                continue
            fi
            local log
            log="$BUILD/emu-$dir-$tag-$(basename "$exe").log"
            if AMINETXDUO_RUN_TAG="ci-$dir-$tag" "$EMU_RUNNER" $cpuopt \
                   -t "$timeout" "$BUILD/$dir/$exe" > "$log" 2>&1; then
                note "PASS  $(grep -E '[0-9]+ checks' "$log" | tail -1)"
            else
                tail -25 "$log"
                fail "emulator/$dir/$tag: $exe"
            fi
        done
    done

    # THE ACCELERATOR ARM, and the only place in this script where the CPU is
    # the variable under test rather than a property of the machine.
    #
    # Every delay in src/netdev used to be a loop counted in bus reads, sized
    # for a 14 MHz 68020, and a count of reads is a measure of the CPU rather
    # than of time.  The two arms above cannot see that: both are the speed the
    # counts were chosen for, so the old shape and the new one agree there.
    # This runs the wait at 68020 AND at 68060 and holds it to a clock that is
    # not the driver's own, which is what makes the difference visible.
    #
    # It needs no card, no bridge and no peer -- the guest program compiles
    # netdev_clock.c in and times it directly -- so it belongs in this tier
    # rather than in `bridged`, and it runs on any machine that can run the two
    # arms above at all.
    printf '\n\033[1m-- emulator: the netdev delay at 68020 and 68060\033[0m\n'
    if [ ! -f "$BUILD/default/tests/netdev/netdelay_test" ]; then
        fail "emulator: netdelay_test was not built"
    elif tests/netdev/run-netdelay.sh -b "$BUILD/default" \
             > "$BUILD/netdelay.log" 2>&1; then
        note "netdelay: $(sed -n 's/^  300 ms from the clock alone: /300 ms measured as /p' \
              "$BUILD/netdelay.log" | tr '\n' ' ')"
    else
        tail -30 "$BUILD/netdelay.log"
        fail "a netdev delay does not take the time it asks for"
    fi

    stage_geiger
}

# ------------------------------------------------------------ release e2e ----
#
# The one stage that tests the SHIPPED ARCHIVE rather than a build tree.  It
# runs the complete installer scenario matrix: all user levels, DHCP/static,
# every shipped profile, system and self-contained reinstalls, coexistence
# with a foreign stack, and browser services from a second machine.  A defect
# in what dist/make-dist.sh packs is invisible everywhere else in this script.
#
# NOT in the default set, and not in `emulator` either.  It needs a licensed
# Workbench 3.1 floppy set, Commodore's Installer, LhA from the asset store
# and a SECOND MACHINE that can reach the guest -- the host running amiberry
# cannot, see install/test/run-workbench.sh.  Naming it runs it.
#
# The ingredient list is not repeated here.  run-workbench.sh already owns it
# and classifies missing ingredients and an unreachable peer per scenario.
# AMINETXDUO_REQUIRE_ALL_SCENARIOS turns either kind of skip into a failed
# release gate: every common installation must reach a verdict.
stage_e2e() {
    hr "release end-to-end (tier 2, needs a licensed Workbench and a peer)"

    local archive="${AMINETXDUO_E2E_ARCHIVE:-}"
    local rc=0

    if [ -z "$archive" ]; then
        local version
        version=$("$ROOT/tools/version.sh" --product)
        archive="$ROOT/build/dist/AmiNetXDuo-$version.lha"
    fi
    if [ ! -f "$archive" ]; then
        fail "no release archive at $archive; run dist/make-dist.sh first," \
             "or set AMINETXDUO_E2E_ARCHIVE"
        return 1
    fi
    note "archive: $archive"

    AMINETXDUO_REQUIRE_ALL_SCENARIOS=1 \
        "$ROOT/install/test/run-all.sh" -a "$archive" || rc=$?

    case "$rc" in
        0) note "PASS  every common install, reinstall and profile scenario" ;;
        77) fail "release e2e: no installer scenario reached a verdict" ;;
        *) fail "release e2e: exit $rc" ;;
    esac
    return "$rc"
}

# ------------------------------------------------------ release e2e, cards ----
#
# THE SAME GATE, ON EVERY CARD.  stage_e2e above boots the A2065 and nothing
# else, and did so silently: run-workbench.sh staged the driver by name and
# wrote two literal a2065 lines into the emulator config, so every release this
# project has cut was gated on one network card.
#
# Its own stage rather than a loop inside stage_e2e, because the two prove
# different things and need different ingredients.  `e2e` needs a peer and
# drives the machine from outside it; this one needs the vendor drivers in the
# asset store and asks a narrower question of nine machines: does the archive
# install, does the power cycle bring the network up on THIS card.
stage_e2ecards() {
    hr "release end-to-end on every card (tier 2, needs a licensed Workbench)"

    local archive="${AMINETXDUO_E2E_ARCHIVE:-}"
    local rc=0

    if [ -z "$archive" ]; then
        local version
        version=$("$ROOT/tools/version.sh" --product)
        archive="$ROOT/build/dist/AmiNetXDuo-$version.lha"
    fi
    if [ ! -f "$archive" ]; then
        fail "no release archive at $archive; run dist/make-dist.sh first," \
             "or set AMINETXDUO_E2E_ARCHIVE"
        return 1
    fi
    note "archive: $archive"

    "$ROOT/install/test/run-workbench-cards.sh" -a "$archive" || rc=$?

    case "$rc" in
        0) note "PASS  the shipped archive installs and boots on every card" ;;
        2) fail "release e2e cards: no card could run on this machine" ;;
        *) fail "release e2e cards: exit $rc" ;;
    esac
    return "$rc"
}

# ----------------------------------------------------------------- cards ----
#
# EVERY network card, one boot each, and each one asserted the same way: the
# interface comes online and bytes move in both directions, counted by a
# machine that is not this one.
#
# NOT in the default set, and not in `emulator` either, for the same two
# reasons `e2e` is not: it needs a BRIDGE, which means a host NIC and
# CAP_NET_RAW on the emulator binary, and it needs a THIRD MACHINE, because a
# frame the emulator's host sends to its own bridged guest never comes back to
# that NIC's pcap.  Naming it runs it.
#
# It is also the longest thing in this file -- nine guests, boot to verdict --
# so it belongs to the nightly and not to a push.
#
# Until this existed, ONE card was ever booted by CI, the a2065 in
# install/test/run-workbench.sh, and the other eight were hand-run in a
# throwaway tree.  x-surf-100 reached a user broken.
stage_cards() {
    hr "network cards (tier 2, needs a bridge and a peer)"

    local rc=0

    if [ -z "${AMINETXDUO_CARDSWEEP_PEER:-}" ]; then
        skip "card sweep: AMINETXDUO_CARDSWEEP_PEER is not set, so there is no" \
             "machine off this box to count the bytes.  Every card is unproven" \
             "on this runner."
        return "$NOTHING"
    fi

    "$ROOT/tests/tools/run-cardsweep.sh" -b "$BUILD/default" || rc=$?

    # Two red codes, because there are two claims: 1 is the CARD -- online, and
    # bytes both ways agreeing with a machine off this box -- and 4 is a card
    # that carried the bytes and failed an assertion around them.  4 used to be
    # inside 3, and 3 is a skip, so xsurf100z3 failed for weeks reported as a
    # skipped tier and only went red because ne2000_pcmcia failed beside it.
    #
    # 3 now means nothing failed: a rig that refused an arm, a driver that is
    # not in the store.  Neither is a verdict on a card.
    case "$rc" in
        0) note "PASS  every card came online and carried bytes both ways" ;;
        1) fail "card sweep: a card did not carry traffic -- the table above" \
                "names it and says which direction failed" ;;
        2) fail "card sweep: the rig refused it before any card was measured" ;;
        3) skip "card sweep: every card that was measured passed, and a card" \
                "was not measured -- the table above says which and why" ;;
        4) fail "card sweep: a card carried bytes both ways and an assertion" \
                "in its arm failed -- the table above names it" ;;
        *) fail "card sweep: exit $rc" ;;
    esac
    return "$rc"
}

# --------------------------------------------------------------- capture ----
#
# NetCapture, on every card, reading traffic a DIFFERENT command made, with
# the file read by tcpdump on another machine.
#
# NOT in the default set and not in `emulator`, for the reason `cards` is not:
# it needs a BRIDGE.  Under SLIRP there is no segment, so an unfiltered
# capture sees only the guest's own NAT'd traffic and the filtered/unfiltered
# comparison that proves the filter works is vacuous.  Naming it runs it.
#
# The peer is optional and the run says which it used.  Without one the files
# are read by the tcpdump on this host, which is a weaker claim -- the machine
# that wrote the file is also the one saying it is readable.
stage_capture() {
    hr "NetCapture (tier 2, needs a bridge)"

    local rc=0
    local peer="${AMINETXDUO_NETCAPTURE_PEER:-${AMINETXDUO_PEER:-}}"
    local args=(-b "$BUILD/default" -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}")

    [ -z "$peer" ] || args+=(-P "$peer")
    [ -z "${AMINETXDUO_NETCAPTURE_ADDRESS:-}" ] ||
        args+=(-A "$AMINETXDUO_NETCAPTURE_ADDRESS")

    [ -n "$peer" ] ||
        skip "capture: neither AMINETXDUO_NETCAPTURE_PEER nor AMINETXDUO_PEER" \
             "is set, so the pcap files are read by the machine that wrote" \
             "them.  That they open on another machine is unproven here."

    "$ROOT/tests/tools/run-netcapture.sh" "${args[@]}" || rc=$?

    case "$rc" in
        0) note "PASS  every card captured another program's traffic, the" \
                "filter held, the count limit stopped it, and tcpdump read" \
                "every file" ;;
        1) fail "capture: an assertion failed -- the card_ line above names" \
                "the card and the card_*_why line says which" ;;
        2) fail "capture: the rig refused it before any card was booted" ;;
        3) skip "capture: a card produced no file to read -- the card_ line" \
                "above says which, and a driver that is not on this machine" \
                "is one of the reasons" ;;
        *) fail "capture: exit $rc" ;;
    esac
    return "$rc"
}

# ------------------------------------------------------------- wirequiet ----
#
# What the machine EMITS.  Every other stage in this file reads the guest's
# own transcript, and a guest shouting at a router says nothing about it in
# its transcript: a DHCPv6 client that rebound its lease every 120 ms for
# 305 s straight passed all of them, and was found by a person running tcpdump
# by hand.
#
# NOT in the default set, for the reason `capture` is not: it needs a BRIDGE.
# SLIRP has no segment, no DHCPv6 server and nothing for an idle machine to be
# noisy at, so the whole measurement would be of an empty NAT.
stage_wirequiet() {
    hr "the wire, when the machine is idle (tier 2, needs a bridge)"

    local rc=0

    "$ROOT/tests/tools/run-wirequiet.sh" -b "$BUILD/default" \
        -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" || rc=$?

    case "$rc" in
        0) note "PASS  every card went quiet after bring-up and was still" \
                "answering when the window closed" ;;
        1) fail "wirequiet: a card kept talking with nothing asked of it --" \
                "the card_ line above has the count and the breakdown" ;;
        2) fail "wirequiet: the rig refused it before any card was booted" ;;
        3) fail "wirequiet: a card produced no capture or no transcript, so" \
                "the window is not a measurement of anything" ;;
        *) fail "wirequiet: exit $rc" ;;
    esac
    return "$rc"
}

# ---------------------------------------------------------- reachability ----
#
# The machine is inside a certificate chain for a minute and a half.  Is it
# still on the network while it is?  It was not: the peer's neighbour entry
# went FAILED and stayed there about 44 s, and everything that wanted to reach
# the guest got EHOSTUNREACH.  What fixes it is the stride of a yield hook,
# which is a number somebody will change.
#
# Needs a SECOND MACHINE.  Amiberry injects with pcap and injected frames
# never enter this host's own receive path, so a probe from here would report
# the guest unreachable with the fix in or out.
stage_reachability() {
    hr "reachable during a TLS handshake (tier 2, needs a bridge and a peer)"

    local rc=0
    local peer="${AMINETXDUO_REACH_PEER:-${AMINETXDUO_PEER:-}}"

    if [ -z "$peer" ]; then
        skip "reachability: neither AMINETXDUO_REACH_PEER nor AMINETXDUO_PEER" \
             "is set, so there is no machine that can see the guest answer." \
             "Whether a handshake takes it off the network is untested here."
        return "$NOTHING"
    fi

    "$ROOT/tests/tls/run-reachability.sh" -b "$BUILD/default" -P "$peer" \
        -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" || rc=$?

    case "$rc" in
        0) note "PASS  the machine answered throughout the handshake and the" \
                "peer's neighbour entry never failed" ;;
        1) fail "reachability: the machine stopped answering while it was" \
                "doing crypto -- max_gap_s above is how long for" ;;
        2) fail "reachability: the rig refused it, or the guest was already" \
                "unreachable before the handshake started" ;;
        3) fail "reachability: the run produced no handshake to measure" ;;
        *) fail "reachability: exit $rc" ;;
    esac
    return "$rc"
}

# -------------------------------------------------------------- fetchtls ----
#
# THE SHIPPED `fetch` COMMAND OVER HTTPS, against a server this lab owns.
#
# tests/tls/run-fetch.sh is the only thing that ever ran fetch's TLS path and
# it is `manual`, because four of its nine commands are third-party endpoints
# and a red there can be somebody else's outage.  That is how 2ec3fab4 shipped
# a client answering "bsdsocket.library was built without TLS support" on
# every https: URL.
#
# Here `TlsLoop SERVER ... HTTP` and `fetch` are two Shell processes in one
# guest over 127.0.0.1, with a certificate minted for the run.  Nothing but our
# own code is in the path, so a red is a defect.  Distinct from tlsloop above:
# that one is the library against itself, this one is the command users run.
stage_fetchtls() {
    hr "the fetch command over HTTPS, lab server (tier 2, needs a ROM)"

    local rc=0

    "$ROOT/tests/tls/run-fetchtls.sh" -b "$BUILD/default" \
        -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" || rc=$?

    case "$rc" in
        0) note "PASS  fetch completed a TLS 1.3 handshake, verified the" \
                "chain and wrote the body it was sent" ;;
        1) fail "fetchtls: fetch did not complete the transfer -- the" \
                "fetchtls_* lines above name which half and which check" ;;
        2) fail "fetchtls: the rig or the PKI refused it before any guest" \
                "booted" ;;
        *) fail "fetchtls: exit $rc" ;;
    esac
    return "$rc"
}

# --------------------------------------------------------------- tlsloop ----
#
# tls.library shaking hands with itself: a server process and a client process
# in ONE guest, over 127.0.0.1, both ends the shipped library.
#
# It is here because the server half had never been run.  When it first was,
# two things came out of it in a minute and a half: every TLSOpen() in the
# tree was answering TLS_ERR_NOSTACK because nothing created
# _nx_secure_tls_protection, and a 1.3 server with an RSA key cannot sign
# CertificateVerify.  No peer, no bridge traffic, no internet -- the bytes
# never leave the guest, so this is a gate and not a weather report.
stage_tlsloop() {
    hr "tls.library server against tls.library client (tier 2, needs a ROM)"

    local rc=0

    "$ROOT/tests/tls/run-tlsloop.sh" -b "$BUILD/default" \
        -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" || rc=$?

    case "$rc" in
        0) note "PASS  both rounds completed and moved bytes: the EC round at" \
                "TLS 1.3 and the RSA round at 1.2" ;;
        1) fail "tlsloop: a round did not complete -- the tlsloop_*_ lines" \
                "above name which half and which check" ;;
        2) fail "tlsloop: the rig or the PKI refused it before any guest" \
                "booted" ;;
        *) fail "tlsloop: exit $rc" ;;
    esac
    return "$rc"
}

# ---------------------------------------------------------------- cards6 ----
#
# EVERY network card again, and off-LAN IPv6 this time: a global address off
# the wire, and an answer from a host past the default router.
#
# `cards` cannot see this and neither could anything else.  It is IPv4 and one
# segment; the tests/ipv6 runners are WinUAE or SLIRP, and SLIRP answers a
# router solicitation itself.  x-surf.device and x-surf-100.device refused
# every S2_ADDMULTICASTADDRESS, so the router's neighbour solicitation for the
# guest was dropped by the card and every off-link answer died one hop away --
# three shipping cards with no off-LAN IPv6 for as long as they were
# supported, and no harness that could go red for it.
#
# Needs a bridge and a LAN with IPv6 on it, and no peer at all: nothing has to
# call into the guest.  Nightly, like `cards`: nine guests, boot to verdict.
stage_cards6() {
    hr "network cards, off-LAN IPv6 (tier 2, needs a bridge with IPv6)"

    local rc=0

    "$ROOT/tests/tools/run-cardsweep6.sh" -b "$BUILD/default" || rc=$?

    # 2 is the lab, not the cards: no IPv6 default route, no global address,
    # a target that is on-link here, an uplink that is down.  The delegation
    # on this LAN has gone away for an afternoon before, and nine red cards
    # would be the wrong reading of it.
    case "$rc" in
        0) note "PASS  every card formed a global address and reached past the router" ;;
        1) fail "off-LAN IPv6: a card cannot reach past the router -- the table" \
                "above names it and says how far it got" ;;
        2) skip "off-LAN IPv6: the lab could not run it, and no card was" \
                "measured -- the error line above says what was missing" ;;
        3) skip "off-LAN IPv6: nothing failed, and a card was not measured --" \
                "no driver in the store, or an interface that never came" \
                "online, which is the card sweep's gate and not this one" ;;
        *) fail "off-LAN IPv6: exit $rc" ;;
    esac
    return "$rc"
}

# --------------------------------------------------------------- bridged ----
#
# ---------------------------------------------------------------- matrix ----
#
# THE MACHINE THE USER HAS, RATHER THAN THE MACHINE THIS TREE WAS WRITTEN ON.
#
# SLIRP IS ENOUGH, which is why this is not in `cards` or `bridged`: every arm
# asks whether the machine came up and moved a packet, and SLIRP's gateway
# answers ICMP.  So this needs a ROM and a driver and nothing else.
stage_matrix() {
    hr "machine matrix (tier 2, needs a ROM; SLIRP is enough)"

    local rc=0 bad=0

    if [ -z "${AMINETXDUO_KICKSTART:-}" ]; then
        lab_skip "machine matrix: no AMINETXDUO_KICKSTART, so no arm can boot." \
             "CPU speed, interface count, refusal wording and memory size are" \
             "all unproven on this runner." || return 1
        return "$NOTHING"
    fi

    # A missing build makes every harness below answer 2, and a stage of
    # skips returns green having tested nothing.  The variable is
    # AMINETXDUO_CI_BUILD, not AMINETXDUO_BUILD, and getting it wrong is how
    # seven arms were skipped under a green result.
    if [ ! -f "$ROOT/$BUILD/default/tests/netstack/netstack_test" ]; then
        fail "machine matrix: nothing is built at $BUILD/default -- run the" \
             "cross stage first, or set AMINETXDUO_CI_BUILD (not" \
             "AMINETXDUO_BUILD) to the tree you built.  Every arm below would" \
             "report 'the rig refused it' and this stage would return green."
        return 1
    fi

    # The strings half of the refusal arm needs no emulator at all, so it runs
    # first and its verdict survives a rig that cannot boot anything.
    # Exit 2 is "nothing built to check" and exit 1 is "a command does it".
    # An `if` made those one branch, and a matrix stage run without the cross
    # stage having built build/ci/default reported the skip as a FAIL -- an
    # assertion counted red that had never been made.  Same defect, same shape,
    # in tests/tools/run-bringupfail.sh.
    rc=0
    "$ROOT/tests/tools/check-no-log-advice.sh" "$BUILD/default" || rc=$?
    case "$rc" in
        0) note "PASS  no shipped command sends the user to a log" ;;
        2) skip "log advice: nothing built at $BUILD/default to run strings\
 over -- run the cross stage first" ;;
        *) fail "a shipped command tells the user to read a debug log that a\
 shipping build does not produce (tests/tools/check-no-log-advice.sh)"
           bad=$((bad + 1)) ;;
    esac

    rc=0
    "$ROOT/tests/tools/run-cpuspeed.sh" -b "$BUILD/default" || rc=$?
    case "$rc" in
        0) note "PASS  every CPU arm came up and carried a packet" ;;
        2) skip "cpuspeed: the rig refused it before any arm booted" ;;
        *) fail "cpuspeed: an interface did not reach the network on a CPU\
 this tree does not normally run -- the table names which"
           bad=$((bad + 1)) ;;
    esac

    # BESIDE cpuspeed, and it asks a different question of the same machines.
    # cpuspeed asks whether the bring-up survives a faster CPU; this asks HOW
    # MUCH faster the emulator can actually make it, in the unit the delay code
    # is written in -- spins of a bare loop per raster line.  The answer is the
    # ceiling, and the ceiling is what says which claims about an accelerated
    # Amiga a run here can carry and which stay in the host tier.
    rc=0
    "$ROOT/tests/tools/run-gayleratio.sh" -b "$BUILD/default" || rc=$?
    case "$rc" in
        0) note "PASS  $(sed -n 's/^gayleratio_ceiling=/spins per line, ceiling /p' \
                 "$ROOT/build/gayleratio-results.txt" 2>/dev/null | head -1)\
the PCMCIA card claimed at every rate and the measurement rose with it" ;;
        2) skip "gayleratio: the rig refused it before any arm booted" ;;
        *) fail "gayleratio: either the card stopped claiming as the CPU rate\
 rose, which is the defect src/netdev/netdev_clock.c exists to prevent, or the\
 measurement stopped tracking the rate -- the table says which"
           bad=$((bad + 1)) ;;
    esac

    rc=0
    "$ROOT/tests/tools/run-bigmem.sh" -b "$BUILD/default" || rc=$?
    case "$rc" in
        0) note "PASS  bring-up works and the pool clamp holds at every size" ;;
        2) skip "bigmem: the rig refused it before any arm booted" ;;
        *) fail "bigmem: bring-up or the packet-pool sizing does not survive a\
 machine with 32 MB or more in it"
           bad=$((bad + 1)) ;;
    esac

    # ONE QUESTION FOR THE ROM, on every Kickstart the lab has.  The netdev
    # bottom half is a software interrupt that may Cause() itself from inside
    # its handler, and the driver assumes exec queues that and runs it again.
    # No card and no network: exec and dos only, so it belongs beside the
    # machine arms and not in `bridged`.  The two 2.x ROMs are the same ones
    # run-kick2x.sh boots; a missing required ROM is exit 2 with the file
    # named in the harness's own table.
    rc=0
    "$ROOT/tests/tools/run-selfcause.sh" -b "$BUILD/default" || rc=$?
    case "$rc" in
        0) note "PASS  a self-Cause()d software interrupt runs twice and a\
 pending one is queued once, on V37 and V40 exec alike" ;;
        2) skip "selfcause: a required Kickstart is not on this machine, or\
 the rig refused it -- build/selfcause-results.txt names the file" ;;
        *) fail "selfcause: on some Kickstart a software interrupt that\
 Cause()s itself does NOT run again, or a pending one ran twice -- the table\
 above says which ROM, and netdev_soft's design rests on the answer"
           bad=$((bad + 1)) ;;
    esac

    # THE TWO THAT ARE EXPECTED RED.  Reported by name and counted as
    # failures, because a known defect that stops being counted stops being
    # fixed -- and this is a stage a person names deliberately, so it cannot
    # turn anyone's push red by surprise.
    rc=0
    "$ROOT/tests/tools/run-multidef.sh" -b "$BUILD/default" || rc=$?
    case "$rc" in
        0) note "PASS  every definition is visible and every refusal names a\
 reason" ;;
        2) skip "multidef: the rig refused it before any round booted" ;;
        *) fail "multidef: an interface file in DEVS:NetInterfaces/ is\
 DROPPED SILENTLY, or a definition that cannot attach is not refused with a\
 reason -- and an AMI_WARN is not a reason, it compiles out of every shipping\
 build"
           bad=$((bad + 1)) ;;
    esac

    rc=0
    "$ROOT/tests/tools/run-bringupfail.sh" -b "$BUILD/default" || rc=$?
    case "$rc" in
        0) note "PASS  every refusal names its operation and its code" ;;
        2) skip "bringupfail: the rig refused it before it could boot" ;;
        *) fail "bringupfail: a refusal does not name the failing operation\
 and its code, or sends the user to a log a shipping build cannot write"
           bad=$((bad + 1)) ;;
    esac

    rc=0
    "$ROOT/tests/tools/run-ifslots.sh" -b "$BUILD/default" || rc=$?
    case "$rc" in
        0) note "PASS  the interface a user names is the one that gets a slot,\
 and it answers to its own name" ;;
        2) skip "ifslots: the rig refused it before either round booted" ;;
        *) fail "ifslots: an interface a user NAMED could not be brought up,\
 or a live interface was reported under another interface's name -- the claim\
 table above says which"
           bad=$((bad + 1)) ;;
    esac

    rc=0
    "$ROOT/tests/tools/run-ifsurvive.sh" -b "$BUILD/default" || rc=$?
    case "$rc" in
        0) note "PASS  removing one interface leaves its sibling on the same\
 unit with a wire, a gateway and a resolver" ;;
        2) skip "ifsurvive: the rig refused it -- no transcript, or no ICMP\
 peer (verdict=SKIP reason=no_icmp_peer above)" ;;
        *) fail "ifsurvive: removing one interface took the wire, the\
 machine's GATEWAY or the resolver out from under another interface on the\
 SAME device unit -- the check list above says which, and the surviving\
 interface's resolution time is on it"
           bad=$((bad + 1)) ;;
    esac

    rc=0
    "$ROOT/tests/tools/run-checkconfig.sh" -b "$BUILD/default" || rc=$?
    case "$rc" in
        0) note "PASS  every wrong file in the drawer is named, and the right\
 one is left alone" ;;
        2) skip "checkconfig: the rig refused it before the guest booted" ;;
        *) fail "checkconfig: a configuration that is wrong in a way only the\
 machine can see was not reported, or a correct file was -- the assertion\
 list above says which"
           bad=$((bad + 1)) ;;
    esac

    # HERE, and not in `cards` or `bridged`, because it needs neither a card
    # nor a link: the whole exchange is on the guest's own loopback, so a ROM
    # is the entire ingredient list, which is exactly what this stage asks for.
    rc=0
    "$ROOT/tests/tools/run-bootconsole.sh" -b "$BUILD/default" || rc=$?
    case "$rc" in
        0) note "PASS  httpd -C comes up and serves where S:User-Startup runs\
 it, with no Workbench and no screen" ;;
        2) skip "bootconsole: the rig refused it before the guest booted" ;;
        *) fail "bootconsole: httpd -C does not survive a boot with no screen\
 open -- either it refused to start at all, or it started and did not serve,\
 or it stopped naming the screen once there was one"
           bad=$((bad + 1)) ;;
    esac

    # THE SMALLEST MACHINE IN THE TREE, and the only arm anywhere that boots
    # Kickstart 2.04: a 512 KB A2000 on a 68000, where AddNetInterface runs out
    # of memory partway through bring-up.  What it asserts is the WORDING --
    # that the refusal blames the allocation and not the cable -- so it needs
    # no link and no peer, only a second ROM.  It is skipped rather than
    # failed where that ROM is not configured, because a 3.1 image does not
    # boot an A2000 and a mismatch is a black screen, not a test result.
    rc=0
    if [ -z "${AMINETXDUO_KICKSTART_A2000:-}" ]; then
        lab_skip "oommsg: AMINETXDUO_KICKSTART_A2000 is not set, so nothing here\
 boots Kickstart 2.04 and what a 512 KB machine is told when bring-up runs out\
 of memory is unproven" || bad=$((bad + 1))
    else
        "$ROOT/tests/tools/run-oommsg.sh" -b "$BUILD/default" || rc=$?
        case "$rc" in
            0) note "PASS  the out-of-memory refusal names memory" ;;
            2) skip "oommsg: the rig refused it before the guest booted" ;;
            *) fail "oommsg: a machine that ran out of memory during bring-up\
 is told something else -- the assertion list above says what it printed"
               bad=$((bad + 1)) ;;
        esac
    fi

    return "$bad"
}

# The two harnesses that are ordinary pass/fail regression tests and happen to
# need a real link.  Both existed, both were green, and neither was invoked by
# anything: run-netshutdown.sh is the regression test for a defect a user
# reported (programs holding bsdsocket.library were never told the network had
# gone), and run-tcphandler.sh is the only thing that runs Commodore's own
# Type and Copy over a socket.
#
# NOT in `emulator`: that stage boots a bare drive with no network device at
# all.  These need the a2065 and a NIC to bridge onto, which is the same
# requirement `cards` has minus the peer -- run-netshutdown.sh starts its own
# services and shuts them down, so nothing has to call in.  run-tcphandler.sh
# does need a peer, and says so per harness rather than taking the stage down.
stage_bridged() {
    hr "bridged harnesses (tier 2, needs a real link)"

    local rc=0 bad=0

    # ---- the guest programs that drive the SHIPPED LIBRARY ------------------
    #
    # THEY ARE HERE AND NOT IN THE EMULATOR TIER because that tier runs on
    # SLIRP, and a stack result taken over SLIRP is the emulator's own TCP/IP
    # rather than a SANA-II driver and our data path.  None of these needs a
    # peer and none puts a workload on the link.
    #
    # The table is `name | path | extra args | what it proves`.  A harness that
    # takes -B is given it; run-udpdrill.sh is not, because its interface is a
    # tap device it makes itself and it asks amiberry-run.sh for `-B none`.
    local entry hname hpath hargs hwhy rest
    for entry in \
"udpdrill|tests/udpdrill/run-udpdrill.sh| |the UDP receive path, the bind-address filter, and the largest datagram a route takes (111 checks, floor 111)" \
"leak|tests/leak/run-leak.sh|-B @|the refused-connect leak, seven arms of thirty-two socket lifecycles" \
"concurrent|tests/concurrent/run-concurrent.sh|-B @|eight applications, each with its own library open (25 checks)" \
"stack|tests/stack/run-stack.sh|-B @|the API called from the stack a Shell command has, which on a machine with no MMU is a silent overwrite (16 checks, floor 12)" \
"libraries|tests/libraries/run-libraries.sh|-B @|the shared-library load: open, close, expunge, reopen (30 checks, floor 24)" \
"toolsay|tests/tools/run-toolsay.sh|-B @|the branches where a shipped command reached a return and printed no sentence at all" \
"netstack|tests/netstack/run-amiberry.sh|-B @|netstack bring-up (14 checks, floor 12)" \
"ifquery|tests/tools/run-ifquery.sh|-B @|the Roadshow interface and statistics APIs, which have no other home: QueryInterfaceTagList over its whole tag surface, the statistics counters, and the address-allocation message against the DHCP server on the wire" \
"ahost|tests/tools/run-ahost.sh|-B @|c-ares adig and ahost from Aminet, the highest-value third-party clients in docs/aminet-survey for marginal API coverage: ObtainSocket, Dup2Socket, SocketBaseTagList and ProcessIsServer have 173, 83, 429 and 12 callers out there and had none here, and adig +tcp asks a name server over TCP, which no command of ours does" \
"binkd|tests/tools/run-binkd.sh|-B @|binkd 1.1a-115 from Aminet against the identical version on the peer: an authenticated BinkP session in both directions with a file on the wire, checked where the guest cannot fake it. Brings inet_addr, Inet_NtoA, getservbyname and getpeername, which real software calls and nothing else here does" \
"ftpd|tests/tools/run-ftpd.sh|-B @|AmiTCP 4.0 inetd handing an accepted socket to DayDream's ftpd, which is the only thing here that exercises ObtainSocket, ReleaseSocket and Dup2Socket -- 275 Aminet callers between them. The FTP banner is the assertion: it cannot arrive unless the handoff completed. The login is RED and says so every run" \
    ; do
        hname="${entry%%|*}";  rest="${entry#*|}"
        hpath="${rest%%|*}";   rest="${rest#*|}"
        hargs="${rest%%|*}"
        hwhy="${entry##*|}"

        printf '\n-- %s\n' "$hwhy"
        rc=0
        # shellcheck disable=SC2086
        AMINETXDUO_RUN_TAG="ci-$hname" "$ROOT/$hpath" -b "$BUILD/default" \
            ${hargs//@/${AMINETXDUO_AMIBERRY_BACKEND:-ens18}} || rc=$?
        case "$rc" in
            0)  note "PASS  $hname" ;;
            2)  fail "$hname: an ingredient is missing on this machine" ; bad=1 ;;
            77) skip "$hname: the guest skipped its own body -- read the" \
                     "reason= line above" ;;
            *)  fail "$hname: the transcript above is the whole run (rc $rc)" ; bad=1 ;;
        esac
    done

    # The AmiTCP ARexx host, which needs Commodore's ARexx and nothing else.
    # Separate from the table above because of that ingredient: AMITCP is not a
    # flag, it is a port 31 of the 2,149 comm/ archives surveyed send commands
    # to, and the defect it exists for turned a clean "host environment not
    # found" into a hang inside RexxSysLib's wait.  Only the real interpreter
    # can say whether that is fixed, so nothing of ours is substituted for it
    # and a runner without it reports that it did not test this.
    printf '\n-- the AmiTCP ARexx host, driven by RexxMast and RX themselves\n'
    if [ -z "${AMINETXDUO_AMIGA_REXX:-}" ] &&
       [ ! -f "$ROOT/build/rexxbin/RX" ] && [ ! -f "$HOME/amiga-rexx/RX" ]; then
        skip "arexx: no AmigaOS ARexx on this machine.  Point" \
             "AMINETXDUO_AMIGA_REXX at a directory holding RexxMast, RX," \
             "WaitForPort, rexxsyslib.library and the mathieeedoub* pair," \
             "or put them in ~/amiga-rexx.  The ARexx host is unproven here."
    else
        rc=0
        AMINETXDUO_RUN_TAG=ci-arexx "$ROOT/tests/tools/run-arexx.sh" \
            -b "$BUILD/default" || rc=$?
        case "$rc" in
            0) note "PASS  known and unknown commands both answer, the live" \
                    "snapshots come back, and nothing hangs" ;;
            2) fail "arexx: an ingredient is missing on this machine" ; bad=1 ;;
            *) fail "arexx: the transcript above is the whole run" ; bad=1 ;;
        esac
    fi

    # KICKSTART 2.x, WHICH NOTHING ELSE HERE BOOTS WITH A WORKING LINK.
    # run-oommsg.sh boots 2.04 to prove a sentence on a 512 KB machine and the
    # stack never starts there, so anxnet.device's romtag has only ever been
    # initialised by a V40 exec and card.resource has only ever been V40.
    # Skipped by name where the two ROMs are not configured: a 3.1 image does
    # not boot what these arms boot, and a mismatch is a black screen rather
    # than a test result.
    printf '\n-- the bring-up on Kickstart 2.04 and 2.05\n'
    rc=0
    if [ -z "${AMINETXDUO_KICKSTART_A2000:-}${AMINETXDUO_KICKSTART_V204:-}" ]; then
        lab_skip "kick2x: no Kickstart 2.04 configured, so the romtag under a V37\
 exec and card.resource V37 stay unproven" || bad=1
    else
        AMINETXDUO_RUN_TAG=ci-kick2x "$ROOT/tests/tools/run-kick2x.sh" \
            -b "$BUILD/default" \
            -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" || rc=$?
        case "$rc" in
            0) note "PASS  the romtag and the PCMCIA claim both work under a" \
                    "V37 ROM, and each 2.x arm matches its 3.1 pair" ;;
            2) skip "kick2x: the rig refused it before any arm booted" ;;
            *) fail "kick2x: an arm that comes up on 3.1 does not come up on\
 Kickstart 2.x -- the table above says which, and its 3.1 pair is what makes\
 that a ROM finding"
               bad=1 ;;
        esac
    fi

    printf '\n-- NetShutdown, and the programs using the network\n'
    rc=0
    "$ROOT/tests/tools/run-netshutdown.sh" -b "$BUILD/default" || rc=$?
    case "$rc" in
        0) note "PASS  both arms: the cooperative one let go, the deaf one" \
                "was reported and left alone" ;;
        2) fail "netshutdown: an ingredient is missing on this machine" ; bad=1 ;;
        *) fail "netshutdown: the transcript above is the whole run" ; bad=1 ;;
    esac

    # Beside the shutdown, because the state it reads is the one the shutdown
    # leaves behind.  The library's event ring is inside bsdsocket.library and
    # the sentences are inside ShowNetStatus, so a machine is the only place
    # the two halves meet: no host test and no build check can see them
    # together, and a code added to one and not the other builds clean.
    printf '\n-- the event ring, and the command that turns it into sentences\n'
    rc=0
    "$ROOT/tests/tools/run-events.sh" -b "$BUILD/default" || rc=$?
    case "$rc" in
        0) note "PASS  the bring-up came back as sentences, the shutdown" \
                "unloaded the library and the read said so without" \
                "restarting the stack" ;;
        2) fail "events: an ingredient is missing on this machine" ; bad=1 ;;
        *) fail "events: the transcript above is the whole run" ; bad=1 ;;
    esac

    # Here rather than in the emulator tier because it is bridged only and
    # that tier runs on SLIRP.  It needs no peer and puts no traffic on the
    # link: the bridge is there because a result taken over slirp says nothing
    # about the stack, and every assertion is on what the guest printed.
    printf '\n-- ConfigureNetInterface on an interface that has only IPv6\n'
    rc=0
    "$ROOT/tests/tools/run-ifconfigure6.sh" -b "$BUILD/default" \
        -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" || rc=$?
    case "$rc" in
        0) note "PASS  it came up on IPv6 alone, GATEWAY6 changed the route" \
                "and replaced rather than accumulated, and ADDRESS6 and" \
                "CONFIGURE6 were refused by name having changed nothing" ;;
        2) fail "ifconfigure6: an ingredient is missing, or the guest ran" \
                "fewer commands than the list has" ; bad=1 ;;
        *) fail "ifconfigure6: the transcript above is the whole run" ; bad=1 ;;
    esac

    # The peer that carries tc and tcpdump with capabilities, which is the
    # same one tests/perf/run-lossgate.sh needs and not AMINETXDUO_PEER: this
    # drill loses the guest's first ARP on purpose and cannot do it from here.
    printf '\n-- one lost ARP must not fail a TCP arm\n'
    if [ -z "${AMINETXDUO_FITZ_PEER:-}" ]; then
        skip "arpretry: AMINETXDUO_FITZ_PEER is not set, so there is no peer" \
             "that can drop the guest's first ARP.  A lost ARP is untested" \
             "on this runner."
    else
        rc=0
        "$ROOT/tests/tools/run-arpretry.sh" -b "$BUILD/default" \
            -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" \
            -P "$AMINETXDUO_FITZ_PEER" || rc=$?
        case "$rc" in
            0) note "PASS  the first ARP was lost and the connect still" \
                    "completed inside the window the application waits" ;;
            2) fail "arpretry: an ingredient is missing, or the drill" \
                    "measured nothing -- read arp_reqs and netem_dropped" ; bad=1 ;;
            *) fail "arpretry: the transcript above is the whole run" ; bad=1 ;;
        esac
    fi

    # THE FIRST RPC EXCHANGE, which nothing here spoke until bifat's 0.26.5
    # report.  `RPC: Port mapper failure - Unable to receive` reached a user
    # through a hole with no test in it at all: grep for portmap, rpcbind or
    # nfs across tests/ and src/ found only usergroup's own files.
    #
    # Four arms over one code path, because what separates them is what names
    # the defect: an ephemeral source port (what the resolver does), a RESERVED
    # one (bindresvport, what RPC does), a connect()ed datagram socket, and
    # that again with a signal mask handed to WaitSelect() the way AmiTCP's
    # net.lib does.  Each exchanges twice on one socket, since a retry does not
    # open a new one.
    #
    # No rpcbind and no NFS server: tests/tools/rpcpeer.py answers a
    # PMAPPROC_GETPORT and exits, so the peer's configuration is untouched.
    printf '\n-- the first RPC exchange: portmap over UDP, four ways\n'
    if [ -z "${AMINETXDUO_FITZ_PEER:-}" ]; then
        skip "rpcprobe: AMINETXDUO_FITZ_PEER is not set, so there is no third" \
             "machine to answer a portmap call.  RPC is unproven on this" \
             "runner, which is the state it shipped 0.26.5 in."
    else
        rc=0
        "$ROOT/tests/tools/run-rpcprobe.sh" -b "$BUILD/default" \
            -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" \
            -P "$AMINETXDUO_FITZ_PEER" || rc=$?
        case "$rc" in
            0) note "PASS  a portmap call and its reply carried on an" \
                    "ephemeral port, a reserved one, a connected socket and" \
                    "with a WaitSelect signal mask, twice each" ;;
            2) fail "rpcprobe: an ingredient is missing, or the guest address" \
                    "is taken -- the harness names which" ; bad=1 ;;
            *) fail "rpcprobe: read ephem/resv/conn/sig above; the verdict" \
                    "line names which half of the stack owns it" ; bad=1 ;;
        esac
    fi

    # AND THE HALF RpcProbe DOES NOT REACH.  It proves a portmap reply arrives.
    # This proves the sequence that follows can be built, sent from a reserved
    # port, understood and its bytes matched -- and, the reason it exists, that
    # AUTH_UNIX credentials come out of usergroup.library and reach a server
    # that reads them.  ch_nfsc could not get credentials out of that library
    # in 0.26.5 and no other harness makes a guest produce any.
    printf '\n-- an NFS sequence with credentials: GETPORT, MNT, LOOKUP, READ\n'
    if [ -z "${AMINETXDUO_FITZ_PEER:-}" ]; then
        skip "nfsprobe: AMINETXDUO_FITZ_PEER is not set, so there is no third" \
             "machine to serve the mount.  The credential path is unproven on" \
             "this runner."
    else
        rc=0
        "$ROOT/tests/tools/run-nfsprobe.sh" -b "$BUILD/default" \
            -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" \
            -P "$AMINETXDUO_FITZ_PEER" || rc=$?
        case "$rc" in
            0) note "PASS  mounted, looked up and read a file back byte for" \
                    "byte, with AUTH_UNIX credentials the server parsed" ;;
            2) fail "nfsprobe: an ingredient is missing, or the guest address" \
                    "is taken -- the harness names which" ; bad=1 ;;
            *) fail "nfsprobe: the status line names the step that stopped --" \
                    "creds, resv, mount, lookup or read" ; bad=1 ;;
        esac
    fi

    # AND THE SAME QUESTION ASKED BY THE PROGRAM THE REPORTS ARE ABOUT.
    # NfsProbe builds its own RPC, so it can only ask what we thought to ask.
    # ch_nfsc 1.02BETA is what bifat mounts with; this mounts a real export
    # with it and reads a file back through AmigaDOS.  It also puts
    # AmiTCP:db/passwd in AmiTCP 4's pipe-delimited format, which is the file
    # ug_parse.c learned to read in 0.26.6 -- mount as the named user or not
    # at all.
    printf '\n-- ch_nfsc mounts a real export and a file is read back\n'
    _chnfs="${AMINETXDUO_CHNFSC:-$HOME/amiga-assets/apps/chnfsc-1.02beta}"
    if [ -z "${AMINETXDUO_FITZ_PEER:-}" ]; then
        skip "nfsmount: AMINETXDUO_FITZ_PEER is not set, so there is no third" \
             "machine to export from."
    elif [ ! -f "$_chnfs/bin/ch_nfsc" ] ||
         [ ! -f "$_chnfs/bin/ch_nfsmount" ]; then
        skip "nfsmount: ch_nfsc and ch_nfsmount are not in $_chnfs, so the" \
             "third-party handler is unavailable on this runner."
    else
        rc=0
        "$ROOT/install/test/run-nfsmount.sh" -b "$BUILD/default" \
            -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" \
            -P "$AMINETXDUO_FITZ_PEER" || rc=$?
        case "$rc" in
            0) note "PASS  ch_nfsc mounted NFS: and the file read back matched" ;;
            2) fail "nfsmount: an ingredient is missing -- the handler in the" \
                    "asset store, a Workbench Assign/List/Type, or the peer" ; bad=1 ;;
            *) fail "nfsmount: the status line names the step it stopped at" \
                    "-- boot, assign, addnet, nfstab, mount, list, type or" \
                    "read -- and whether the peer saw the USER's uid" ; bad=1 ;;
        esac
    fi

    printf '\n-- TCP: is an AmigaDOS device, and stock commands use it\n'
    if [ -z "${AMINETXDUO_PEER:-}" ]; then
        skip "tcphandler: AMINETXDUO_PEER is not set, so there is no third" \
             "machine to answer the guest.  TCP: is unproven on this runner."
    elif [ -z "${AMINETXDUO_AMIGA_C:-}" ]; then
        skip "tcphandler: AMINETXDUO_AMIGA_C is not set.  The whole point is" \
             "that STOCK commands work, so it will not substitute ours for" \
             "Commodore's Type and Copy."
    else
        rc=0
        "$ROOT/tests/tools/run-tcphandler.sh" -b "$BUILD/default" \
            -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" \
            -P "$AMINETXDUO_PEER" || rc=$?
        case "$rc" in
            0) note "PASS  Type, Copy and Shell redirection over a socket" ;;
            2) fail "tcphandler: an ingredient is missing on this machine" ; bad=1 ;;
            *) fail "tcphandler: the transcript above is the whole run" ; bad=1 ;;
        esac
    fi

    # MLD, which is the one gate that cannot be run anywhere but a real
    # segment: what is being tested is whether a report reaches the wire, and
    # under SLIRP there is no wire, no snooping switch and no second listener.
    printf '\n-- the groups this host listens to, announced or not\n'
    if [ -z "${AMINETXDUO_PEER:-}" ]; then
        skip "mld: AMINETXDUO_PEER is not set, so there is no querier and no" \
             "second listener.  Join and leave would still be checked;" \
             "answering a query and being suppressed would not."
    else
        rc=0
        "$ROOT/tests/ipv6/run-mld.sh" -b "$BUILD/default" \
            -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" \
            -P "$AMINETXDUO_PEER" || rc=$?
        case "$rc" in
            0) note "PASS  reported on join, answered the query in the" \
                    "version it was asked in, stayed quiet when another" \
                    "host answered first, and gave the group back" ;;
            2) fail "mld: an ingredient is missing -- most likely" \
                    "python3-cap in the peer's home directory, with" \
                    "CAP_NET_RAW set on it" ; bad=1 ;;
            3) fail "mld: the run produced no capture to read" ; bad=1 ;;
            *) fail "mld: read the failed= line above" ; bad=1 ;;
        esac
    fi

    # DHCPv6, which needs a real server rather than a real segment: nothing
    # in this tree implements one, and stubbing the thing under test would
    # answer only that the stub and the client agree.  Two arms, because the
    # two ways an interface can come to ask are different code: CONFIGURE6 =
    # DHCP asks outright, CONFIGURE6 = AUTO asks only because the router
    # advertisement on this link sets the M bit, and the second is the one
    # that makes an IPv6-only machine work with nobody editing a file.
    printf '\n-- an IPv6-only machine, addressed by DHCPv6\n'
    if [ -z "${AMINETXDUO_DHCPV6_PEER:-}" ]; then
        skip "dhcpv6: AMINETXDUO_DHCPV6_PEER is not set, so there is no" \
             "DHCPv6 server to answer the guest.  Neither the stateful path" \
             "nor the renewal is proven on this runner."
    else
        for arm in dhcp auto; do
            rc=0
            if [ "$arm" = dhcp ]; then
                "$ROOT/tests/ipv6/run-dhcpv6.sh" -b "$BUILD/default" \
                    -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" \
                    -P "$AMINETXDUO_DHCPV6_PEER" -a dhcp -l 120 -R || rc=$?
            else
                "$ROOT/tests/ipv6/run-dhcpv6.sh" -b "$BUILD/default" \
                    -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" \
                    -P "$AMINETXDUO_DHCPV6_PEER" -a auto || rc=$?
            fi
            case "$rc" in
                0) note "PASS  dhcpv6 $arm: addressed, reachable, renewed" \
                        "and released, with no IPv4 anywhere on the machine" ;;
                2) fail "dhcpv6 $arm: an ingredient is missing -- most" \
                        "likely anxd-dhcpv6-server.sh in the peer's home" \
                        "directory" ; bad=1 ;;
                3) fail "dhcpv6 $arm: the guest never ran" ; bad=1 ;;
                4) skip "dhcpv6 $arm: the link or the peer is not what this" \
                        "needs -- read the reason= above.  The common one is" \
                        "another_dhcpv6_server_answered_first: this link has" \
                        "a second DHCPv6 server on it, the site router, and" \
                        "which of the two the guest takes is a race no" \
                        "server here can settle.  It is not a product" \
                        "failure and must not be turned into one" ;;
                *) fail "dhcpv6 $arm: read the FAIL lines above" ; bad=1 ;;
            esac
        done
    fi

    # AND THE ARM dnsmasq COULD NOT SUPPLY.  Two servers on the link with
    # different OPTION_PREFERENCE values, the two Advertises sent in both
    # orders, and the client has to name the preference-200 server both times.
    # dnsmasq cannot send option 7 at all, so until tests/ipv6/
    # dhcpv6-prefserver.py existed a two-server link picked by arrival and the
    # arms above stopped rather than assert on the race.
    printf '\n-- two DHCPv6 servers, and one of them says it is preferred\n'
    if [ -z "${AMINETXDUO_DHCPV6_PEER:-}" ]; then
        skip "dhcpv6pref: AMINETXDUO_DHCPV6_PEER is not set, so there is" \
             "nowhere to run the two-server responder.  Which of two" \
             "servers the client takes is unproven on this runner."
    else
        rc=0
        "$ROOT/tests/ipv6/run-dhcpv6-pref.sh" -b "$BUILD/default" \
            -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" \
            -P "$AMINETXDUO_DHCPV6_PEER" || rc=$?
        case "$rc" in
            0) note "PASS  the preference-200 server was chosen in both" \
                    "Advertise orders, on a link that also carries the site" \
                    "router's own DHCPv6 server" ;;
            2) fail "dhcpv6pref: an ingredient is missing -- most likely" \
                    "python3-cap in the peer's home directory, with" \
                    "CAP_NET_RAW set on it" ; bad=1 ;;
            4) skip "dhcpv6pref: the link or the peer is not what this" \
                    "needs -- read the reason= above" ;;
            *) fail "dhcpv6pref: read the FAIL lines above" ; bad=1 ;;
        esac
    fi

    # The stall arm is here rather than in the emulator stage because the
    # question is a retransmission ladder against a real peer.  It costs its
    # own two minutes: the socket that asked for nothing has to be watched all
    # the way to 127 s, or "the default is unchanged" is not being tested.
    printf '\n-- a peer that stops answering, and who can tell\n'
    if [ -z "${AMINETXDUO_PEER:-}" ]; then
        skip "tcpstall: AMINETXDUO_PEER is not set, so there is no peer to" \
             "stall against.  A stalled connection is unproven on this runner."
    else
        rc=0
        "$ROOT/tests/tcpstall/run-tcpstall.sh" -b "$BUILD/default" \
            -B "${AMINETXDUO_AMIBERRY_BACKEND:-ens18}" \
            -P "$AMINETXDUO_PEER" || rc=$?
        case "$rc" in
            0) note "PASS  the stall was readable while it ran, the deadline" \
                    "was served, and the default socket still took 127 s" ;;
            2) fail "tcpstall: an ingredient is missing on this machine" ; bad=1 ;;
            *) fail "tcpstall: the transcript above is the whole run" ; bad=1 ;;
        esac
    fi

    return "$bad"
}

# -------------------------------------------------------------- lossgate ----
#
# Our lab rig measures zero retransmissions, so a change to acknowledgement or
# retransmission behaviour costs nothing on it and 0.16.6 shipped two of them.
# This is the only arm where such a change has a price, and it is a GATE: the
# medians are compared against tests/perf/lossgate-baseline.txt, read and write
# separately, because that regression moved them in opposite directions.
#
# The peer's root qdisc is changed for the duration, so it must be idle; the
# harness refuses to start otherwise rather than producing a number nobody can
# trust.
# THE CONSOLE'S SCREENS, on more than one machine and more than one size.
#
# NOT IN `bridged`.  Every arm here needs a SECOND HOST: a frame the emulator
# host sends to a guest of its own never comes back, so the probe has to run
# somewhere else on the segment or every arm reads as a guest that never came
# up.  AMINETXDUO_CONSOLE_CLIENT is that host, and without it there is nothing
# to run rather than something to fail.
#
# WHAT EACH GROUP IS FOR.  The aligned A1200 group is the control: it is the
# coverage this project had, and it tells an unaligned arm that broke from a
# machine that broke.  The 312x202 groups are the hole that let 1600 columns
# ship -- a planar screen is allocated in whole 16-pixel words, so 312 sits in
# 320 and the last 8 columns belong to nobody.  The A600 groups are OCS on a
# 68000, where HAM6 and EHB had never run at all.  The RTG arm asks for 633
# columns, which the board gives a 636-byte row, and is the only arm anywhere
# that makes http_rtg_describe() clamp anything.
stage_console() {
    hr "console screens (tier 2, needs a real link and a second host)"

    local rc=0 bad=0 ran=0

    if [ -z "${AMINETXDUO_CONSOLE_CLIENT:-}" ]; then
        skip "console: AMINETXDUO_CONSOLE_CLIENT is not set, so there is no" \
             "machine to ask the guest for a screen -- this host cannot reach" \
             "a guest of its own"
        return "$NOTHING"
    fi

    local entry cname cargs cwhy rest
    for entry in \
"aga|-C ham6 -C ham8 -C ehb -m A1200|HAM6, HAM8 and EHB on AGA at 320x256, which is the coverage that already existed" \
"aga-unaligned|-C ham6 -C ham8 -C ehb -m A1200 -S 312x202|the same three at 312x202, where the screen is 8 columns narrower than its bitmap" \
"ocs|-C ham6 -C ehb -m A600|HAM6 and EHB on OCS, on a 68000" \
"ocs-unaligned|-C ham6 -C ehb -m A600 -S 312x202|the same two on OCS at 312x202" \
"rtg-unaligned|-P -d 8 -m A1200 -S 633x475 -s 20|a 633-column card screen in a 636-byte row, which is the reported defect's own shape" \
"rtg-private|-V -d 16 -d 32 -m A1200|a card screen that is not public, as a game or a GL library opens one, which no LockPubScreen() can lock" \
    ; do
        cname="${entry%%|*}";  rest="${entry#*|}"
        cargs="${rest%%|*}"
        cwhy="${entry##*|}"

        printf '\n-- %s\n' "$cwhy"
        rc=0
        # shellcheck disable=SC2086
        "$ROOT/tests/tools/run-console.sh" -b "$BUILD/default" \
            -c "$AMINETXDUO_CONSOLE_CLIENT" \
            -o "$BUILD/console-out-$cname" $cargs || rc=$?
        case "$rc" in
            0) note "PASS  console $cname"; ran=1 ;;
            2) skip "console $cname: an ingredient is missing on this machine" ;;
            *) fail "console $cname: the screen on the wire is not the screen\
 the guest opened, or the picture did not come back -- the key=value lines\
 above name the arm and the pixel report"
               bad=1; ran=1 ;;
        esac
    done

    [ "$bad" = 0 ] || return 1
    # Every arm skipped is not a pass.
    [ "$ran" = 1 ] || return "$NOTHING"
    return 0
}

stage_rate() {
    hr "the throughput gate (tier 2, needs a bridge and a peer)"

    local out rc
    # Five rounds at 12%, not the script's 3 at 25%.  Three rounds cannot see
    # a small move against the round-to-round spread, and 25% below a baseline
    # is so far down that a regression giving back a whole campaign passes --
    # 8e63732e cost 18% of transmit and the old settings would have called it
    # green.  Five-round medians for one tree reproduce to about half a per
    # cent across sittings (tests/perf/rate-baseline.txt), so 12% is many
    # times the noise and still catches anything worth catching.
    #
    # $BUILD/default: the configuration the Emulator tier builds, and the one
    # the baseline was measured on (Release, default options -- see
    # tests/perf/run-rate-ab.sh).  There is no `cm` configuration here.
    rc=0
    out=$(AMINETXDUO_BUILD="$BUILD/default" AMINETXDUO_RATE_ROUNDS=5 \
          AMINETXDUO_RATE_TOLERANCE=12 tools/check-rate.sh 2>&1) || rc=$?

    if printf '%s' "$out" | grep -q '^rate=skipped'; then
        skip "rate: $(printf '%s' "$out" | sed -n 's/^rate=skipped reason=//p')." \
             "Nothing here measures a byte per second without a bridged rig," \
             "and a receive regression is invisible to every other stage."
        return "$NOTHING"
    fi

    printf '%s\n' "$out"
    case "$rc" in
        0) ;;
        1) fail "rate: a direction is below its recorded rate"
           return 1 ;;
        *) fail "rate: evaluation incomplete, not a regression --\
 $(printf '%s' "$out" | sed -n 's/^rate=error //p' | head -1)"
           return 1 ;;
    esac
    note "$(printf '%s' "$out" | sed -n 's/^rate=PASS /throughput: /p')"
    return 0
}

stage_lossgate() {
    hr "the lossy-link gate (tier 2, needs a peer with tc)"

    if [ -z "${AMINETXDUO_FITZ_PEER:-}" ] ||
       [ -z "${AMINETXDUO_FITZ_PEER_ADDR:-}" ]; then
        skip "lossgate: AMINETXDUO_FITZ_PEER and AMINETXDUO_FITZ_PEER_ADDR" \
             "are not both set, so there is no machine to induce loss from." \
             "A change to acking or retransmission is unpriced on this runner."
        return "$NOTHING"
    fi

    # THE GATE NEEDS A COUNTERS BUILD.  Two of its four metrics, dropped_rx
    # and retransmitted, are parsed out of netstat's tcp block, and that block
    # compiles to `if (0)` under NX_DISABLE_TCP_INFO (src/tools/netstat.c:511).
    # Run against a build without it on 2026-09-06 this gate reported read_kbs
    # and write_kbs both `ok` and still FAILED, on the two it could not collect
    # at all.  The baseline carries values for both, so it was recorded with
    # them compiled in.
    #
    # "-- WHICH IS WHAT SHIPS" WAS TRUE UNTIL 5cb04a48 AND IS NOT NOW.  That
    # commit stopped defining NX_DISABLE_TCP_INFO, NX_DISABLE_UDP_INFO and
    # NX_DISABLE_ARP_INFO by default, because four shipped callers read those
    # families and were getting zeros (CMakeLists.txt, and the six paths named
    # there).  A default build now carries the tcp counters: only
    # NX_DISABLE_IGMP_INFO and NX_DISABLE_RARP_INFO survive in it, checked in
    # the generated flags for both arms of AMINETXDUO_NX_COUNTERS.
    #
    # SO THE SECOND CROSS BUILD BELOW IS PROBABLY REDUNDANT NOW, and it is not
    # being removed on that argument.  The only remaining difference from
    # $BUILD/default is the RARP and IGMP counters, which no metric here
    # reads -- but the baseline was recorded on a counters-ON build, so
    # changing what this gate measures against changes what its numbers mean.
    # That wants one run each way to settle, and this lab cannot run the gate
    # at all: it needs a peer that can shape the link, and playhouse2 has no
    # `tc` on PATH and no passwordless sudo (2026-09-08).  Left alone
    # deliberately rather than left alone by accident.
    #
    # So build one here.  It costs a second cross build of the libraries in a
    # tier that already boots an emulator nine times, and it is the difference
    # between a verdict and a guaranteed red.
    local lgbuild="$BUILD/lossgate"
    refresh_cmake_compiler_cache \
        "$lgbuild" "$AMIGA_TOOLCHAIN_ROOT/bin/m68k-amigaos-gcc" lossgate
    if [ ! -x "$lgbuild/src/bsdsocket/bsdsocket.library" ] ||
       [ ! -f "$lgbuild/CMakeCache.txt" ]; then
        note "lossgate: building with AMINETXDUO_NX_COUNTERS=ON, which is what"\
             "its baseline was recorded on"
        cmake -S "$ROOT" -B "$lgbuild" \
              -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/toolchain-m68k-amigaos.cmake" \
              -DCMAKE_BUILD_TYPE=Release -DAMINETXDUO_NX_COUNTERS=ON \
              > "$BUILD/lossgate-cmake.log" 2>&1 &&
        cmake --build "$lgbuild" --parallel "$JOBS" \
              >> "$BUILD/lossgate-cmake.log" 2>&1 || {
            cat "$BUILD/lossgate-cmake.log"
            fail "lossgate: the counters build failed"
            return 1
        }
    fi

    local rc=0
    AMINETXDUO_BUILD="$lgbuild" \
        "$ROOT/tests/perf/run-lossgate.sh" \
            -H "$AMINETXDUO_FITZ_PEER" -A "$AMINETXDUO_FITZ_PEER_ADDR" \
            -b "$lgbuild" || rc=$?

    case "$rc" in
        0) note "PASS  read, write and retransmits are all within tolerance" \
                "of tests/perf/lossgate-baseline.txt" ;;
        2) fail "lossgate: the rig refused it -- no baseline, or the peer is" \
                "busy.  The line above says which." ;;
        *) fail "lossgate: a metric moved past its tolerance; the table above" \
                "names it.  READ is the field metric." ;;
    esac
    return "$rc"
}

# ------------------------------------------------------------------- smb ----
#
# GitHub #3 and #4 were both unreproducible for a day because SMB had never
# been run against this stack at all.  A socket test cannot reach either: `nc`
# already connects to 445 from a booted A1200, so whatever fails happens above
# the handshake, inside smb2-handler, and only a machine that can Mount shows
# it.  That means a real Workbench, Commodore's Mount, and a share.
#
# The share is the harness's own (-P), not one that happens to be up on the
# LAN: a server nobody records is a test that fails for reasons that are not
# the stack's.
stage_smb() {
    hr "SMB on a real Workbench (tier 2, needs a Workbench and a peer)"

    if [ -z "${AMINETXDUO_PEER:-}" ]; then
        skip "smb: AMINETXDUO_PEER is not set, so there is nowhere to serve a" \
             "share from that the guest can reach.  SMB is unproven on this" \
             "runner, which is the state issues #3 and #4 were reported in."
        return "$NOTHING"
    fi

    local arm rc bad=0 flag
    # Two arms because ACTIVATE decides WHICH PROCESS connects: without it
    # Mount only builds the device node and the first access starts the
    # handler, with it Mount does.  #4 is a freeze with no error printed, and
    # which process froze is the first thing to know.
    for arm in lazy activate; do
        printf '\n-- mount, %s\n' "$arm"
        rc=0
        flag=""
        [ "$arm" = activate ] && flag="-A"
        AMINETXDUO_BUILD="$BUILD/default" \
            "$ROOT/install/test/run-smbmount.sh" -P "$AMINETXDUO_PEER" \
                -T "ci-smb-$arm" ${flag:+"$flag"} || rc=$?
        case "$rc" in
            0) note "PASS  the share mounted and listed ($arm)" ;;
            2) fail "smb/$arm: an ingredient is missing on this machine" ; bad=1 ;;
            *) fail "smb/$arm: the verdict= line above says whether it never" \
                    "connected, or connected and stopped" ; bad=1 ;;
        esac
    done
    return "$bad"
}

# ------------------------------------------------------------- the survey ----

stage_survey() {
    hr "aminet survey: derived tables"

    # A GATE THAT NOTHING RUNS IS NOT A GATE.  check-derived.sh was written to
    # prove docs/aminet-survey's published tables are derivable from the raw
    # ledger, and then nothing ever called it -- not ci.sh, not a workflow.  It
    # was green because it never ran, which is the same shape as the crt0
    # defect that shipped for three releases.
    #
    # It is cheap (no toolchain, no network, about a second) so it belongs in
    # the default set rather than behind a variable.
    tools/aminet-survey/test-survey-io.sh || { fail "survey: ledger I/O"; return 1; }
    # The scanner, against HUNK executables built here so the right answer is
    # known exactly.  Real archives cannot check it: a miss is invisible when
    # nobody knows what the correct result was.  These found a live defect on
    # their first run -- calls_for stopped 6 bytes short of the end of a code
    # hunk, which is precisely where a tail call sits.
    python3 tools/aminet-survey/test-scan.py || { fail "survey: scanner"; return 1; }
    tools/aminet-survey/check-derived.sh  || {
        fail "survey: a published table no longer matches results.tsv --\
 regenerate with tools/aminet-survey/usage.py, rare.py and callers.py"
        return 1; }
    note "$(awk -F'\t' 'NR>1' docs/aminet-survey/results.tsv | wc -l) archives\
 scanned, $(awk -F'\t' 'NR>1 && $3>0' docs/aminet-survey/lvo-usage.tsv | wc -l)\
 of 143 vectors with a caller"
}

# ------------------------------------------------------------------ main ----

# The workflow matrix is derived from this file rather than carrying a second
# hand-written copy.  Keep the two deliberately unhosted entries out of the
# hosted option matrix: default is built by tier1 and cpu68060 is the known
# toolchain failure recorded by check-ci-arm-coverage.sh.
# `--list-cross pr` narrows it to PR_CROSS_ARMS, each of which must be declared.
if [ "${1:-}" = "--list-cross" ]; then
    case "${2:-}" in
        '') ;;
        pr)
            for want in "${PR_CROSS_ARMS[@]}"; do
                found=0
                for entry in "${CROSS_CONFIGS[@]}"; do
                    [ "${entry%%:*}" = "$want" ] && found=1 && break
                done
                [ "$found" = 1 ] || {
                    echo "list_cross=FAIL pr_arm_undeclared=$want" >&2; exit 1; }
            done ;;
        *) echo "list_cross=FAIL unknown_set=$2" >&2; exit 2 ;;
    esac
    for entry in "${CROSS_CONFIGS[@]}"; do
        name="${entry%%:*}"
        case "$name" in default|cpu68060) continue ;; esac
        if [ "${2:-}" = pr ]; then
            case " ${PR_CROSS_ARMS[*]} " in *" $name "*) ;; *) continue ;; esac
        fi
        printf '%s\n' "$name"
    done
    exit 0
fi

mkdir -p "$BUILD"

#
# analyze and sanitize are NOT in the default set. analyze is 2.5 minutes of
# the roughly four a default run takes, and its findings do not move between
# commits the way a build break does. THERE ARE TWO WAYS TO ASK FOR EITHER,
# AND BOTH NOW RUN IT:
#
#     tools/ci.sh analyze                  name the stage
#     AMINETXDUO_ANALYZE=1 tools/ci.sh     set the variable; the default list
#                                          below gains the stage
#
# Both used to be refused -- the stage checked the variable as well as being
# named -- so `tools/ci.sh analyze` skipped and `AMINETXDUO_ANALYZE=1
# tools/ci.sh` printed "analyze NOT RUN" and "all green" together.
#
# CI does both before producing a release candidate, so nothing ships
# unanalysed. A default run says out loud that it skipped, because silence is
# coverage it is not providing.
#
WANT=("$@")
if [ ${#WANT[@]} -eq 0 ]; then
    WANT=(host host32 clientshims cross stackframes web conformance survey)
    # THE VARIABLE IS THE ASK.  Setting it and getting a run that prints
    # "analyze NOT RUN" is the mechanism behind every false green report this
    # gate has produced; the variable was necessary and not sufficient, and
    # the stage had to be named as well.  Naming it still works and is still
    # what CI does.  Same for sanitize, which was gated the same way.
    if [ "${AMINETXDUO_SANITIZE:-0}" = "1" ]; then WANT+=(sanitize); fi
    if [ "${AMINETXDUO_ANALYZE:-0}"  = "1" ]; then WANT+=(analyze);  fi
fi

stage_submodules

# Anything but a pure host run needs the cross compiler.
for s in "${WANT[@]}"; do
    case "$s" in
        cross|stackframes|analyze|conformance|emulator|ltoprobe|e2e|e2ecards|cards|cards6|capture|wirequiet|reachability|tlsloop|fetchtls|bridged|lossgate|smb|matrix|clientshims)
            stage_toolchain; break ;;
    esac
done

# How many stages produced a verdict, in either direction.  A stage that
# returns $NOTHING did not: it reached its own gate and stopped.  Counted
# rather than inferred from SKIPPED, which also collects the HALVES a stage
# skipped while running the rest, and those are a partial run and not this.
STAGES_TESTED=0

for s in "${WANT[@]}"; do
    srrc=0
    case "$s" in
        toolchain)   [ -n "${AMIGA_TOOLCHAIN_ROOT:-}" ] || stage_toolchain ;;
        clientshims) stage_clientshims || srrc=$? ;;
        host)        stage_host || srrc=$? ;;
        host32)      stage_host32 || srrc=$? ;;
        sanitize)    stage_sanitize || srrc=$? ;;
        # `|| srrc=$?` on every stage, cross included: bash suppresses `set -e`
        # inside a function called that way, which is what keeps one unguarded
        # command in a stage from taking the summary down with it.  It used to
        # be `|| true`, which threw the one thing the caller needed away.
        cross)       stage_cross || srrc=$? ;;
        stackframes) stage_stackframes || srrc=$? ;;
        web)         stage_web || srrc=$? ;;
        analyze)     stage_analyze || srrc=$? ;;
        conformance) stage_conformance || srrc=$? ;;
        emulator)    stage_emulator || srrc=$? ;;
        geiger)      stage_geiger || srrc=$? ;;
        ltoprobe)    stage_ltoprobe || srrc=$? ;;
        cards)       stage_cards || srrc=$? ;;
        matrix)      stage_matrix || srrc=$? ;;
        cards6)      stage_cards6 || srrc=$? ;;
        capture)     stage_capture || srrc=$? ;;
        wirequiet)   stage_wirequiet || srrc=$? ;;
        reachability) stage_reachability || srrc=$? ;;
        rate)        stage_rate || srrc=$? ;;
        tlsloop)     stage_tlsloop || srrc=$? ;;
        fetchtls)    stage_fetchtls || srrc=$? ;;
        bridged)     stage_bridged || srrc=$? ;;
        console)     stage_console || srrc=$? ;;
        lossgate)    stage_lossgate || srrc=$? ;;
        smb)         stage_smb || srrc=$? ;;
        e2e)         stage_e2e || srrc=$? ;;
        e2ecards)    stage_e2ecards || srrc=$? ;;
        survey)      stage_survey || srrc=$? ;;
        *) echo "unknown stage: $s" >&2; exit 2 ;;
    esac
    [ "$srrc" = "$NOTHING" ] || STAGES_TESTED=$((STAGES_TESTED + 1))
    STAGES_RUN+=("$s")
done

hr "summary"
# What was built, in the same words CI names its artefacts with.  This also
# re-checks the recorded NetX Duo/ThreadX versions against third_party/.
note "version: $(tools/version.sh --long 2>&1 || echo 'version.sh FAILED -- see above')"
note "stages: ${STAGES_RUN[*]}"

case " ${STAGES_RUN[*]} " in
    *" analyze "*) ;;
    *) note "analyze NOT RUN, AMINETXDUO_ANALYZE=1 tools/ci.sh" ;;
esac
case " ${STAGES_RUN[*]} " in
    *" sanitize "*) ;;
    *) note "sanitize NOT RUN, AMINETXDUO_SANITIZE=1 tools/ci.sh" ;;
esac
if [ ${#SKIPPED[@]} -ne 0 ]; then
    printf '\033[33m%d skipped:\033[0m\n' "${#SKIPPED[@]}"
    printf '  - %s\n' "${SKIPPED[@]}"
    # And into the run summary, where a person looks.  A stage that skipped
    # half of itself -- tcphandler with no peer, the card sweep with nowhere to
    # count from -- exits 0 and scrolls past in a step that reads as a tick.
    # tools/ci-arm.sh records the arms; this records the halves inside them.
    if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
        {
            echo
            echo "<details><summary><strong>${#SKIPPED[@]} thing(s) tools/ci.sh ${STAGES_RUN[*]} did NOT test</strong></summary>"
            echo
            printf -- '- %s\n' "${SKIPPED[@]}"
            echo
            echo "</details>"
        } >> "$GITHUB_STEP_SUMMARY"
    fi
fi

if [ ${#FAILED[@]} -eq 0 ]; then
    # Nothing failed AND nothing ran.  Green is the wrong word for it: this is
    # the state a runner is in when it has none of the ingredients, and it read
    # identically to a runner that had them all.  Failures are checked first,
    # so a stage that skipped beside one that failed is still a failure.
    if [ "$STAGES_TESTED" -eq 0 ] && [ ${#STAGES_RUN[@]} -gt 0 ]; then
        printf '\033[33mNOTHING WAS TESTED\033[0m: every stage (%s) skipped;\n' \
               "${STAGES_RUN[*]}"
        printf 'there is no result here, in either direction.\n'
        exit "$NOTHING"
    fi
    if [ ${#SKIPPED[@]} -eq 0 ]; then
        printf '\033[32mall green\033[0m\n'
    else
        printf '\033[32mgreen\033[0m, with %d thing(s) NOT tested (above)\n' \
               "${#SKIPPED[@]}"
    fi
    exit 0
fi
printf '\033[31m%d failure(s):\033[0m\n' "${#FAILED[@]}"
printf '  - %s\n' "${FAILED[@]}"
exit 1

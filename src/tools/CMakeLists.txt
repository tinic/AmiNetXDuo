# Roadshow-era command set (docs/RESEARCH.md 3.3, 6.6).
#
# One AmigaOS executable per tool.  These are ordinary Shell commands, not
# library code, so newlib is available, but output goes through
# dos.library's Printf/VPrintf and arguments through ReadArgs(), which keeps
# them small and makes them behave like every other AmigaDOS command.
#
# Two flavours of tool:
#   * config-only  (AddNetInterface, Online, Offline, host), they never
#     touch NetX Duo directly, so they do not link ThreadX.
#   * stack-reading (ShowNetStatus, netstat, ping), they adopt themselves
#     as a TX_THREAD and read the live NX_IP, so they link the ThreadX port
#     and the SANA-II shim.

set(TOOLS_COMMON_SOURCES
    tool_util.c
    tool_diag.c
    tool_ifdev.c
    tool_wait.c
    netstack_weak.c)

# Only in a measuring build.  tool_startup.S calls into it around main(), both
# calls behind the same #ifdef, so a shipping command carries neither the code
# nor the calls.
if(AMINETXDUO_STACKPROBE)
    list(APPEND TOOLS_COMMON_SOURCES tool_stackprobe.c)
endif()

# tool_devdiag.c is deliberately NOT in TOOLS_COMMON_SOURCES: it carries the
# SANA-II driver table and the card-diagnostic prose, which only the commands
# that configure an interface can reach.  See the head of that file for why
# --gc-sections cannot remove it from the ones that cannot.
set(TOOLS_DEVDIAG tool_devdiag.c romtag.c)


set(TOOLS_WARNINGS -Wall -Wextra)

# The commands are built for size, the libraries for speed.
#
# Nothing here is a hot path: ping waits on the wire, ShowNetStatus prints a
# table once, and there is no throughput number the level can move, the
# libraries that actually move bytes are compiled separately.
#
# Re-measured 2026-07-27 over all 21 commands, and it does NOT reproduce the
# "14-17% against -O2" this comment used to claim.  Against -O3 the saving is
# 9.0% (774,096 vs 850,968 bytes total, -3.4% on host to -15.8% on NetTrace);
# against -O2 it is 4.3%.  Two caveats before treating either number as the
# last word: the old figure says it was taken on the PINNED toolchain and this
# one was taken on the local one, which ships a different crt0 and may differ
# elsewhere; and -ffunction-sections with --gc-sections has been added since,
# which already removes much of what -Os used to save.  Both numbers may be
# right about the tree they were taken on.
#
# Appended after CMAKE_C_FLAGS_RELEASE so it wins the duplicate -O.  There are
# two duplicates to win, in fact: CMake's own GNU defaults append "-O3 -DNDEBUG"
# after whatever the toolchain file puts in CMAKE_C_FLAGS_RELEASE_INIT, so the
# libraries are -O3 builds and not the -O2 that file asks for.  See
# docs/RESEARCH.md §21.6, it is a real finding and deliberately left alone.
#
# The level is AMINETXDUO_OPT, the tree's own (top-level CMakeLists.txt), so
# the fat flavour's commands are -O2 like its libraries.  It governs a
# command's OWN objects; the static libraries a command links take the same
# variable through CMAKE_C_FLAGS_RELEASE.
set(TOOLS_OPTIMISE "$<$<CONFIG:Release>:${AMINETXDUO_OPT_FLAG}>")

# THE COMMANDS NO LONGER LINK THE TOOLCHAIN crt0 AT ALL: they are linked
# -nostartfiles against src/tools/tool_startup.S, which is 180 bytes and says
# in its header what the toolchain's was costing.  So neither crt0 defect --
# the register-save skew that made every command crash on return to the Shell,
# nor the argv indirection -- can reach anything built by this file.
#
# tools/fix-toolchain-crt0.py stays, and is not transitional either.  It
# repairs the TOOLCHAIN at fetch time, which is what the ported clients under
# clients/ and everything under tests/ still link; `tools/fetch-toolchain.sh
# --check-crt0` says whether the toolchain in use needs it.  Reported as
# bebbo/amiga-gcc issue #12 and fixed there: m68k_save_reg() now honours the
# __entrypoint attribute crt0.c already carried, on amiga15.2 (168be3619),
# amiga13.4 and amiga16.1.  A toolchain built from those reports "immune".
#
# An earlier attempt at a private crt0 was rejected for being per-target: it
# had to be repeated by every command and got the CPU multilib wrong.  There
# is one place that links a command now, the function below, and the multilib
# follows from the same flags everything else here is built with.

# Everything the tools include lives behind the core include set; the port
# headers must stay first (tx_port.h / nx_port.h / nx_user.h).
function(aminetxduo_add_tool target output)
    cmake_parse_arguments(TOOL "NX;RT" "" "SOURCES;DEFINES" ${ARGN})

    # tool_startup.S FIRST, and that position is load-bearing: AmigaOS enters
    # a command at the first byte of the first hunk, the linker script carries
    # no ENTRY(), and *(.text) is filled in link order.  Checked on the map
    # below rather than trusted.
    add_executable(${target}
        tool_startup.S ${TOOL_SOURCES} ${TOOLS_COMMON_SOURCES})

    # src/sana2 is on the path for its device header alone: the NDK ships no
    # <devices/sana2.h>, and tool_diag.c opens a SANA-II device to find out
    # whether the user's card really is there.  No tool links the shim unless
    # it asks for NX.
    target_include_directories(${target} PRIVATE
        ${AMINETXDUO_CORE_INCLUDES}
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/src/sana2")

    if(AMIGA_NDK_INCLUDE)
        target_include_directories(${target} PRIVATE "${AMIGA_NDK_INCLUDE}")
    endif()

    target_compile_options(${target} PRIVATE ${TOOLS_WARNINGS} ${TOOLS_OPTIMISE})

    # A command is an ordinary executable with one entry point, so everything
    # unreachable from main() is dead and the linker may be told to say so.
    # This is where the size of these commands actually was, NOT newlib,
    # which contributes 4 KB of the 37 KB Online used to be.
    # TOOLS_COMMON_SOURCES is named in add_executable() rather than pulled
    # from an archive, so before --gc-sections the linker had no choice but to
    # keep every byte of tool_diag.c in every command, whether that command
    # ever explains anything or not.  Measured: -27% on Online, -38% on host.
    # See docs/RESEARCH.md §21.
    #
    # --gc-sections is deliberately confined to this directory: the .library
    # targets are reached through a romtag that Exec finds by scanning the
    # loaded segment, with no relocation pointing at it, so collecting one
    # throws the library away (measured: 60 KB off tls.library).
    target_compile_options(${target} PRIVATE -ffunction-sections)
    target_link_options(${target} PRIVATE -Wl,--gc-sections)

    # No toolchain crt0.  src/tools/tool_startup.S says what it was costing and
    # what replaces it; the short version is 3,048 bytes a command, of which
    # 2,256 is newlib's strstr and the three functions it drags in, reached
    # only from crt0's auto-open-library loop.  -lc stays on the link line, so
    # memcpy() and memset() still come from newlib.
    target_link_options(${target} PRIVATE -nostartfiles)

    # A map per tool, as the profiler targets already get.  Without one a
    # profile of a tool resolves no symbols and ranks the tool by module, and
    # a module that is one small library object then reads as a hot function.
    # geiger-report refuses that case outright, so the map is what makes a tool
    # profilable at all.
    target_link_options(${target} PRIVATE
        "-Wl,-Map=$<TARGET_FILE_DIR:${target}>/${output}.map")

    # RT: this command does 64-bit arithmetic, so it takes src/common's helpers
    # rather than libgcc's.  tool_startup.S's ami_rt_cpu_select() call is what
    # pulls the archive before LTRANS invents the libcall; tools/check-rt-
    # helpers.sh says which commands need the keyword.  It is not free for one
    # that does not: the stock 32-bit helpers come from libgcc on rc28, and
    # our dispatched versions cost extra space.
    if(TOOL_RT AND TARGET aminetxduo_m68k_rt)
        target_link_libraries(${target} PRIVATE aminetxduo_m68k_rt)
        target_compile_definitions(${target} PRIVATE AMINETXDUO_TOOL_RT)
    endif()

    if(TOOL_DEFINES)
        target_compile_definitions(${target} PRIVATE ${TOOL_DEFINES})
    endif()

    if(TOOL_NX)
        # tool_nx.c adopts the calling Process as a TX_THREAD and reads the
        # SANA-II counters out of nx_interface_additional_link_info.
        target_sources(${target} PRIVATE tool_nx.c tool_sockets.c)
        target_link_libraries(${target} PRIVATE
            aminetxduo_sana2 aminetxduo_config threadx_port netxduo_port)
    else()
        target_link_libraries(${target} PRIVATE aminetxduo_config)
    endif()

    # The words for the configuration advice codes. Here rather than in
    # aminetxduo_config so the library never links them; a command that prints
    # a problem is the only thing that can use them.
    target_sources(${target} PRIVATE
        "${CMAKE_SOURCE_DIR}/src/config/config_advice.c")

    set_target_properties(${target} PROPERTIES OUTPUT_NAME "${output}")

    # The one thing --gc-sections can quietly take that no test would notice:
    # the "$VER:" tag AmigaDOS finds by scanning the file rather than by any
    # reference the linker can see.  Checked on the linked binary, every time.
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
                "-DTOOL_BINARY=$<TARGET_FILE:${target}>"
                -P "${CMAKE_SOURCE_DIR}/cmake/check-version-tag.cmake"
        VERBATIM)

    # And the other thing no test would notice: which object is at hunk 0
    # offset 0, which is where AmigaOS enters the command.  See the head of
    # cmake/check-startup-first.cmake.
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
                "-DTOOL_MAP=$<TARGET_FILE_DIR:${target}>/${output}.map"
                -P "${CMAKE_SOURCE_DIR}/cmake/check-startup-first.cmake"
        VERBATIM)

    # Symbols, after the version tag is checked and before the size is printed,
    # so the number reported is the number that ships.  A command carries its
    # symbol table for nobody: the profiler reads the linker map and the object
    # files rather than HUNK_SYMBOL (third_party/geiger/host/geiger-report), and a
    # crash on this machine is diagnosed from an address and the map, not from
    # the binary.  Worth about 4 KB on ping, which is 15% of it.
    if(CMAKE_STRIP AND NOT AMINETXDUO_KEEP_SYMBOLS)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_STRIP}" "$<TARGET_FILE:${target}>"
            VERBATIM)
    endif()

    if(AMIGA_SIZE)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${AMIGA_SIZE}" "$<TARGET_FILE:${target}>"
            COMMENT "${output} size")
    endif()
endfunction()

aminetxduo_add_tool(tool_addnetinterface AddNetInterface
    SOURCES addnetinterface.c libfit.c addiflink.c netwireless_wm.c
            ${TOOLS_DEVDIAG})

# Used only by Install-AmiNetXDuo before it copies anything.  Commodore
# Installer can compare bytes but cannot ask whether two paths are the same
# object; dos.library can.  The archive keeps this beside the Installer and
# does not copy it into C:.
# RECEIPT hashes nothing: it takes each hash from the archive's InstallSums,
# which dist/make-dist.sh writes, so a 68000 install does no SHA-256.
aminetxduo_add_tool(tool_installsamefile InstallSameFile
    SOURCES installsamefile.c devicehome.c)
target_include_directories(tool_installsamefile PRIVATE
    "${CMAKE_SOURCE_DIR}/include")

# The other Installer-only primitive: identify Emu68's supported on-board
# network devices from its device tree without opening either device.
aminetxduo_add_tool(tool_installnetprobe InstallNetProbe
    SOURCES installnetprobe.c netprobe_card.c netprobe_pcmcia.c
            ../netdev/netdev_dtree.c)

# The Installer's Wi-Fi page.  Installer logs every askstring answer, so the
# passphrase is asked here and written straight to the prefs file.
aminetxduo_add_tool(tool_installwifi InstallWiFi
    SOURCES installwifi.c netwireless_prefs.c)

# CheckNetConfig is config-only in the strictest sense there is: it never opens
# bsdsocket.library at all.  That is not an omission, the machine that needs
# checking is the one where the stack did not come up, so a checker that needed
# a running stack would be unavailable in precisely the state it is for.
aminetxduo_add_tool(tool_checknetconfig CheckNetConfig
    SOURCES checknetconfig.c ${TOOLS_DEVDIAG})

# CheckNetDevice reads the probe record anxnet.device publishes and says why
# each card it looked at did or did not come up.  Config-only for the same
# reason CheckNetConfig is: the machine that needs it is the one where nothing
# came up, so it must not need a running stack -- and it must not need an open
# unit either, which is the whole point of the record.
aminetxduo_add_tool(tool_checknetdevice CheckNetDevice
    SOURCES checknetdevice.c tool_passive.c netprobe_card.c netprobe_pcmcia.c)

# CreateAmiNetXDuoStatusReport: a key=value snapshot for a bug report.
# Passive by contract -- no device opened, no driver loaded, no stack started
# -- which test_statusreport asserts on the sources and
# cmake/check-passive-command.cmake on the linked command.  src/config is on
# its path for the tokenizer the stack parses interface files with, so the
# allowlist sees the keys the parser sees.
aminetxduo_add_tool(tool_statusreport CreateAmiNetXDuoStatusReport
    SOURCES statusreport.c statusreport_text.c statusreport_frames.c
            tool_passive.c tool_sockets.c)
target_include_directories(tool_statusreport PRIVATE
    "${CMAKE_SOURCE_DIR}/src/config")

# The task list is ShowTasks' own snapshot, task_snapshot.cpp from
# third_party/shelltools, linked rather than restated.  C++ for those two
# files only, with the C files' CPU and register convention (they call each
# other), no exceptions, no RTTI, and linked as C so that no libstdc++ is
# pulled in: an unresolved C++ runtime symbol fails the link.
if(CMAKE_CROSSCOMPILING)
    enable_language(CXX)
    set(_sr_cxx_sources
        statusreport_tasks.cpp
        "${CMAKE_SOURCE_DIR}/third_party/shelltools/src/task_snapshot.cpp")
    target_sources(tool_statusreport PRIVATE ${_sr_cxx_sources})
    target_include_directories(tool_statusreport PRIVATE
        "${CMAKE_SOURCE_DIR}/third_party/shelltools/src")
    set(_sr_cxx_options ${AMIGA_ARCH_FLAGS} -fomit-frame-pointer
        -fno-strict-aliasing -Os -freorder-blocks-algorithm=stc -std=c++23 -fno-exceptions -fno-rtti
        -fno-threadsafe-statics)
    if(AMINETXDUO_REGPARM GREATER 0)
        list(APPEND _sr_cxx_options "-mregparm=${AMINETXDUO_REGPARM}")
    endif()
    set_source_files_properties(${_sr_cxx_sources} TARGET_DIRECTORY tool_statusreport
        PROPERTIES COMPILE_OPTIONS "${_sr_cxx_options}")
    set_target_properties(tool_statusreport PROPERTIES LINKER_LANGUAGE C)
endif()

# El3Diag dumps the live registers of a 3c589 in the PCMCIA slot: active
# transceiver, the card's own link-beat detect, and the receive FIFO status.
# It exists for the machine that transmits and cannot hear, where every
# driver counter reads zero and only the chip knows why.  No stack, no open
# unit, direct register reads under Disable().
aminetxduo_add_tool(tool_el3diag El3Diag
    SOURCES el3diag.c)

# NetDevStats prints every counter a SANA-II unit keeps, the driver's own
# named records included, for any driver.  ShowNetStatus shows the seven it
# has names for; a new chip core is debugged from the rest.
aminetxduo_add_tool(tool_netdevstats NetDevStats
    SOURCES netdevstats.c)

# The interactive configurator.  Config-only: it writes the files the parser
# reads and then runs AddNetInterface, rather than starting a stack itself.
aminetxduo_add_tool(tool_netsetup NetSetup SOURCES netsetup.c ${TOOLS_DEVDIAG})

# Workbench counterpart to NetSetup.  It edits the same Roadshow-compatible
# files, preserving fields it does not own, and invokes the existing commands
# for live changes rather than growing a second stack-control path.
aminetxduo_add_tool(tool_netprefs NetPrefs SOURCES netprefs.c netprefs_text.c
    netprefs_layout.c)

# Takes interfaces online and offline from Workbench, through the same
# netstatus calls as Online and Offline.
aminetxduo_add_tool(tool_netswitch NetSwitch SOURCES netswitch.c
    netswitch_banner.c)
aminetxduo_add_tool(tool_netmeter NetMeter NX SOURCES netmeter.c netmeter_fmt.c netmeter_tui.c)
# Optional configuration-only ENV publisher; no stack or driver code.
aminetxduo_add_tool(tool_netenv NetEnv SOURCES netenv.c netenv_model.c)

# The Wi-Fi window.  Scans, joins through WirelessManager's
# ENV:Sys/Wireless.prefs and restarts it; never joins or sets a key itself.
# LIST and STATUS print the same answers from a Shell.
aminetxduo_add_tool(tool_netwirelessprefs NetWirelessPrefs
    SOURCES netwirelessprefs.c netwireless_dev.c netwireless_sig.c
            netwireless_prefs.c netwireless_key.c netwireless_layout.c
            netwireless_wm.c
            "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_sha1.c")
# The Wi-Fi commodity: AppIcon, Tools menu item, ENV:WiFi and the hotkey.
# Status only, so it stays small while resident; the window is
# NetWirelessPrefs, run on demand.
aminetxduo_add_tool(tool_netwireless NetWireless
    SOURCES netwireless.c netwireless_dev.c netwireless_sig.c
            netwireless_prefs.c netwireless_wm.c)

# The vendored SHA-1 in the mode that needs no nx_api.h, as httpd has it.
target_compile_definitions(tool_netwirelessprefs PRIVATE
    NX_CRYPTO_STANDALONE_ENABLE)
target_include_directories(tool_netwirelessprefs PRIVATE
    "${AMINETXDUO_NETXDUO}/crypto_libraries/inc")

# AddNetRoute and DeleteNetRoute are one source, the same way Online and
# Offline are: they parse the same destination and differ in one library call.
# Config-only, they reach the live routing table through NetStackControl()
# and never link NetX Duo.
aminetxduo_add_tool(tool_addnetroute    AddNetRoute    SOURCES addnetroute.c)
aminetxduo_add_tool(tool_deletenetroute DeleteNetRoute SOURCES addnetroute.c
    DEFINES TOOL_DELETE)

# GetNetStatus is the scriptable counterpart of ShowNetStatus: it answers with
# a return code rather than a table.  NX, because it answers from the SAME two
# snapshots ShowNetStatus and netstat print from, three commands that disagree
# about whether the network is up would be worse than not having the third.
aminetxduo_add_tool(tool_getnetstatus GetNetStatus NX SOURCES getnetstatus.c)

# NetShutdown stops every interface at once.  Config-only: it reaches the live
# interfaces through NetStackControl(), exactly as Offline does.
aminetxduo_add_tool(tool_netshutdown NetShutdown SOURCES netshutdown.c)

# SyncReboot is the restart to use after disk writes: tool_reboot.c flushes
# every volume first, which C:Reboot does not.  httpd's console reset shares it.
aminetxduo_add_tool(tool_syncreboot SyncReboot SOURCES syncreboot.c tool_reboot.c)

# RemoveNetInterface takes one interface out, where NetShutdown stops them all
# and keeps them.  Config-only for the same reason: NetStackControl() again.
aminetxduo_add_tool(tool_removenetinterface RemoveNetInterface
    SOURCES removenetinterface.c)

# ConfigureNetInterface changes the three numbers on an interface that is
# already there, where the pair above take it out and put it back.  Config-only:
# NETCTRL_INTERFACE_CONFIGURE through NetStackControl(), and the library shares
# the address half with ConfigureInterfaceTagList() so the two cannot disagree.
aminetxduo_add_tool(tool_configurenetinterface ConfigureNetInterface
    SOURCES configurenetinterface.c)

aminetxduo_add_tool(tool_online  Online   SOURCES onoff.c ${TOOLS_DEVDIAG})
aminetxduo_add_tool(tool_offline Offline  SOURCES onoff.c ${TOOLS_DEVDIAG}
    DEFINES TOOL_OFFLINE)

# hostname reports this machine's name and the ranked source it came from, and
# sets it.  Config-only: ami_config_load() with the network down, gethostname()
# and NETCTRL_HOSTNAME_SET through the published vectors when it is up.
aminetxduo_add_tool(tool_hostname hostname SOURCES hostname.c)

# host resolves through bsdsocket.library like every other client command,
# and toolsock.c is where tool_socket_open() lives. Opening the library creates
# the loopback-only stack, which host used to refuse to do; it opens no card.
aminetxduo_add_tool(tool_host    host     SOURCES host.c toolsock.c toolbudget.c)

# nslookup asks for the record types host cannot: MX, TXT, NS, SRV, SOA and
# CNAME.  It is config-only in the same sense as tftp, one datagram socket
# through the published vectors, and toolsock.c for them, because there is no
# published call that asks for an MX and it therefore writes the RFC 1035 query
# itself.  See the header of nslookup.c for why that is the right shape.
aminetxduo_add_tool(tool_nslookup nslookup SOURCES nslookup.c toolsock.c toolbudget.c)

# arp reads NETSTATUS_ARP and writes through NETCTRL_ARP_ADD/DELETE, both
# already existed with nothing driving them.  Status-only, so it must never
# start the stack: see the header of arp.c.
aminetxduo_add_tool(tool_arp     arp      NX SOURCES arp.c)

# fetch is config-only in the same sense: it never touches NetX Duo directly.
# It reaches bsdsocket.library and tls.library through their published vectors
# at run time, so ONE binary serves both -DAMINETXDUO_TLS=ON and OFF builds --
# the https: path opens LIBS:tls.library and says something legible when there
# is none.  Nothing here is conditional on the build option, deliberately.
aminetxduo_add_tool(tool_fetch   fetch    SOURCES fetch.c fetchcore.c fetchurl.c toolsock.c toolbudget.c)

# UpdateAmiNetXDuo (#497) fetches the way fetch does, into memory, and checks
# update.manifest's Ed25519 signature with src/crypto68k's portable C, which
# runs on every CPU we ship.  Its SHA-512 is NetX Duo's in the standalone
# mode httpd's SHA-1 below uses.
#
# AMINETXDUO_UPDATE_TEST_KEY=ON builds it knowing only the committed TEST key
# (tests/updater/test-only-update-key-a.pem), which anyone can sign with: for
# the scenario tests, never for a release.  tools/build-release.sh records the
# option and tools/check-release-candidate.sh refuses a candidate built with it.
option(AMINETXDUO_UPDATE_TEST_KEY
    "UpdateAmiNetXDuo accepts only the committed TEST key (scenario tests)" OFF)
# INSTALL hashes with crypto68k's SHA-256, the TLS record path's.
aminetxduo_add_tool(tool_updateaminetxduo UpdateAmiNetXDuo RT
    SOURCES updateaminetxduo.c updcheck.c updinstall.c updkeys.c updsig.c
            updmanifest.c updver.c fetchcore.c fetchurl.c toolsock.c
            toolbudget.c tool_reboot.c
            "${CMAKE_SOURCE_DIR}/src/crypto68k/c68k_25519.c"
            "${CMAKE_SOURCE_DIR}/src/crypto68k/c68k_sha256.c"
            "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_sha5.c")
# The updater runs at boot and has no training counts. rc28's automatic
# inlining at -O2 grew it to 99 KB. Keep explicit inline helpers and -O2.
if(AMINETXDUO_OPT STREQUAL "O2")
    target_compile_options(tool_updateaminetxduo PRIVATE
        "$<$<COMPILE_LANGUAGE:C>:-fno-inline-functions;-fno-inline-small-functions>")
endif()
target_compile_definitions(tool_updateaminetxduo PRIVATE NX_CRYPTO_STANDALONE_ENABLE)
target_include_directories(tool_updateaminetxduo PRIVATE
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_SOURCE_DIR}/src/crypto68k"
    "${AMINETXDUO_NETXDUO}/crypto_libraries/inc")
if(AMINETXDUO_UPDATE_TEST_KEY)
    target_compile_definitions(tool_updateaminetxduo PRIVATE UPD_TEST_KEY)
endif()
# The vendored cast the host test silences in SHA-512, for the same reason.
set_source_files_properties(
    "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_sha5.c"
    PROPERTIES COMPILE_OPTIONS "-Wno-pointer-to-int-cast")

# nc and telnet are config-only in the same sense as fetch, and share
# toolsock.c: bsdsocket.library through its published vectors, including the
# bind/listen/accept half that no client-only command reaches.  Neither needs
# TLS, and neither needs a libc porting shim, which is what makes them
# writable natively rather than ported.
aminetxduo_add_tool(tool_nc      nc       SOURCES nc.c     toolsock.c toolbudget.c)

# NetTrace and NetCapture are config-only in exactly the same sense, and
# deliberately so: they reach the capture path through the eight published
# bpf_* LVOs rather than by linking src/bpf/, because a tool that linked the
# archive would get its OWN copy of the channel table and capture nothing at
# all.
#
# The three files they share are the reason a second capture command was worth
# writing rather than copying: toolbpf.c is the channel (the LVOs, the ioctls,
# the record walk), toolpcap.c is the file format, and bpffilter.c compiles the
# filter that also sets the snap length.  Two copies of a pcap writer is how
# they drift, and the two host tests below only exist because toolpcap.c and
# bpffilter.c are files rather than halves of a command.
#
# NetTrace generates the traffic it records; NetCapture records what other
# programs are doing.  Neither is the other with a flag: NetTrace's arguments
# are its workload's and NetCapture's are the stop conditions and the filter.
aminetxduo_add_tool(tool_nettrace NetTrace
    SOURCES nettrace.c toolsock.c toolbudget.c toolbpf.c toolpcap.c bpffilter.c)
aminetxduo_add_tool(tool_netcapture NetCapture
    SOURCES netcapture.c toolsock.c toolbudget.c toolbpf.c toolpcap.c bpffilter.c)
aminetxduo_add_tool(tool_telnet  telnet   SOURCES telnet.c toolsock.c toolbudget.c)

# traceroute is config-only too, and is the first command here to open a
# SOCK_RAW descriptor, so it reaches the raw half of the ABI the same way it
# reaches every other part of it, through the published vectors.
aminetxduo_add_tool(tool_traceroute traceroute RT SOURCES traceroute.c toolsock.c toolbudget.c)

# tftp and whois are clients and nothing more, so they are config-only in the
# plainest sense: one datagram socket and one stream socket respectively,
# through the published vectors, and no part of the stack linked in.
aminetxduo_add_tool(tool_tftp    tftp     SOURCES tftp.c  toolsock.c toolbudget.c)
aminetxduo_add_tool(tool_whois   whois    SOURCES whois.c toolsock.c toolbudget.c)

# wbgrab is the grab half of a remote framebuffer, and touches no part of the
# network: intuition, graphics and layers, opened at run time like every other
# library here.  Config-only in the plainest sense there is -- it links what
# every command links and nothing else.
aminetxduo_add_tool(tool_wbgrab wbgrab SOURCES wbgrab.c)

# CensusProbe is the guest half of the allocation census, and exists only when
# the census does.  It is not a command anybody installs: it walks the sites an
# ordinary command walks and then provokes the library expunge, which is the
# only moment at which "nothing is outstanding" is a meaningful claim and which
# nothing else in the tree reaches.  src/tools/censusprobe.c says why.
if(AMINETXDUO_ALLOCCENSUS)
    aminetxduo_add_tool(tool_censusprobe CensusProbe
        SOURCES censusprobe.c toolsock.c toolbudget.c)
endif()

# httpd is the first SERVER here, and config-only in the same sense as the
# clients: bsdsocket.library through its published vectors, and no part of the
# stack linked in.  It is the only thing in the tree that holds several
# connections open at once, `nc -l` takes one caller and exits, so it is
# also the only coverage of accept() being called twice on a live listener.
#
# httpstr.c, httppath.c, httprequest.c, httpif.c, httpframe.c and httplock.c are sources of
# their own rather than part of httpd.c because they are the parts that must
# not be wrong, and splitting them is what lets the host tests below compile
# them: httpd.c
# includes tools.h, which reaches tx_api.h and proto/dos.h, and neither builds
# on a host.  One decides which file a request reaches, the second whether it
# may write to it, the third where one request ends and the next begins, the
# fourth who may write to a name somebody else has locked.
# httphead.c is the pass over the request head that fills in what every one of
# those is asked about, and the status a head is refused with; httpxml.c is
# the skimmer that decides what a PROPFIND, PROPPATCH or LOCK body asked for.
# Both were in httpd.c and are split out on the same rule.
# httpfs.c and httpvol.c are the AmigaDOS-facing WebDAV policy.  They are
# separate for the same ownership reason even though their DOS calls make their
# tests guest-side: httpfs receives the server's shared scratch objects instead
# of owning hidden process state, and httpvol never carries a DosList lock out.
#
# httpws.c and httpsha1.c are the WebSocket half, and they are split from each
# other for the reason the four above are split from httpd.c: httpws.c has to
# compile on a host so the frame codec can be tested, and the SHA-1 behind the
# handshake reaches NetX Duo's crypto headers.  httpterm.c is the Shell, which
# is AmigaOS through and through -- DOS packets and a spawned Process -- and is
# tested on the guest.
#
# iperfcore.c and iperfwire.c are the same measurement the `iperf` command
# runs, driven from httpd's own loop a slice at a time so that a user with a
# browser and no Shell can produce a figure.  See the iperf block in httpd.c.
# httpfb.c is the console: the Workbench screen down a WebSocket, behind -C.
# AmigaOS through and through -- LockPubScreen, LockLayers, GetRGB32 -- and so
# is tested on the guest, exactly as httpterm.c is.  What it is NOT is the
# frame encoder: that is src/rfb, portable C99 with no Amiga header in it, and
# it is linked here rather than restated so that the bytes this server puts on
# the wire are the bytes the host bench round-trips.
# httprtg.c is the same console on a graphics card: everything Picasso96 and
# CyberGraphX, kept out of httpfb.c so that the chipset path has no library
# call and no card-shaped branch in it.  It is where the readback routes are
# timed, which is the measurement the whole RTG design turns on.
aminetxduo_add_tool(tool_httpd   httpd    SOURCES httpd.c httpdate.c tooltz.c httpfs.c httpstr.c httpvol.c httppath.c httprequest.c httpif.c
                                          httpframe.c httplock.c httphead.c httpstatus.c
                                          httpiperf.c httpagent.c httpjob.c httppng.c
                                          httpxml.c httpws.c
                                          httpsha1.c httpterm.c httpfb.c clipftxt.c tool_reboot.c
                                          httprtg.c httprtgcvt.c httpzz.c
                                          "${CMAKE_SOURCE_DIR}/src/common/textconv.c"
                                          "${CMAKE_SOURCE_DIR}/src/common/textconv_cs.c"
                                          toolsock.c toolbudget.c
                                          iperfcore.c iperfwire.c
                                          "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_sha1.c"
                                 RT)

target_link_libraries(tool_httpd PRIVATE aminetxduo_rfb)

# httpd is a profiled image of the fat flavour (pgo/README.md): the console
# encoder and the RTG conversion are its hot code.  It writes its counts when
# it exits (AMI_PGO_DUMP() at the end of main()).  After the map option of
# aminetxduo_add_tool(), so that --no-gc-sections wins in a GENERATE build.
# The /shell and /run processes count into the same counters with
# -fprofile-update=single.  On one CPU an increment can be lost only when a
# task switch falls inside it; -fprofile-correction absorbs that.
aminetxduo_pgo_image(tool_httpd httpd)

# httpd's terminal page, beside the binary that serves it.
#
# COPIED, NOT BUILT.  web/shell.html is a COMMITTED artifact: the sources
# it is generated from are TypeScript under web/client/ and the generator is
# tools/web/build.mjs, which needs node.  Nothing in an m68k build may need
# node, so the build takes the committed file as it stands and tools/ci.sh's
# web stage is what proves the two still agree.  Putting it here means a
# staging script can take the page out of the build tree next to httpd rather
# than reaching back into the sources for it.
#
# The .gz beside it is the same artifact and travels the same way: made by
# tools/web/build.mjs on a machine with a compressor, committed, copied.  httpd
# serves it to a browser that asked for gzip and the plain one to a browser
# that did not, so a staging script that took only one of the two would still
# work and would simply be slow.  Both are copied so that neither can be the
# one somebody forgot.
add_custom_command(
    OUTPUT  "${CMAKE_CURRENT_BINARY_DIR}/shell.html"
            "${CMAKE_CURRENT_BINARY_DIR}/shell.html.gz"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html"
            "${CMAKE_CURRENT_BINARY_DIR}/shell.html"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html.gz"
            "${CMAKE_CURRENT_BINARY_DIR}/shell.html.gz"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html"
            "${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html.gz"
    COMMENT "Staging httpd's terminal page")

add_custom_target(tool_httpd_page ALL
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/shell.html"
            "${CMAKE_CURRENT_BINARY_DIR}/shell.html.gz")

add_dependencies(tool_httpd tool_httpd_page)

# httpd's console page, on exactly the rule above: web/console.html is a
# committed artifact generated by tools/web/build-console.mjs from the
# TypeScript under web/client/console/, checked by tools/ci.sh's web stage,
# and copied here so a staging script finds it beside the binary rather than
# reaching back into the sources.  The .gz travels with it for the same reason
# the Shell's does -- httpd picks it up by spelling and there is no compressor
# on the Amiga.
#
# A target of its own rather than two more files on the one above: the two
# pages are separate artifacts with separate builders, and a rule that
# regenerates one when the other moves is a rule that lies about why it ran.
add_custom_command(
    OUTPUT  "${CMAKE_CURRENT_BINARY_DIR}/console.html"
            "${CMAKE_CURRENT_BINARY_DIR}/console.html.gz"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/web/console.html"
            "${CMAKE_CURRENT_BINARY_DIR}/console.html"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/web/console.html.gz"
            "${CMAKE_CURRENT_BINARY_DIR}/console.html.gz"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/web/console.html"
            "${CMAKE_CURRENT_SOURCE_DIR}/web/console.html.gz"
    COMMENT "Staging httpd's console page")

add_custom_target(tool_httpd_console_page ALL
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/console.html"
            "${CMAKE_CURRENT_BINARY_DIR}/console.html.gz")

add_dependencies(tool_httpd tool_httpd_console_page)

# The file manager is the third self-contained page.  It is generated from
# web/client/files/ by tools/web/build-files.mjs, committed so an m68k build
# needs no node, and staged beside httpd with its pre-compressed sibling.
add_custom_command(
    OUTPUT  "${CMAKE_CURRENT_BINARY_DIR}/files.html"
            "${CMAKE_CURRENT_BINARY_DIR}/files.html.gz"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/web/files.html"
            "${CMAKE_CURRENT_BINARY_DIR}/files.html"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/web/files.html.gz"
            "${CMAKE_CURRENT_BINARY_DIR}/files.html.gz"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/web/files.html"
            "${CMAKE_CURRENT_SOURCE_DIR}/web/files.html.gz"
    COMMENT "Staging httpd's file-manager page")

add_custom_target(tool_httpd_files_page ALL
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/files.html"
            "${CMAKE_CURRENT_BINARY_DIR}/files.html.gz")

add_dependencies(tool_httpd tool_httpd_files_page)

# The crypto library in the mode that does not need nx_api.h; see
# src/tools/nx_crypto_port.h for what that mode wants and why the port header
# is ours.  Set on the target rather than globally: NX_CRYPTO_STANDALONE_ENABLE
# is exactly what the TLS build must NOT have.
target_compile_definitions(tool_httpd PRIVATE NX_CRYPTO_STANDALONE_ENABLE)
target_include_directories(tool_httpd PRIVATE
    "${AMINETXDUO_NETXDUO}/crypto_libraries/inc"
    # ZZ9000 console offload: header-only structs and constants from the SDK
    # submodule (data only -- httpzz.c hand-declares the library vectors).
    "${CMAKE_SOURCE_DIR}/third_party/zz9000-sdk/include"
    "${CMAKE_SOURCE_DIR}/third_party/zz9000-sdk/host/include")

# One warning is silenced on the vendored SHA-1 and only on it.  Two lines of
# it cast a pointer to ULONG to check its alignment, in the NX_CRYPTO_METHOD
# entry points nothing here calls; that is exact on m68k, where both are 32
# bits, and is a warning on a 64-bit host.  It is not ours to change -- see
# the HARD RULE about never upstreaming into the NetX Duo fork for what the
# alternative would be -- and the warning must not be turned off for our own
# sources, where the same cast would be a real defect.
set_source_files_properties(
    "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_sha1.c"
    PROPERTIES COMPILE_OPTIONS "-Wno-pointer-to-int-cast")

# iperf measures throughput, and is config-only in the same sense as the other
# clients here: bsdsocket.library through its published vectors and no part of
# the stack linked in.  That is the point rather than a convenience -- the
# figure it prints is the one an application gets, and the same binary runs on
# Roadshow and AmiTCP, so a user who says we are slower than another stack can
# measure both with one tool on their own card.
#
# It does NOT link third_party/netxduo/utility/iperf/nx_iperf.c, for the reason
# sntp.c gives about the vendored SNTP add-on and two more: that file will not
# compile without nx_web_http_server.h and FileX, which this tree does not
# ship, and it binds its sockets on an NX_IP a Shell command's own linked copy
# of NetX Duo does not have.  iperfwire.c reimplements the wire format it
# speaks, which was read off iperf 2.2.1 rather than out of that source.
#
# iperfwire.c is a source of its own for the same reason httppath.c is: it is
# the part that must not be wrong, and keeping it free of AmigaDOS lets the
# host test below compile it.
aminetxduo_add_tool(tool_iperf   iperf    SOURCES iperf.c iperfcore.c
                                          iperfwire.c toolsock.c toolbudget.c
                                 RT)

# paysum is iperf's content-verifying sibling: iperf proves how many bytes
# crossed, paysum proves they were the RIGHT bytes.  The receive path computes
# its checksum in the same pass that places the bytes, so a placement bug is
# certified by its own sum and only content can convict it.  The pattern and
# the CRC are reimplemented in tests/tools/paypeer.py, and
# tests/tools/run-payverify.sh compares the two ends line by line.
aminetxduo_add_tool(tool_paysum  paysum   SOURCES paysum.c toolsock.c
                                          toolbudget.c)

# sntp is config-only in the same sense as fetch: it reaches bsdsocket.library
# through its published vectors and sets the machine's clock through
# timer.device and battclock.resource.  It does NOT link the vendored NetX Duo
# SNTP add-on, and the comment at the top of sntp.c says why, the short
# version is that the add-on wants a running ThreadX, and a Shell command's
# copy of ThreadX is not the one the stack is using.
aminetxduo_add_tool(tool_sntp    sntp     SOURCES sntp.c tooltz.c toolsock.c
                                          toolbudget.c)

# ShowNetServices browses for mDNS services.  Config-only: it starts and stops
# the browse through NETCTRL_MDNS_BROWSE and reads the answers through
# NETSTATUS_SERVICES, and never touches an NX_IP, the collection window is a
# Delay() on its own task, which is the whole reason it does not need one.
aminetxduo_add_tool(tool_shownetservices ShowNetServices
    SOURCES shownetservices.c)

# tool_events.c is here and not in TOOLS_COMMON_SOURCES for tool_devdiag.c's
# reason: it is a table of sentences, and the only command that prints one
# should be the only command that carries them.
aminetxduo_add_tool(tool_shownetstatus ShowNetStatus NX
    SOURCES shownetstatus.c tool_events.c tool_passive.c ${TOOLS_DEVDIAG})
# Fat LTO can partition the version tag away from all live literals.
# Keep it as a linker root even when that partition has no other users.
target_link_options(tool_shownetstatus PRIVATE "-Wl,-u,_shownetstatus_version_tag")
aminetxduo_add_tool(tool_netstat       netstat       NX SOURCES netstat.c)
# ping is config-only now, and that is the fix rather than a tidy-up: it used
# to link its own ThreadX and NetX Duo and call nx_icmp_ping() on an NX_IP that
# no shipped build ever had.  It sends its own ICMP echo over a SOCK_RAW
# descriptor through the published vectors, exactly as traceroute does.
aminetxduo_add_tool(tool_ping          ping          SOURCES ping.c toolsock.c toolbudget.c)

# ---------------------------------------------------------------- smoke ---
#
# Driver for tools/amiberry-run.sh, which runs exactly one executable with no
# arguments.  ToolsSmoke runs the real tools through SystemTagList() and
# leaves their output in DH0:tools.txt, which the harness prints back.
#
#   cmake --build build/cm --parallel --target tools_smoke
#   ./tools/amiberry-run.sh -t 120 build/cm/src/tools/ToolsSmoke \
#       build/cm/src/tools/AddNetInterface build/cm/src/tools/Online \
#       build/cm/src/tools/Offline build/cm/src/tools/ShowNetStatus \
#       build/cm/src/tools/ping build/cm/src/tools/netstat \
#       build/cm/src/tools/host src/tools/testdata/Devs

add_executable(tool_smoke toolssmoke.c)
target_include_directories(tool_smoke PRIVATE ${AMINETXDUO_CORE_INCLUDES})
if(AMIGA_NDK_INCLUDE)
    target_include_directories(tool_smoke PRIVATE "${AMIGA_NDK_INCLUDE}")
endif()
target_compile_options(tool_smoke PRIVATE ${TOOLS_WARNINGS} ${TOOLS_OPTIMISE})
# A map, so tools/check-rt-helpers.sh can read this one too.  It does not ship,
# but it is built by the same directory and an unmapped image there is a hole.
target_link_options(tool_smoke PRIVATE
    "-Wl,-Map=$<TARGET_FILE_DIR:tool_smoke>/ToolsSmoke.map")
set_target_properties(tool_smoke PROPERTIES OUTPUT_NAME "ToolsSmoke")

# ------------------------------------------------------- the LVO stubs ---
#
# toolsock.c enters bsdsocket.library with its arguments in local register
# variables, and a call made after one of them is set clobbers the earlier
# ones.  Compiled here at -O0 and disassembled, because -Os inlines the only
# helper involved and hides it, see cmake/check-lvo-stub-registers.cmake.
#
# A target of its own rather than a POST_BUILD on a command: the check wants
# the file at an optimisation level no command is built at, and running it once
# is enough for the nine commands that share the file.
if(CMAKE_CROSSCOMPILING)
    add_custom_target(tool_lvo_stub_check ALL
        COMMAND "${CMAKE_COMMAND}"
                "-DCC=${CMAKE_C_COMPILER}"
                "-DCFLAGS=${CMAKE_C_FLAGS} -I$<JOIN:$<TARGET_PROPERTY:tool_ping,INCLUDE_DIRECTORIES>, -I>"
                "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/toolsock.c"
                "-DOBJDUMP=${CMAKE_OBJDUMP}"
                "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/lvo-check"
                -P "${CMAKE_SOURCE_DIR}/cmake/check-lvo-stub-registers.cmake"
        COMMENT "toolsock.c enters the library with its own arguments"
        VERBATIM)
endif()

add_custom_target(tools ALL)
add_dependencies(tools
    tool_addnetinterface tool_installsamefile tool_installnetprobe tool_installwifi
    tool_checknetconfig tool_checknetdevice tool_statusreport tool_netdevstats
    tool_addnetroute tool_deletenetroute
    tool_getnetstatus tool_netshutdown tool_syncreboot tool_removenetinterface
    tool_configurenetinterface
    tool_netsetup tool_netprefs tool_netswitch tool_netmeter tool_netenv tool_netwireless tool_netwirelessprefs
    tool_online tool_offline tool_host tool_hostname
    tool_fetch tool_updateaminetxduo tool_nc tool_telnet tool_nettrace tool_netcapture
    tool_traceroute tool_nslookup tool_arp
    tool_tftp tool_whois tool_httpd tool_iperf
    tool_sntp tool_shownetservices
    tool_shownetstatus tool_netstat tool_ping tool_smoke tool_wbgrab)
if(CMAKE_CROSSCOMPILING)
    add_dependencies(tools tool_lvo_stub_check)
endif()

# ------------------------------------------------- the netdb free check ---
#
# ami_netdb_load() puts 12,616 bytes into statics that outlive the process, and
# AmigaOS reclaims nothing at exit, so a command that can reach it and does not
# link ami_netdb_free() costs the machine that much every time it is run.  The
# rule was held by hand in eight places and `hostname` broke it inside a week,
# by ADDING a caller rather than by removing a free.
#
# After all the tools, because it reads their linker maps: --gc-sections means
# a map names ami_netdb_load only when something in that command can actually
# get there, so this asks what was linked rather than what was written.
if(CMAKE_CROSSCOMPILING)
    add_custom_target(tool_netdb_free_check ALL
        COMMAND "${CMAKE_SOURCE_DIR}/tools/check-netdb-free.sh"
                "${CMAKE_BINARY_DIR}"
        COMMENT "every command that can load the netdb also frees it"
        VERBATIM)
    add_dependencies(tool_netdb_free_check tools)
endif()

# ------------------------------------------------ the config free check ---
#
# The same debt, one struct along.  ami_config_load() allocates the interface
# list -- 404 bytes per interface DEVS:NetInterfaces describes -- and until the
# definition ceiling was lifted it allocated nothing, so not one of its six
# callers had a free and all six became leaks in the commit that made the list
# unlimited.  A rule that was created retroactively for existing callers is
# exactly the kind the next caller will not know about.
if(CMAKE_CROSSCOMPILING)
    add_custom_target(tool_config_free_check ALL
        COMMAND "${CMAKE_SOURCE_DIR}/tools/check-config-free.sh"
                "${CMAKE_BINARY_DIR}"
        COMMENT "every command that loads the configuration also frees it"
        VERBATIM)
    add_dependencies(tool_config_free_check tools)
endif()

# --------------------------------------------------------------- host tests --
#
# Host only: httppath.c, httpif.c and fetchurl.c are the files here free of
# AmigaDOS calls, and the ones whose mistakes a reviewer cannot be relied on to
# see.  One decides which file a request reaches, the second whether the
# request may have it, the third where a redirect goes, and an If: evaluator
# that always says yes reads exactly like one that works, as does a resolver
# that turns "about.html" into a host name.
#
#   cc -std=c11 -Wall -Wextra -Isrc/tools -Iinclude \
#      src/tools/test/test_httppath.c src/tools/httppath.c \
#      src/common/textconv.c -o test_httppath
#   cc -std=c11 -Wall -Wextra -Isrc/tools \
#      src/tools/test/test_httpif.c src/tools/httpif.c -o test_httpif
#   cc -std=c11 -Wall -Wextra -Isrc/tools \
#      src/tools/test/test_fetchurl.c src/tools/fetchurl.c -o test_fetchurl
#
# No target_link_libraries: every library target here reaches AmigaOS code
# that does not build on a host, which is why the sources are named directly
# (src/mbuf/CMakeLists.txt and tests/fuzz/CMakeLists.txt say the same).
if(NOT CMAKE_CROSSCOMPILING)
    add_executable(test_httppath
        test/test_httppath.c
        httppath.c
        "${CMAKE_SOURCE_DIR}/src/common/textconv.c")

    target_include_directories(test_httppath PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/include")

    target_compile_options(test_httppath PRIVATE -Wall -Wextra)
    set_target_properties(test_httppath PROPERTIES C_STANDARD 11)

    add_executable(test_httpif
        test/test_httpif.c
        httpif.c)

    target_include_directories(test_httpif PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_httpif PRIVATE -Wall -Wextra)
    set_target_properties(test_httpif PROPERTIES C_STANDARD 11)

    add_executable(test_httprequest
        test/test_httprequest.c
        httprequest.c)

    target_include_directories(test_httprequest PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_httprequest PRIVATE -Wall -Wextra)
    set_target_properties(test_httprequest PROPERTIES C_STANDARD 11)

    # The ReadArgs templates of every command, against the enums that index
    # them, against what the code does with each slot, and against the guide
    # that ships them to the user.  Parses the sources rather than compiling
    # them: they reach proto/dos.h, and none of what it catches is anything a
    # compiler sees.
    #
    # Four groups, one ctest case each, selected by argv[1].
    add_executable(test_argtemplates
        test/test_argtemplates.c)

    target_compile_definitions(test_argtemplates PRIVATE
        AMINETXDUO_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
        _GNU_SOURCE)

    target_compile_options(test_argtemplates PRIVATE -Wall -Wextra)
    set_target_properties(test_argtemplates PROPERTIES C_STANDARD 11)

    # A refusal that does not say why.  Same technique and the same reason:
    # an empty `case ROUTE_ENOSYS: break;` compiles, and a message that lost
    # its second half is a shorter string.  The file's header names the three
    # that 4d9791be left behind.
    # The AmigaDOS Command Reference: QUIET's return code, and every
    # REFERENCE_TEMPLATE a command carries against its TEMPLATE.
    add_executable(test_refcompat
        test/test_refcompat.c)

    target_compile_definitions(test_refcompat PRIVATE
        AMINETXDUO_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
        _GNU_SOURCE)

    target_include_directories(test_refcompat PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_refcompat PRIVATE -Wall -Wextra)
    set_target_properties(test_refcompat PROPERTIES C_STANDARD 11)

    add_executable(test_refusals
        test/test_refusals.c)

    target_compile_definitions(test_refusals PRIVATE
        AMINETXDUO_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
        _GNU_SOURCE)

    target_compile_options(test_refusals PRIVATE -Wall -Wextra)
    set_target_properties(test_refusals PROPERTIES C_STANDARD 11)

    # Which packet of a console session may be answered, and the order the
    # source has to be in for the first one to be.  Same technique: httpterm.c
    # is DOS packets and a spawned Process and compiles nowhere but the target.
    add_executable(test_httpterm
        test/test_httpterm.c)

    target_compile_definitions(test_httpterm PRIVATE
        AMINETXDUO_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

    # httpterm_owner.h is the decision itself, in plain pointers, so the three
    # callers can be run here rather than only parsed for.
    target_include_directories(test_httpterm PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_httpterm PRIVATE -Wall -Wextra)
    set_target_properties(test_httpterm PROPERTIES C_STANDARD 11)

    add_executable(test_httplock
        test/test_httplock.c
        httplock.c
        httppath.c
        "${CMAKE_SOURCE_DIR}/src/common/textconv.c")

    target_include_directories(test_httplock PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/include")

    target_compile_options(test_httplock PRIVATE -Wall -Wextra)
    set_target_properties(test_httplock PROPERTIES C_STANDARD 11)

    add_executable(test_httphead
        test/test_httphead.c
        httphead.c
        httpframe.c
        httprequest.c)

    target_include_directories(test_httphead PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_httphead PRIVATE -Wall -Wextra)
    set_target_properties(test_httphead PROPERTIES C_STANDARD 11)

    add_executable(test_httpstatus
        test/test_httpstatus.c
        httpstatus.c)

    target_include_directories(test_httpstatus PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_httpstatus PRIVATE -Wall -Wextra)
    set_target_properties(test_httpstatus PROPERTIES C_STANDARD 11)

    add_executable(test_httpiperf
        test/test_httpiperf.c
        httpiperf.c
        httprequest.c)

    target_include_directories(test_httpiperf PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_httpiperf PRIVATE -Wall -Wextra)
    set_target_properties(test_httpiperf PROPERTIES C_STANDARD 11)

    add_executable(test_httppng
        test/test_httppng.c
        httppng.c)

    target_include_directories(test_httppng PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_httppng PRIVATE -Wall -Wextra)
    set_target_properties(test_httppng PROPERTIES C_STANDARD 11)

    # The console's card-to-wire pixel conversion against a per-pixel
    # reference: every format, alignment and row length, byte for byte.
    add_executable(test_httprtgcvt
        test/test_httprtgcvt.c
        httprtgcvt.c)

    target_include_directories(test_httprtgcvt PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_httprtgcvt PRIVATE -Wall -Wextra)
    set_target_properties(test_httprtgcvt PROPERTIES C_STANDARD 11)

    add_executable(test_httpagent
        test/test_httpagent.c
        httpagent.c)

    target_include_directories(test_httpagent PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_httpagent PRIVATE -Wall -Wextra)
    set_target_properties(test_httpagent PROPERTIES C_STANDARD 11)

    add_executable(test_httpxml
        test/test_httpxml.c
        httpxml.c
        httppath.c
        "${CMAKE_SOURCE_DIR}/src/common/textconv.c")

    target_include_directories(test_httpxml PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/include")

    target_compile_options(test_httpxml PRIVATE -Wall -Wextra)
    set_target_properties(test_httpxml PROPERTIES C_STANDARD 11)

    add_executable(test_fetchurl
        test/test_fetchurl.c
        fetchurl.c)

    # How a connect timeout is divided over the addresses of one name.  Its
    # own source for the same reason fetchurl.c is: nothing about a schedule
    # of seconds shows up on the wire, so the ceilings have to be asserted
    # somewhere rather than reasoned about in review.
    add_executable(test_toolbudget
        test/test_toolbudget.c
        toolbudget.c)

    target_include_directories(test_toolbudget PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_toolbudget PRIVATE -Wall -Wextra)
    set_target_properties(test_toolbudget PROPERTIES C_STANDARD 11)

    # NetPrefs edits files users also edit by hand.  The GUI owns a small set
    # of keys, and this test proves every unknown line and comment survives;
    # it also covers Roadshow's wildcard startup spelling.
    add_executable(test_netprefs_text
        test/test_netprefs_text.c
        netprefs_text.c)
    target_include_directories(test_netprefs_text PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(test_netprefs_text PRIVATE -Wall -Wextra)
    set_target_properties(test_netprefs_text PROPERTIES C_STANDARD 11)

    # The console's clipboard: UTF-8 and ISO-8859-1 both ways, line endings,
    # and the FORM FTXT it writes and reads.
    add_executable(test_clipftxt
        test/test_clipftxt.c
        clipftxt.c
        "${CMAKE_SOURCE_DIR}/src/common/textconv.c")
    target_include_directories(test_clipftxt PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/include")
    target_compile_options(test_clipftxt PRIVATE -Wall -Wextra)
    set_target_properties(test_clipftxt PROPERTIES C_STANDARD 11)

    # Configuration projection, withdrawal and change-only ENV publication.
    add_executable(test_netenv test/test_netenv.c netenv_model.c)
    target_include_directories(test_netenv PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_BINARY_DIR}/include")
    target_compile_options(test_netenv PRIVATE -Wall -Wextra)
    set_target_properties(test_netenv PROPERTIES C_STANDARD 11)

    # NetMeter's rate and total text, the delta of a byte count kept in two
    # 32-bit halves across its carry, the bar scale, and the Shell window
    # frame and input (netmeter_tui.c).
    add_executable(test_netmeter_fmt
        test/test_netmeter_fmt.c
        netmeter_fmt.c
        netmeter_tui.c)
    target_include_directories(test_netmeter_fmt PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(test_netmeter_fmt PRIVATE -Wall -Wextra)
    set_target_properties(test_netmeter_fmt PROPERTIES C_STANDARD 11)

    # InstallNetProbe's PC Card decision: NE2000 by anxnet.device's rule, less
    # the 802.11 cards.
    add_executable(test_netprobe_card
        test/test_netprobe_card.c
        netprobe_card.c)
    target_include_directories(test_netprobe_card PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(test_netprobe_card PRIVATE -Wall -Wextra)
    set_target_properties(test_netprobe_card PROPERTIES C_STANDARD 11)

    # A kept interface file's DEVICE line follows the AmiNetXDuo: assign
    # (InstallSameFile DEVICES): only our drivers in this drawer move.
    add_executable(test_devicehome
        test/test_devicehome.c
        devicehome.c)
    target_include_directories(test_devicehome PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(test_devicehome PRIVATE -Wall -Wextra)
    set_target_properties(test_devicehome PROPERTIES C_STANDARD 11)

    # NetPrefs lays itself out from the gadget font's metrics.  Every page at
    # topaz 8, 11, a proportional 13 and a wide 15 keeps labels off borders
    # and gadgets apart; a font too wide for 640 reports that it does not fit.
    add_executable(test_netprefs_layout
        test/test_netprefs_layout.c
        netprefs_layout.c)
    target_include_directories(test_netprefs_layout PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(test_netprefs_layout PRIVATE -Wall -Wextra)
    set_target_properties(test_netprefs_layout PROPERTIES C_STANDARD 11)

    # NetWireless edits WirelessManager's Wireless.prefs, which users also
    # edit by hand: an unchanged save is byte for byte, an edit touches only
    # its lines.  The interface file's DEVICE and UNIT come from the same
    # module.
    add_executable(test_netwireless_prefs
        test/test_netwireless_prefs.c
        netwireless_prefs.c)
    target_include_directories(test_netwireless_prefs PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(test_netwireless_prefs PRIVATE -Wall -Wextra)
    set_target_properties(test_netwireless_prefs PROPERTIES C_STANDARD 11)

    # The WPA key against IEEE 802.11i Annex H.4, over the vendored SHA-1
    # itself: a wrong key looks exactly like a right one.
    add_executable(test_netwireless_key
        test/test_netwireless_key.c
        netwireless_key.c
        "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_sha1.c")
    target_include_directories(test_netwireless_key PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/include"
        "${AMINETXDUO_NETXDUO}/crypto_libraries/inc")
    target_compile_definitions(test_netwireless_key PRIVATE
        NX_CRYPTO_STANDALONE_ENABLE)
    target_compile_options(test_netwireless_key PRIVATE -Wall -Wextra)
    set_target_properties(test_netwireless_key PROPERTIES C_STANDARD 11)

    # Security labels from element layouts, the bar thresholds, and the
    # AppIcon's bar picture as Image planes.
    add_executable(test_netwireless_sig
        test/test_netwireless_sig.c
        netwireless_sig.c)
    target_include_directories(test_netwireless_sig PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(test_netwireless_sig PRIVATE -Wall -Wextra)
    set_target_properties(test_netwireless_sig PROPERTIES C_STANDARD 11)

    # NetWirelessPrefs' three windows at four fonts, and the hidden
    # passphrase's edit arithmetic.
    add_executable(test_netwireless_layout
        test/test_netwireless_layout.c
        netwireless_layout.c)
    target_include_directories(test_netwireless_layout PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(test_netwireless_layout PRIVATE -Wall -Wextra)
    set_target_properties(test_netwireless_layout PROPERTIES C_STANDARD 11)

    target_include_directories(test_fetchurl PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_fetchurl PRIVATE -Wall -Wextra)
    set_target_properties(test_fetchurl PROPERTIES C_STANDARD 11)

    # The updater's version order, manifest parser and signature check.
    # Host-side because each one decides whether a machine installs
    # something, and none of it shows a mistake on the wire.
    add_executable(test_updver
        test/test_updver.c
        updver.c)

    add_executable(test_updmanifest
        test/test_updmanifest.c
        updmanifest.c
        updver.c)

    # updsig.c binds NetX Duo's SHA-512 the way test_crypto68k_25519 does.
    add_executable(test_updsig
        test/test_updsig.c
        updsig.c
        updmanifest.c
        updver.c
        "${CMAKE_SOURCE_DIR}/src/crypto68k/c68k_25519.c"
        "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_sha5.c"
        "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_initialize.c")

    target_include_directories(test_updsig PRIVATE
        "${CMAKE_SOURCE_DIR}/tests/crypto68k/host/shim"
        "${CMAKE_SOURCE_DIR}/include"
        "${CMAKE_SOURCE_DIR}/src/crypto68k"
        "${AMINETXDUO_NETXDUO}/crypto_libraries/inc")

    target_compile_definitions(test_updsig PRIVATE
        NX_CRYPTO_STANDALONE_ENABLE)

    # The same vendored cast as nx_crypto_sha1.c above, in SHA-512.
    set_source_files_properties(
        "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_sha5.c"
        PROPERTIES COMPILE_OPTIONS "-Wno-pointer-to-int-cast")

    # CHECK's decisions: the settings file, the flavour, the URLs, the date
    # and the verdict over signed manifests.
    add_executable(test_updcheck
        test/test_updcheck.c
        test/test_updprefs_file.c
        updcheck.c
        updsig.c
        updmanifest.c
        updver.c
        "${CMAKE_SOURCE_DIR}/src/crypto68k/c68k_25519.c"
        "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_sha5.c"
        "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_initialize.c")

    target_include_directories(test_updcheck PRIVATE
        "${CMAKE_SOURCE_DIR}/tests/crypto68k/host/shim"
        "${CMAKE_SOURCE_DIR}/include"
        "${CMAKE_SOURCE_DIR}/src/crypto68k"
        "${AMINETXDUO_NETXDUO}/crypto_libraries/inc")

    target_compile_definitions(test_updcheck PRIVATE
        NX_CRYPTO_STANDALONE_ENABLE)

    # INSTALL's decisions: the receipt, the three-way selection, the
    # container headers, the journal, and the swap cut after every step;
    # BOOT's and CONFIRM's: the rollback and the commit cut after every
    # step, the state and the record.
    add_executable(test_updinstall
        test/test_updinstall.c
        updinstall.c
        updmanifest.c
        updver.c)

    # Which keys a build holds (test_updkeys: the release build, which must
    # refuse the TEST key; test_updkeys_testkey: the scenario build), and
    # updverify, the host check release.yml runs on the signed manifest
    # before it is published (tools/verify-update-manifest.sh).  All three
    # link the updkeys.c and updsig.c the Amiga tool links.
    foreach(_upd test_updkeys test_updkeys_testkey updverify)
        if(_upd STREQUAL "updverify")
            set(_main updverify.c)
        else()
            set(_main test/test_updkeys.c)
        endif()
        add_executable(${_upd}
            ${_main}
            updkeys.c
            updsig.c
            updmanifest.c
            updver.c
            "${CMAKE_SOURCE_DIR}/src/crypto68k/c68k_25519.c"
            "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_sha5.c"
            "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_initialize.c")
        target_include_directories(${_upd} PRIVATE
            "${CMAKE_SOURCE_DIR}/tests/crypto68k/host/shim"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_SOURCE_DIR}/src/crypto68k"
            "${AMINETXDUO_NETXDUO}/crypto_libraries/inc")
        target_compile_definitions(${_upd} PRIVATE
            NX_CRYPTO_STANDALONE_ENABLE)
    endforeach()
    target_compile_definitions(test_updkeys_testkey PRIVATE UPD_TEST_KEY)

    foreach(_upd test_updver test_updmanifest test_updsig test_updcheck
                 test_updinstall test_updkeys test_updkeys_testkey updverify)
        target_include_directories(${_upd} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}")
        target_compile_options(${_upd} PRIVATE -Wall -Wextra)
        set_target_properties(${_upd} PROPERTIES C_STANDARD 11)
    endforeach()

    # The iperf 2 wire format.  Host-side because that is where the numbers
    # captured off iperf 2.2.1 can be asserted against the encoder, and
    # because unsigned long is 64 bits here and 32 on the target: the sign of
    # a datagram id and the carry out of the byte counter were both wrong
    # until this compiled them the other way.
    # paysum's per-connection verdict: a receive with LEN moves exactly LEN (F-174).
    add_executable(test_payverdict test/test_payverdict.c)
    target_include_directories(test_payverdict PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(test_payverdict PRIVATE -Wall -Wextra)
    add_test(NAME paysum_verdict COMMAND test_payverdict)

    # nslookup's TXT join counts what does not fit instead of dropping it (F-171).
    add_executable(test_nsltxt test/test_nsltxt.c)
    target_include_directories(test_nsltxt PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(test_nsltxt PRIVATE -Wall -Wextra)
    add_test(NAME nslookup_txt COMMAND test_nsltxt)

    # AddNetInterface holds a Wi-Fi interface back until the card has joined
    # (GitHub #457).
    add_executable(test_addiflink test/test_addiflink.c)
    target_include_directories(test_addiflink PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(test_addiflink PRIVATE -Wall -Wextra)
    add_test(NAME addif_link COMMAND test_addiflink)

    # Online/Offline: a driver name without UNIT finds its only interface (F-172),
    # and Offline is done only once the device is offline too (STATE=DOWN).
    add_executable(test_onoffpick test/test_onoffpick.c)
    target_include_directories(test_onoffpick PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(test_onoffpick PRIVATE -Wall -Wextra)
    add_test(NAME onoff_pick COMMAND test_onoffpick)

    # DeleteNetRoute finds a static /0 by 0.0.0.0, and an explicit mask only
    # by an exact static row (F-133).
    add_executable(test_routematch test/test_routematch.c)
    target_include_directories(test_routematch PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/include"
        "${CMAKE_SOURCE_DIR}/src/config/test/shim")
    target_compile_options(test_routematch PRIVATE -Wall -Wextra)
    add_test(NAME route_match COMMAND test_routematch)

    # nslookup's TIMEOUT split into 200 ms slices over three attempts (F-170).
    add_executable(test_nslbudget test/test_nslbudget.c)
    target_include_directories(test_nslbudget PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(test_nslbudget PRIVATE -Wall -Wextra)
    add_test(NAME nslookup_budget COMMAND test_nslbudget)

    # The zone sntp and httpd take from Locale, never saved, east and west.
    add_executable(test_tooltz test/test_tooltz.c tooltz.c)
    target_include_directories(test_tooltz PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_options(test_tooltz PRIVATE -Wall -Wextra)
    add_test(NAME tooltz_locale_zone COMMAND test_tooltz)

    add_executable(test_iperfwire
        test/test_iperfwire.c
        iperfwire.c)

    target_include_directories(test_iperfwire PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_iperfwire PRIVATE -Wall -Wextra)
    set_target_properties(test_iperfwire PROPERTIES C_STANDARD 11)

    add_executable(test_httpframe
        test/test_httpframe.c
        httpframe.c)

    target_include_directories(test_httpframe PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_httpframe PRIVATE -Wall -Wextra)
    set_target_properties(test_httpframe PROPERTIES C_STANDARD 11)

    # RFC 6455's own handshake pair and frames.  The vendored SHA-1 is
    # compiled in here too rather than stubbed: an accept computed over a
    # different hash is 28 characters of base64 and looks exactly like a
    # correct one until a browser refuses it.
    add_executable(test_httpws
        test/test_httpws.c
        httpws.c
        httpsha1.c
        "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_sha1.c")

    target_include_directories(test_httpws PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/include"
        "${AMINETXDUO_NETXDUO}/crypto_libraries/inc")

    target_compile_definitions(test_httpws PRIVATE NX_CRYPTO_STANDALONE_ENABLE)
    target_compile_options(test_httpws PRIVATE -Wall -Wextra)
    set_target_properties(test_httpws PROPERTIES C_STANDARD 11)

    set_source_files_properties(
        "${AMINETXDUO_NETXDUO}/crypto_libraries/src/nx_crypto_sha1.c"
        PROPERTIES COMPILE_OPTIONS "")

    # The pcap file format.  Host-side because that is where the bytes can be
    # asserted: a wrong magic or a snap length below a record's own capture
    # length is a file that opens and is nonsense, or that tcpdump stops
    # reading part-way through, and neither shows on the machine that wrote it.
    # A counter that reaches no command reaches nobody. Reads the two
    # commands' source for test_refusals.c's reason: both are ReadArgs and
    # dos.library and compile nowhere but the target, and the halves these
    # rows are about are that the command ASKS and that it PRINTS.
    add_executable(test_leasesurface
        test/test_leasesurface.c)

    target_compile_definitions(test_leasesurface PRIVATE
        AMINETXDUO_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

    target_compile_options(test_leasesurface PRIVATE -Wall -Wextra)
    set_target_properties(test_leasesurface PROPERTIES C_STANDARD 11)

    # tool_routes6 keeps a failed NETSTATUS_ROUTES6 selector apart from an
    # empty table, so arp does not assert off-link without route data (F-202).
    add_executable(test_netstatus_selectors
        test/test_netstatus_selectors.c)

    target_compile_definitions(test_netstatus_selectors PRIVATE
        AMINETXDUO_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

    target_compile_options(test_netstatus_selectors PRIVATE -Wall -Wextra)
    set_target_properties(test_netstatus_selectors PROPERTIES C_STANDARD 11)

    # traceroute caps WAIT at the signed half-range and reads a 64-bit EClock
    # delta, so the deadline and its wrap-safe comparison hold (F-204).  The
    # clock is exercised verbatim: extract_tr_clock.py pulls tr_now() and
    # tr_clock_open() out of traceroute.c into a generated .inc, and the test
    # compiles those real functions against a stubbed ReadEClock, so it never
    # re-types the arithmetic it is proving.  Only the host test needs the .inc
    # and a host build can run Python, so it is regenerated at build time --
    # unlike the httpd pages, which are committed because an m68k build must
    # not need the generator.
    find_package(Python3 COMPONENTS Interpreter REQUIRED)

    add_custom_command(
        OUTPUT  "${CMAKE_CURRENT_BINARY_DIR}/tr_clock.inc"
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/extract_tr_clock.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/traceroute.c"
                "${CMAKE_CURRENT_BINARY_DIR}/tr_clock.inc"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/traceroute.c"
                "${CMAKE_CURRENT_SOURCE_DIR}/test/extract_tr_clock.py"
        COMMENT "Extracting traceroute's EClock block for the host test")

    add_executable(test_traceroute_wait
        test/test_traceroute_wait.c
        "${CMAKE_CURRENT_BINARY_DIR}/tr_clock.inc")

    target_include_directories(test_traceroute_wait PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}")

    target_compile_definitions(test_traceroute_wait PRIVATE
        AMINETXDUO_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

    target_compile_options(test_traceroute_wait PRIVATE -Wall -Wextra)
    set_target_properties(test_traceroute_wait PROPERTIES C_STANDARD 11)

    add_executable(test_toolpcap
        test/test_toolpcap.c
        toolpcap.c)

    target_include_directories(test_toolpcap PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")

    target_compile_options(test_toolpcap PRIVATE -Wall -Wextra)
    set_target_properties(test_toolpcap PROPERTIES C_STANDARD 11)

    # NetCapture's filter compiler, run through the REAL interpreter and the
    # real validator: src/bpf/bpf_filter.c and src/bpf/bpf_validate.c are free
    # of AmigaOS calls and build here against the replica layout, so the
    # programs are executed by the same code that will execute them on the
    # machine.  A second interpreter written for a test agrees with the
    # compiler and with nothing else.
    add_executable(test_bpffilter
        test/test_bpffilter.c
        bpffilter.c
        "${CMAKE_SOURCE_DIR}/src/bpf/bpf_filter.c"
        "${CMAKE_SOURCE_DIR}/src/bpf/bpf_validate.c")

    target_include_directories(test_bpffilter PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/include"
        "${CMAKE_SOURCE_DIR}/src/bpf"
        "${CMAKE_SOURCE_DIR}/src/config/test/shim")

    target_compile_definitions(test_bpffilter PRIVATE AMI_BPF_REPLICA)
    target_compile_options(test_bpffilter PRIVATE -Wall -Wextra)
    set_target_properties(test_bpffilter PROPERTIES C_STANDARD 11)

    # CreateAmiNetXDuoStatusReport's allowlist, run against an interface file
    # full of secrets and addresses, through the configuration layer's own
    # tokenizer; and its sources, read for any call that opens something.
    add_executable(test_statusreport
        test/test_statusreport.c
        statusreport_text.c
        "${CMAKE_SOURCE_DIR}/src/config/config_text.c")

    target_include_directories(test_statusreport PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/include"
        "${CMAKE_SOURCE_DIR}/src/config"
        "${CMAKE_SOURCE_DIR}/src/config/test/shim")

    target_compile_definitions(test_statusreport PRIVATE
        AMINETXDUO_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    target_compile_options(test_statusreport PRIVATE -Wall -Wextra)
    set_target_properties(test_statusreport PROPERTIES C_STANDARD 11)

    # The name a driver file gives itself, which AddNetInterface compares with
    # the file name when an open fails.
    add_executable(test_romtag test/test_romtag.c romtag.c)
    target_include_directories(test_romtag PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/src/config/test/shim")
    target_compile_options(test_romtag PRIVATE -Wall -Wextra)
    set_target_properties(test_romtag PROPERTIES C_STANDARD 11)

    # What loading bsdsocket.library takes, and whether that is why the open
    # failed (#55).
    add_executable(test_libfit test/test_libfit.c libfit.c)
    target_include_directories(test_libfit PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/src/config/test/shim")
    target_compile_options(test_libfit PRIVATE -Wall -Wextra)
    set_target_properties(test_libfit PROPERTIES C_STANDARD 11)

    include(CTest)
    add_test(NAME romtag_name COMMAND test_romtag)
    add_test(NAME libfit_decision COMMAND test_libfit)
    add_test(NAME httpws_rfc6455 COMMAND test_httpws)
    add_test(NAME httppath_escapes COMMAND test_httppath)
    add_test(NAME httprequest_values COMMAND test_httprequest)
    add_test(NAME httpif_conditions COMMAND test_httpif)
    add_test(NAME fetchurl_rfc3986 COMMAND test_fetchurl)
    add_test(NAME updver_order COMMAND test_updver)
    add_test(NAME updmanifest_refusals COMMAND test_updmanifest)
    add_test(NAME updsig_ed25519 COMMAND test_updsig)
    add_test(NAME updcheck_verdict COMMAND test_updcheck)
    add_test(NAME updinstall_select COMMAND test_updinstall select)
    add_test(NAME updinstall_journal COMMAND test_updinstall journal)
    add_test(NAME updinstall_trial COMMAND test_updinstall trial)
    add_test(NAME updkeys_release COMMAND test_updkeys)
    add_test(NAME updkeys_testkey COMMAND test_updkeys_testkey)
    # A manifest signed by the committed TEST key: the release verifier
    # refuses it at the signature.
    add_test(NAME updverify_refuses_test_key
        COMMAND updverify
            "${CMAKE_CURRENT_SOURCE_DIR}/test/updverify-testkey.manifest"
            "${CMAKE_CURRENT_SOURCE_DIR}/test/updverify-testkey.manifest.sig")
    set_tests_properties(updverify_refuses_test_key PROPERTIES
        PASS_REGULAR_EXPRESSION "^update_verify=FAIL step=signature ")
    # One byte over what CHECK takes (updcheck.h): refused before the
    # signature, as the tool refuses it at the download.
    string(REPEAT "x" 1025 _upd_long_sig)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/updverify-long.sig" "${_upd_long_sig}")
    string(REPEAT "x" 65537 _upd_long_manifest)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/updverify-long.manifest" "${_upd_long_manifest}")
    add_test(NAME updverify_refuses_long_sig
        COMMAND updverify
            "${CMAKE_CURRENT_SOURCE_DIR}/test/updverify-testkey.manifest"
            "${CMAKE_CURRENT_BINARY_DIR}/updverify-long.sig")
    set_tests_properties(updverify_refuses_long_sig PROPERTIES
        PASS_REGULAR_EXPRESSION "^update_verify=FAIL step=size sig_over=1024")
    add_test(NAME updverify_refuses_long_manifest
        COMMAND updverify
            "${CMAKE_CURRENT_BINARY_DIR}/updverify-long.manifest"
            "${CMAKE_CURRENT_SOURCE_DIR}/test/updverify-testkey.manifest.sig")
    set_tests_properties(updverify_refuses_long_manifest PROPERTIES
        PASS_REGULAR_EXPRESSION "^update_verify=FAIL step=size manifest_over=65536")
    # The order tools/update-certificates-prev.sh refuses a downgrade by.
    add_test(NAME updverify_cmp_newer COMMAND updverify cmp 1.0.0-rc10 1.0.0-rc9)
    set_tests_properties(updverify_cmp_newer PROPERTIES
        PASS_REGULAR_EXPRESSION "^cmp=newer")
    add_test(NAME updverify_cmp_older COMMAND updverify cmp 1.0.0-rc5 1.0.0)
    set_tests_properties(updverify_cmp_older PROPERTIES
        PASS_REGULAR_EXPRESSION "^cmp=older")
    add_test(NAME toolsock_connect_budget COMMAND test_toolbudget)
    add_test(NAME netprefs_preserves_text COMMAND test_netprefs_text)
    add_test(NAME devicehome_rewrites_only_ours COMMAND test_devicehome)
    add_test(NAME netprefs_font_layout COMMAND test_netprefs_layout)
    add_test(NAME netmeter_arithmetic COMMAND test_netmeter_fmt)
    add_test(NAME netenv_configuration COMMAND test_netenv)
    add_test(NAME netprobe_pcmcia_kind COMMAND test_netprobe_card)
    add_test(NAME netwireless_prefs_text COMMAND test_netwireless_prefs)
    add_test(NAME netwireless_wpa_key COMMAND test_netwireless_key)
    add_test(NAME netwireless_signal COMMAND test_netwireless_sig)
    add_test(NAME netwireless_font_layout COMMAND test_netwireless_layout)
    add_test(NAME console_clipboard_text COMMAND test_clipftxt)
    add_test(NAME httpframe_bodies COMMAND test_httpframe)
    add_test(NAME httprtgcvt_rows COMMAND test_httprtgcvt)
    add_test(NAME httplock_rfc4918 COMMAND test_httplock)
    add_test(NAME httphead_request_heads COMMAND test_httphead)
    add_test(NAME httpstatus_reasons COMMAND test_httpstatus)
    add_test(NAME iperf_path_decode COMMAND test_httpiperf)
    add_test(NAME httppng_stored_deflate COMMAND test_httppng)
    add_test(NAME httpagent_endpoints COMMAND test_httpagent)
    # /api.json must be JSON a client can load, not just text shaped like it.
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME httpagent_api_json
        COMMAND "${Python3_EXECUTABLE}" -c
                "import json,subprocess,sys; d=json.loads(subprocess.check_output(sys.argv[1:])); assert len(d[endpoints]) > 10"
                $<TARGET_FILE:test_httpagent> --json)
    # tools/amiga, the host client, against a stub with httpd's wire format.
    add_test(NAME amiga_client_stub
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_SOURCE_DIR}/tests/tools/test_amiga_client.py")
    add_test(NAME httpxml_skimmer COMMAND test_httpxml)
    add_test(NAME iperf_wire_format COMMAND test_iperfwire)
    add_test(NAME toolpcap_file_format COMMAND test_toolpcap)
    add_test(NAME bpffilter_programs COMMAND test_bpffilter)
    add_test(NAME tool_counter_surface COMMAND test_leasesurface)
    add_test(NAME netstatus_selector  COMMAND test_netstatus_selectors)
    add_test(NAME traceroute_wait    COMMAND test_traceroute_wait)
    add_test(NAME tools_arg_templates COMMAND test_argtemplates enums)
    add_test(NAME tools_arg_contract  COMMAND test_argtemplates contract)
    add_test(NAME tools_arg_usage     COMMAND test_argtemplates usage)
    add_test(NAME tools_arg_docs      COMMAND test_argtemplates docs)
    add_test(NAME tools_refusals      COMMAND test_refusals)
    add_test(NAME tools_refcompat_quiet     COMMAND test_refcompat quiet)
    add_test(NAME tools_refcompat_reference COMMAND test_refcompat reference)
    add_test(NAME tools_refcompat_arpfile   COMMAND test_refcompat arpfile)
    add_test(NAME tools_refcompat_onlink    COMMAND test_refcompat onlink)
    add_test(NAME tools_refcompat_addif     COMMAND test_refcompat addif)
    add_test(NAME httpterm_gate       COMMAND test_httpterm)
    add_test(NAME statusreport_allowlist COMMAND test_statusreport allowlist)
    add_test(NAME statusreport_passive   COMMAND test_statusreport passive)
endif()

# ShowTasks and WatchTasks, from third_party/shelltools (C++23).  Its own
# CMakeLists keeps its flags, -Werror included, and its MinSizeRel presets;
# this tree supplies only the pinned toolchain, the CPU and the $VER: suffix.
# The suffix puts the name AmiNetXDuo in each file, which dist/make-dist.sh
# requires and the installer's P_is_ours reads.
if(CMAKE_CROSSCOMPILING)
    include(ExternalProject)
    if(AMINETXDUO_CPU MATCHES "^680[246]0")
        set(_shelltools_cpu 68020-60)
    else()
        set(_shelltools_cpu 68000)
    endif()
    set(_shelltools_bin "${CMAKE_CURRENT_BINARY_DIR}/shelltools/C")
    # A linker map beside each image, as for every other command, for
    # tools/check-rt-helpers.sh.  -Map=<dir>/ names it <image>.map.
    set(_shelltools_maps "${CMAKE_CURRENT_BINARY_DIR}/shelltools/maps")
    file(MAKE_DIRECTORY "${_shelltools_maps}")
    set(_shelltools_install
        COMMAND "${CMAKE_COMMAND}" -E copy
                "${_shelltools_bin}/ShowTasks" "${_shelltools_bin}/WatchTasks"
                "${CMAKE_CURRENT_BINARY_DIR}"
        COMMAND "${CMAKE_COMMAND}" -E copy
                "${_shelltools_maps}/ShowTasks.map" "${_shelltools_maps}/WatchTasks.map"
                "${CMAKE_CURRENT_BINARY_DIR}")
    # One file per strip: the pinned m68k-amigaos-strip segfaults when it is
    # given two hunk files at once.
    if(CMAKE_STRIP AND NOT AMINETXDUO_KEEP_SYMBOLS)
        list(APPEND _shelltools_install
            COMMAND "${CMAKE_STRIP}" "${CMAKE_CURRENT_BINARY_DIR}/ShowTasks"
            COMMAND "${CMAKE_STRIP}" "${CMAKE_CURRENT_BINARY_DIR}/WatchTasks")
    endif()
    ExternalProject_Add(shelltools
        SOURCE_DIR "${PROJECT_SOURCE_DIR}/third_party/shelltools"
        BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/shelltools"
        CMAKE_CACHE_ARGS
            "-DCMAKE_TOOLCHAIN_FILE:FILEPATH=${CMAKE_TOOLCHAIN_FILE}"
            "-DAMIGA_TOOLCHAIN_ROOT:PATH=${AMIGA_TOOLCHAIN_ROOT}"
            "-DAMINETXDUO_CPU:STRING=${AMINETXDUO_CPU}"
            "-DCMAKE_BUILD_TYPE:STRING=MinSizeRel"
            "-DSHELLTOOLS_CPU:STRING=${_shelltools_cpu}"
            "-DSHELLTOOLS_VERSION_SUFFIX:STRING= AmiNetXDuo ${AMINETXDUO_VERSION}"
            "-DCMAKE_EXE_LINKER_FLAGS:STRING=-Wl,-Map=${_shelltools_maps}/"
        BUILD_ALWAYS ON
        INSTALL_COMMAND ${_shelltools_install}
        BUILD_BYPRODUCTS
            "${CMAKE_CURRENT_BINARY_DIR}/ShowTasks"
            "${CMAKE_CURRENT_BINARY_DIR}/WatchTasks"
            "${CMAKE_CURRENT_BINARY_DIR}/ShowTasks.map"
            "${CMAKE_CURRENT_BINARY_DIR}/WatchTasks.map")
    add_dependencies(tools shelltools)
endif()

# The commands this configuration builds, one file name per line, for
# dist/make-dist.sh's shipping check: what it scanned before was the build
# directory, and a binary left there by a tree that no longer builds it
# (ActivateAmiNetXDuo after 332477fb) read as a command that ships nowhere.
get_property(_anxd_tool_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
set(_anxd_tool_manifest "")
foreach(_t IN LISTS _anxd_tool_targets)
    get_target_property(_type ${_t} TYPE)
    if(_type STREQUAL "EXECUTABLE" AND NOT _t MATCHES "^test_")
        string(APPEND _anxd_tool_manifest "$<TARGET_FILE_NAME:${_t}>\n")
    endif()
endforeach()
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/tools.manifest" CONTENT "${_anxd_tool_manifest}")

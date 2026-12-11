cmake_minimum_required(VERSION 3.20)

# The single source of truth for the product version.  Nothing else in the
# tree spells one out: cmake/AmiNetXDuoVersion.cmake takes this number,
# compounds it with the NetX Duo and ThreadX versions it reads out of
# third_party/, and generates include/aminetxduo/version.h.  Release tags are
# plain vX.Y.Z, or vX.Y.Z-<pre-release> while the line below is set.
project(AmiNetXDuo VERSION 1.0.0 LANGUAGES C ASM)

# The pre-release identifier, appended to the version with a hyphen wherever
# the version is a string: "1.0.0-beta1" in $VER:, in the archive name, in the
# tag.  project() takes numbers only, so it lives here beside it; the numeric
# MAJOR/MINOR/PATCH stay 1.0.0.  Letters, digits and dots, as SemVer allows.
# Empty for a release.  tools/version.sh reads this line too.
set(AMINETXDUO_VERSION_PRERELEASE "rc7")

# CMake reloads the compiler recorded by the first configure after processing
# the toolchain file.  A reused directory could therefore validate the newly
# selected AMIGA_TOOLCHAIN_ROOT and still compile with an older cached GCC.
# Check after project(), when CMake's final compiler choice is visible; mixing
# startup objects, headers and LTO plugins across toolchains is never valid.
if(CMAKE_CROSSCOMPILING AND DEFINED AMIGA_TOOLCHAIN_PREFIX AND NOT
   CMAKE_C_COMPILER STREQUAL "${AMIGA_TOOLCHAIN_PREFIX}gcc")
    message(FATAL_ERROR
        "This build directory was configured with ${CMAKE_C_COMPILER}, but "
        "the selected toolchain is ${AMIGA_TOOLCHAIN_PREFIX}gcc. Remove the "
        "build directory and configure it again; CMake cannot switch a "
        "compiler in place.")
endif()

# Every build writes compile_commands.json.  tools/check-ram-size.sh has no
# symbol to read -- sizeof(AmiNetStack) is a compile-time size -- so it
# compiles a probe with THIS build's own flags and asks the toolchain how big
# the object came out.  Without the database that gate skips, and a gate that
# always skips is not a gate.  CACHE without FORCE, so a caller can still say
# otherwise.
# A plain set(), NOT set(... CACHE ...): CMake seeds the cache with an EMPTY
# CMAKE_EXPORT_COMPILE_COMMANDS of its own, and a cache set without FORCE will
# not overwrite an existing entry even when that entry is empty -- so the
# cached form is inert and the gate skips forever while CI stays green.  A
# normal variable takes precedence at generate time.  An explicit -D still
# wins, because that lands in the cache before this runs and the guard sees it.
if(NOT DEFINED CMAKE_EXPORT_COMPILE_COMMANDS OR
   CMAKE_EXPORT_COMPILE_COMMANDS STREQUAL "")
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
endif()

# -Os, AFTER project(), because nothing earlier can make it stick.
#
# cmake/toolchain-m68k-amigaos.cmake sets CMAKE_C_FLAGS_RELEASE_INIT, and that
# is NOT enough: CMake's Compiler/GNU module runs after the toolchain file and
# APPENDS its own "-O3 -DNDEBUG", so the flags come out as
#
#     -Os -DNDEBUG -O3 -DNDEBUG
#
# and the last -O wins. That is exactly how this project spent a year
# believing it built at -O2 while every published figure was measured at -O3,
# and it silently swallowed the first attempt at this change too, the
# libraries came out 0.1% smaller, which was the giveaway.
#
# Setting the real variable here, after the language is enabled, is the one
# place the answer cannot be appended to. Check it rather than trust it:
#
#     grep C_FLAGS build/<dir>/**/flags.make
#
# The rationale for -Os over -O3 is in the toolchain file and RESEARCH 57.
#
# AMINETXDUO_OPT is the one level every shipped image takes: this line, the
# drivers (src/netdev, src/wifipi) and the commands (src/tools) all read it.
# Os is the default; O2 is the fat flavour (CMakePresets.json `fat`,
# docs/RESEARCH.md §88).
set(AMINETXDUO_OPT "Os" CACHE STRING
    "Optimisation level of every shipped image: Os (default) or O2 (fat)")
set_property(CACHE AMINETXDUO_OPT PROPERTY STRINGS Os O2)
if(NOT AMINETXDUO_OPT MATCHES "^(Os|O2)$")
    message(FATAL_ERROR "AMINETXDUO_OPT=${AMINETXDUO_OPT} is not Os or O2.")
endif()
# AMINETXDUO_OPT_FLAG is a list: the -O level and, at -Os, the block
# reordering that GCC uses at -O2.  At -Os GCC selects the "simple"
# algorithm, which moves a block only when the code cannot grow.  "stc"
# (software trace cache) lays out the likely path in a straight line, so the
# taken branches are the rare ones.  The commit that added it gives the size.
#
# The flag is GCC's.  The host build also takes CMAKE_C_FLAGS_RELEASE, and
# clang refuses the option ("unknown argument"), so add it only where the
# compiler accepts it.
include(CheckCCompilerFlag)
set(AMINETXDUO_OPT_FLAG "-${AMINETXDUO_OPT}")
if(AMINETXDUO_OPT STREQUAL "Os")
    check_c_compiler_flag(-freorder-blocks-algorithm=stc AMINETXDUO_HAVE_REORDER_STC)
    if(AMINETXDUO_HAVE_REORDER_STC)
        list(APPEND AMINETXDUO_OPT_FLAG -freorder-blocks-algorithm=stc)
    endif()
endif()
list(JOIN AMINETXDUO_OPT_FLAG " " AMINETXDUO_OPT_FLAGS_STRING)
set(CMAKE_C_FLAGS_RELEASE "${AMINETXDUO_OPT_FLAGS_STRING} -DNDEBUG"
    CACHE STRING "C flags for Release builds" FORCE)

# -flto, for the cross build only.  Measured against the same sources and
# shipping strip settings on the pinned toolchain:
#
#     bsdsocket.library   352,960   was 395,328    -10.7%
#     tls.library         188,312   was 242,312    -22.4%
#     usergroup.library     7,172   was   7,684     -6.7%
#     anxnet.device        30,540   was  33,228     -8.1%
#
# anxnet.device used to be the one image that GREW under -flto, by 6.1%, and
# that was never an LTO effect: it was the only target built -O2 for the whole
# image, where at -O2 the inliner is aggressive rather than size-constrained.
# At -Os it behaves like the other three. src/netdev/CMakeLists.txt carries the
# measurement that decided the switch.
#
# crypto68k is IN, and the only -fno-lto left in a shipping build is on
# src/tlslib/tls_resume.c. It was held out twice on the way here, once for a
# late compiler-libcall bug and once for a second defect with a different
# signature; both are fixed. bsdsocket.library pays nothing either way,
# crypto68k not being linked there.
#
# THIS NEEDS A TOOLCHAIN THAT CAN DO IT, and until 2026-08 none existed. The
# published asset was built with --disable-plugins, so its ld answers
# `-plugin PLUGIN (ignored)' and -flto silently does nothing useful; and even
# with plugins on, five defects in bfd made it unusable -- ld segfaulting on
# any LTO object, the plugin's IR dummy contributing no symbols at all, an
# archive member never being pulled in, --gc-sections purging the whole link,
# and the LTO section length being guessed by stripping trailing zeros. All
# five are fixed in the pinned toolchain; tools/fetch-toolchain.sh is what
# guarantees you have it. A toolchain from anywhere else will fail loudly on
# the first one and silently on the fourth.
#
# THE TRAP, and the reason every shipped binary carries a -u below: nothing
# references an AmigaOS romtag. Exec finds it by scanning the loaded segment,
# so a whole-program build removes the romtag, the autoinit table, the LVO
# vector table and every vector -- and the link still succeeds, exit 0, no
# diagnostic. A 964-byte test library came out at 20 bytes that way. Naming
# the romtag with -Wl,-u, holds the entire chain, and each of the four
# targets does that in its own CMakeLists.txt beside the target it protects.
#
# The same blindness applies to any symbol whose only reference is in a
# top-level asm() string; src/common/crashguard.c has one, marked `used'.
#
# tools/analyze.sh turns AMINETXDUO_LTO off because -flto SILENTLY DISABLES
# -fanalyzer. The same
#    translation unit that reports a use-of-uninitialised-value on its own
#    reports nothing at all with -flto added -- no note, no warning. The
#    static-analysis stage would have gone quiet rather than red, and what
#    actually failed CI was an accident: `cat | grep -Wanalyzer` returning 1 on
#    an empty result under pipefail. Without that, it would have read green.
#
# crypto68k is held OUT of LTO again, for a SECOND defect, not the first one.
# The late compiler-libcall bug in src/common/ami_udivdi3.c is fixed and the
# release gate proves it -- every surviving helper has its own address and a
# real size. But with crypto68k under -flto, tls.library completes zero TLS
# 1.3 handshakes and https: fails with UNEXPECTED_EOF_WHILE_READING, which is
# a different signature from the old BAD_ECPOINT. src/crypto68k/CMakeLists.txt
# carries the evidence and the probe to chase it with.
option(AMINETXDUO_LTO "Build with -flto (cross builds only)" ON)

if(CMAKE_CROSSCOMPILING AND AMINETXDUO_LTO)
    # -flto-partition=one: ONE partition rather than the balanced default.
    # 3,268 bytes off the minimal library, measured in the shipped image, and
    # nothing given up for it -- a partition boundary is where the same
    # inlining and constant it would have done across a whole program stops.
    #
    # -fno-ident: the GCC version string per object. Worth 408 bytes on its own
    # and nothing on top of the single partition, which merges them anyway;
    # kept so the saving does not depend on the partitioning staying as it is.
    # -fno-ident drops the GCC version string each object carries. 408 bytes,
    # and it cannot change code: it removes a string nothing branches on.
    #
    # TWO FLAGS WERE HERE AND ARE GONE, both because they bought bytes with
    # throughput (5-round medians on the rig, all in one sitting):
    #
    #                        tcp-rx      tcp-tx      bsdsocket.library
    #   v0.26.2             4,806,755   2,659,682        358,168
    #   -fipa-pta           4,805,973   2,628,858        358,320
    #   + partition=one     4,742,352   2,611,863        356,796
    #
    # -flto-partition=one cost 1.3 per cent of RECEIVE for 1,524 bytes, and
    # receive is what 0.26.0 got wrong. -fipa-pta cost 1.2 per cent of
    # transmit for 1,372. Neither is a trade this project makes; the note in
    # the ledger about a size win paid out of speed not being a win was
    # written before both were taken anyway.
    string(APPEND CMAKE_C_FLAGS_RELEASE " -flto -fno-ident")

    set(CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE}"
        CACHE STRING "C flags for Release builds" FORCE)
    add_link_options(-flto)
endif()

# ---------------------------------------------------------------------------
# Profile-guided optimisation.  pgo/README.md says what the profile is and how
# it is made.
#
#   OFF       the default, and every flavour but fat.  None of this is built.
#   GENERATE  instrumented images: every object counts its arcs
#             (-fprofile-arcs) and lists its gcov_info in the gcov_info
#             section.  The images that aminetxduo_pgo_image() names --
#             bsdsocket.library, tls.library, the SANA-II devices and
#             httpd -- write their counts to AMINETXDUO_PGO_OUT/<image>.pgo
#             (src/common/ami_pgo_dump.c): the stack when it shuts down,
#             tls.library and a device when their last opener closes, httpd
#             when it exits.
#             tests/tools/run-pgo-train-all.sh runs such a build in Amiberry
#             and writes the profile directory.  Arc counters only:
#             -fprofile-generate's value profilers call calloc(), which the
#             images cannot.
#   USE       build with the profile in AMINETXDUO_PGO_DIR, pgo/<flavour> by
#             default: profile.pgo, the counts, and profile.txt, what they
#             were trained with.  Configure turns profile.pgo into the .gcda
#             files gcc reads, in <build>/pgo-gcda.  The pgo_check target,
#             part of every build, fails the build when the profile was not
#             applied, is out of date, or comes from another compiler
#             (tools/check-pgo.py).
#
# The object paths below the build directory name the .gcda files, so
# GENERATE and USE need the same build layout, not the same build directory.
# ---------------------------------------------------------------------------
set(AMINETXDUO_PGO "OFF" CACHE STRING
    "Profile-guided optimisation: OFF, GENERATE or USE")
set_property(CACHE AMINETXDUO_PGO PROPERTY STRINGS OFF GENERATE USE)
set(AMINETXDUO_PGO_DIR "" CACHE PATH
    "The profile an AMINETXDUO_PGO=USE build reads; empty is pgo/<AMINETXDUO_PROFILE>")
set(AMINETXDUO_PGO_OUT "RAM:anxpgo" CACHE STRING
    "The AmigaOS directory the images of an AMINETXDUO_PGO=GENERATE build write to")
if(NOT AMINETXDUO_PGO MATCHES "^(OFF|GENERATE|USE)$")
    message(FATAL_ERROR "AMINETXDUO_PGO=${AMINETXDUO_PGO} is not OFF, GENERATE or USE.")
endif()
if(AMINETXDUO_PGO STREQUAL "GENERATE")
    # -ftest-coverage: the .gcno notes beside each object, where the training
    # reads each function's source file and line (tools/pgo-summary.py,
    # PATHS).  Notes only; the code is the same.
    add_compile_options(-fprofile-arcs -fprofile-info-section=gcov_info
                        -fprofile-update=single -ftest-coverage)
    add_link_options(-fprofile-arcs)
    add_compile_definitions(AMINETXDUO_PGO_GENERATE
        "AMINETXDUO_PGO_PREFIX=\"${CMAKE_BINARY_DIR}/\""
        "AMINETXDUO_PGO_OUT=\"${AMINETXDUO_PGO_OUT}\"")
elseif(AMINETXDUO_PGO STREQUAL "USE")
    set(_pgo_dir "${AMINETXDUO_PGO_DIR}")
    if(_pgo_dir STREQUAL "")
        if(DEFINED AMINETXDUO_PROFILE)
            set(_pgo_dir "${CMAKE_SOURCE_DIR}/pgo/${AMINETXDUO_PROFILE}")
        else()
            set(_pgo_dir "${CMAKE_SOURCE_DIR}/pgo/default")
        endif()
    endif()
    if(NOT EXISTS "${_pgo_dir}/profile.pgo" OR NOT EXISTS "${_pgo_dir}/profile.txt")
        message(FATAL_ERROR "AMINETXDUO_PGO=USE: ${_pgo_dir} has no profile.pgo "
            "and profile.txt.  pgo/README.md says how to make them.")
    endif()
    set(AMINETXDUO_PGO_USE_DIR "${_pgo_dir}")
    set(AMINETXDUO_PGO_GCDA "${CMAKE_BINARY_DIR}/pgo-gcda")
    # Again at every configure, and a new profile.pgo configures again.
    file(REMOVE_RECURSE "${AMINETXDUO_PGO_GCDA}")
    find_program(AMINETXDUO_PGO_PYTHON3 NAMES python3 REQUIRED)
    # gcc names a static function by its source path, so the profile is
    # moved to this checkout's directories: S the source, B the build, T the
    # toolchain (the directory above the compiler's bin/).
    get_filename_component(_pgo_tc "${CMAKE_C_COMPILER}" DIRECTORY)
    get_filename_component(_pgo_tc "${_pgo_tc}" DIRECTORY)
    execute_process(
        COMMAND "${AMINETXDUO_PGO_PYTHON3}" "${CMAKE_SOURCE_DIR}/tools/pgo-summary.py"
                --root "S=${CMAKE_SOURCE_DIR}" --root "B=${CMAKE_BINARY_DIR}"
                --root "T=${_pgo_tc}"
                "${_pgo_dir}/profile.pgo" "${AMINETXDUO_PGO_GCDA}"
        OUTPUT_VARIABLE _pgo_out ERROR_VARIABLE _pgo_err
        RESULT_VARIABLE _pgo_rc)
    if(NOT _pgo_rc EQUAL 0)
        message(FATAL_ERROR "tools/pgo-summary.py ${_pgo_dir}/profile.pgo: ${_pgo_err}")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${_pgo_dir}/profile.pgo" "${_pgo_dir}/profile.txt")
    # -fprofile-partial-training: the training run is a few transfers, not
    # every path of the stack.  Without it a function the run never entered
    # is optimised for size; with it, it is built as the flavour builds it.
    # -fprofile-correction: the counters are -fprofile-update=single in a
    # library that many tasks enter, so a count can be a little off its
    # neighbours, and gcc smooths that instead of warning about each one.
    # A function changed since the training is built without its profile;
    # gcc says so (-Wcoverage-mismatch) and pgo_check counts it.
    # -Wno-missing-profile: an archive an image links can hold objects the
    # image does not.  pgo_check knows which objects are in it.
    set(AMINETXDUO_PGO_USE_FLAGS
        "-fprofile-use=${AMINETXDUO_PGO_GCDA}"
        "-fprofile-prefix-path=${CMAKE_BINARY_DIR}"
        -fprofile-partial-training
        -fprofile-correction
        -Wno-error=coverage-mismatch
        -Wno-missing-profile)
    # The flags go on the profiled images and the archives they link, and on
    # nothing else (the bottom of this file): a command has no profile, and
    # -fprofile-use without one still turns on the passes it implies.
    # A program that links a profiled archive (tests/crypto68k's
    # crypto68k_bulk) inlines the profiled copies at its LTO link, and gcc
    # then warns about a path the profile's cloning made that cannot run:
    # "iteration 64 invokes undefined behavior" in c68k_sha256_update(),
    # whose buffer index is below 64 by the context's invariant.  A warning,
    # not an error, in a USE build; it changes no code.
    add_link_options(-Wno-error=aggressive-loop-optimizations)
    add_compile_definitions(AMINETXDUO_PGO_USE)
endif()

# aminetxduo_pgo_image(<target> <image>): make <target> a profiled image.
# Call it after the target's own link options, so that --no-gc-sections wins.
#
# GENERATE: the profile writer, libgcov for __gcov_info_to_gcda(), and the
# gcov_info section kept: only __start_gcov_info and __stop_gcov_info refer
# to it, and this linker's --gc-sections drops it.  The writer is not LTO:
# its abort() and __gcov_read_counter() must be plain symbols when libgcov's
# objects ask for them, or the link takes libc's abort(), which needs exit().
# It is not instrumented either: it differs between GENERATE and USE, so its
# own counts could never be applied.
#
# USE: the same function, empty (see include/aminetxduo/pgo.h).
function(aminetxduo_pgo_image target image)
    if(AMINETXDUO_PGO STREQUAL "OFF")
        return()
    endif()
    set(_pgo_src "${CMAKE_SOURCE_DIR}/src/common/ami_pgo_dump.c")
    target_sources(${target} PRIVATE "${_pgo_src}")
    target_include_directories(${target} PRIVATE "${CMAKE_SOURCE_DIR}/include")
    target_compile_definitions(${target} PRIVATE
        "AMINETXDUO_PGO_IMAGE=\"${image}\"")
    set_property(GLOBAL APPEND PROPERTY AMINETXDUO_PGO_IMAGES ${target})
    if(AMINETXDUO_PGO STREQUAL "GENERATE")
        set_source_files_properties("${_pgo_src}" TARGET_DIRECTORY ${target}
            PROPERTIES COMPILE_OPTIONS "-fno-lto;-fno-profile-arcs")
        target_link_libraries(${target} PRIVATE gcov)
        target_link_options(${target} PRIVATE -Wl,--no-gc-sections)
    else()
        set_source_files_properties("${_pgo_src}" TARGET_DIRECTORY ${target}
            PROPERTIES COMPILE_OPTIONS "-fno-profile-use")
    endif()
endfunction()

# No CMAKE_BUILD_TYPE means no -O at all, and that is a 45% throughput cliff.
#
# CMake adds nothing to CMAKE_C_FLAGS when the build type is empty, so a
# configure line that omits it compiles the whole tree at -O0 except the few
# files AMINETXDUO_HOT_O2 marks.  bsdsocket.library comes out 504,904 bytes
# instead of 308,248, and tests/compare/run-compare.sh -w bench on the A1200
# profile reads 291 KB/s over the wire and 362 on loopback against 425 and 500
# for the same commit built Release.  Roadshow, being a fixed binary, is
# unaffected, so the arm that moves is ours and the run looks like a defect in
# this stack.
#
# .github/workflows/{release,emulator}.yml and tools/ci.sh all pass Release, so
# nothing shipped was ever built this way; what was built this way is every
# measurement taken from a hand-configured tree.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release
        CACHE STRING "Build type (Release, Debug, RelWithDebInfo, MinSizeRel)"
        FORCE)
    message(STATUS "No CMAKE_BUILD_TYPE given; using Release")
endif()

# The C flags are final here: an indirect tail call under -mregparm loses its
# pointer argument unless sibling calls are off.  m68k cross builds only.
include("${CMAKE_SOURCE_DIR}/cmake/check-regparm-sibcall.cmake")
# And the callbacks a driver from another build calls stay on the stack.
include("${CMAKE_SOURCE_DIR}/cmake/check-anxs2ext-abi.cmake")

# ---------------------------------------------------------------- options ---

option(AMINETXDUO_IPV6 "Build the IPv6 dual stack"                    ON)

# AMINETXDUO_IPV6 is GLOBAL, deliberately, and must stay that way.
#
# nx_user.h turns it into NX_DISABLE_IPV6 (or not), and NX_DISABLE_IPV6 decides
# FEATURE_NX_IPV6, which changes the layout of NX_IP, NX_INTERFACE, NX_PACKET
# and NX_TCP_SOCKET. A single translation unit compiled with a different answer
# from the rest of the tree does not fail to link, it reads the wrong offsets
# out of a shared struct. It used to be set per-target on aminetxduo_sana2
# only, which meant the SANA-II shim saw a different NX_IP from the NetX Duo
# core it was driving.
if(AMINETXDUO_IPV6)
    add_compile_definitions(AMINETXDUO_IPV6)
endif()
# TLS: tls.library, the nx_secure/nx_crypto stack under it, and the trust store.
#
# ON by default.  It was off for a long time and the stated reason changed
# four times, which is itself the interesting part of the history:
#
#   * too slow, a handshake was 185 s.  That figure was a loopback total
#     dominated by the SERVER half, which a client never performs; the client
#     cost is ~7 s and resumption makes a repeat connection ~0.6 s.
#   * too big, the pair is 413 KB (installdrive.c:133).  True on the 1 MB
#     floor: dist/ ships a 68000-minimal drawer with TLS compiled out.
#   * nothing uses it, `fetch` does.
#   * a chain of three or more crashes the machine.  THIS WAS WRONG and is
#     the one worth remembering: fs-uae was being killed by SIGPIPE on the
#     HOST when a slow handshake outlasted the peer's patience, and every
#     symptom of that read like a guru.  Withdrawn in docs/RESEARCH.md.
#
# What remains is a property of the machine rather than a defect: a FIRST
# handshake to a CDN-fronted host may not finish inside the far end's timeout
# at 14 MHz.  The connection fails cleanly, says so, and usually succeeds on
# the next attempt because the session is cached.  That is not a reason to
# ship without encryption.
#
# ON EVERYWHERE, including the 68000.  It was off there, and that followed a
# decision the project had already taken.  §9's M9 gate benchmarked a real
# TLS 1.2 handshake on the 68020 floor and concluded TLS is not viable there:
# 185.5 s client-and-server on one CPU, 158.0 s for the RSA-2048 private
# operation alone, ~13-20 s derived for a client-only handshake, and the
# recorded conclusion that offload is the realistic path.  That was measured
# on a 7 MHz part, before c68k_prim_mulw.S: the limb multiply-accumulate the
# handshake spends half its time in is four MULU.W, which a 68000 has, and
# assembles for -m68000.  An RSA-2048 TLS 1.3 handshake at 13 MHz measures
# 60 s, down from 232 s before that assembly existed.
#
# 60 s is slow.  It is not our decision to make for somebody: the archive
# carries a binary for every processor and the installer picks the one this
# machine can run, and nothing is withheld for being slow.  The P-256 leg is
# a separate open defect.
set(_aminetxduo_tls_default ON)
option(AMINETXDUO_TLS  "Build tls.library and its trust store"        ${_aminetxduo_tls_default})
option(AMINETXDUO_BPF  "Build the bpf_* raw path and filter VM"       ON)

# The SANA-II receive probe: how many CMD_READs the device still held at each
# wake, and whether the TCP sequence space is already holed where the frame is
# handed to NetX Duo. Off, and a measurement build only, it costs two
# ReadEClock() calls per drain and reports through the serial log.
option(AMINETXDUO_RXPROBE "Instrument the SANA-II receive path"       OFF)
if(AMINETXDUO_RXPROBE)
    add_compile_definitions(AMINETXDUO_RXPROBE)
endif()
if(AMINETXDUO_BPF)
    # Global, because the two SANA-II taps and the netstack's capture
    # attachment are compiled out without it and the bsdsocket LVOs answer
    # ENOSYS. One definition for every translation unit, so no two objects
    # can disagree about whether the taps exist.
    add_compile_definitions(AMINETXDUO_BPF)
endif()

# mDNS (RFC 6762).  On by default, and it pairs with the RFC 3927 link-local
# work: a machine that fell back to 169.254.x.x has an address nothing on the
# network can name, which is the hole this fills.  Global for the same reason
# AMINETXDUO_BPF is, the netstack's mDNS attachment and the resolver's
# ".local" branch are compiled out without it, and two objects that disagreed
# about whether the module exists would disagree about netstack_resolve().
option(AMINETXDUO_MDNS "Build the mDNS responder and .local resolver" ON)
if(AMINETXDUO_MDNS)
    add_compile_definitions(AMINETXDUO_MDNS)
endif()

option(AMINETXDUO_DHCP "Build the DHCP client" ON)
if(AMINETXDUO_DHCP)
    add_compile_definitions(AMINETXDUO_DHCP)
endif()

# The ARexx host on the AMITCP port: the QUERY/SET variable space and the
# process that services it.  Off, netstack.c creates the port as a bare public
# MsgPort instead, so `WaitForPort AMITCP` in S:User-Startup still returns and
# a Shell command can still see that a stack is running, that part is the
# convention every stack since AmiTCP has followed and is not optional.
#
# What goes with it is the 8 KB process stack, which is the part that matters
# on a 1 MB machine, and the answer to a script that sends commands: with no
# host servicing the port, `ADDRESS AMITCP` waits for a reply that never
# comes.  31 of the 2,149 archives in docs/RESEARCH.md 75 do that, AmiTCP's
# own stopnet and netstat among them, so this is off only in the floor tier,
# where those are not installed.
option(AMINETXDUO_AREXX "Build the ARexx host on the AMITCP port" ON)
if(AMINETXDUO_AREXX)
    add_compile_definitions(AMINETXDUO_AREXX)
endif()

# The serial diagnostic log: AMI_ERROR, AMI_WARN and AMI_INFO.
#
# OFF in every shipping build.  bsdsocket.library and anxnet.device stay
# RESIDENT for the life of the machine, and the sentences cost the library
# 27,948 bytes -- 7.2 per cent of it -- for a serial port that on almost every
# machine has nothing on the other end.  Measured 0.26.0: 389,376 with them,
# 361,428 without, anxnet.device 38,620 either way because src/netdev has no
# AMI_ call in it.
#
# 0.26.0 shipped them unconditionally on the argument that a user who has hit a
# fault must have something to send.  That argument holds and it is answered by
# the event ring below, which an image carries in BSS at no image cost and
# ShowNetStatus reads.  The serial tier is the second copy, in prose, in RAM.
#
# -DAMINETXDUO_LOG=ON is how a build for a bug report is made, and the `log`
# cross arm keeps it compiling.  AMINETXDUO_LOG_LEVEL is where the runtime
# level starts either way; ENV:ANXDLOGLEVEL still moves it (src/config/
# config_file.c).  AMI_DEBUG and AMI_TRACE stay behind AMINETXDUO_DEBUG.
option(AMINETXDUO_LOG "Build the serial diagnostic log" OFF)

# ---------------------------------------------------------- the tick rate --
#
# ONE NUMBER FOR TWO HEADERS.  TX_TIMER_TICKS_PER_SECOND (port/threadx-amiga/
# inc/tx_port.h) and NX_IP_PERIODIC_RATE (port/netxduo-amiga/inc/nx_user.h)
# must agree: NetX Duo states every timeout as a divisor of its own, so a
# disagreement does not fail, it scales every TCP timer by the ratio.  Both are
# #ifndef-guarded so this is the only place either moves.
#
# WHY IT IS 50 AND WHAT RAISING IT BUYS.  The wakeup source is timer.device
# UNIT_VBLANK, which cannot exceed the field rate, so 50 is the ceiling of the
# free clock.  A tick is therefore 20 ms, and that quantum is visible in the
# data path in two places:
#
#   src/sana2/sana2_tx.c   a send that finds all AMI_SANA2_TX_SLOTS busy does
#                          tx_thread_sleep(1) up to AMI_SANA2_TX_WAIT_TICKS
#                          times -- 80 ms of sleeping, then the frame is
#                          dropped as congestion.  The reply port signals the
#                          READER, so a sender has nothing else to wait on.
#   src/sana2/sana2_rx.c   the receive loop refuses to use the tick for
#                          fairness at all, and says why in place: "a ThreadX
#                          tick is 20 ms, which is worse than the monopoly it
#                          would prevent".
#
# ABOVE THE FIELD RATE THE SOURCE MUST CHANGE.  UNIT_VBLANK rounds a request up
# to the next blank, so asking it for 200/s yields 50 and a wheel that runs
# four times slow.  Anything over TX_AMIGA_TIMER_PROBE_MAX_HZ needs
# TX_AMIGA_TIMER_UNIT=0 (UNIT_MICROHZ) with it, and then every tick is a real
# timer.device round trip and a Forbid() window at Exec priority 20 -- which is
# why this is a knob and not a default: it is a trade a 68030 loses.
set(AMINETXDUO_TICK_HZ "" CACHE STRING
    "ThreadX/NetX tick rate in Hz (blank = 50, the VBlank default)")
if(AMINETXDUO_TICK_HZ)
    add_compile_definitions(
        TX_TIMER_TICKS_PER_SECOND=${AMINETXDUO_TICK_HZ}UL
        NX_IP_PERIODIC_RATE=${AMINETXDUO_TICK_HZ})
    if(AMINETXDUO_TICK_HZ GREATER 120)
        # Past the probe's accept band; VBlank would silently under-deliver.
        add_compile_definitions(TX_AMIGA_TIMER_UNIT=0)
        message(STATUS "tick: ${AMINETXDUO_TICK_HZ} Hz on UNIT_MICROHZ")
    else()
        message(STATUS "tick: ${AMINETXDUO_TICK_HZ} Hz")
    endif()
endif()

# How much of a Shell's 4096 a command actually touches, library calls and all.
# tools/check-stack-frames.sh bounds each command's own frames from
# -fstack-usage and cannot see across the LVO boundary into bsdsocket.library,
# which a command reaches on its own stack.  OFF everywhere but a measuring
# build: it paints the stack on entry to every command.
option(AMINETXDUO_STACKPROBE "Measure a command's stack high-water mark" OFF)
if(AMINETXDUO_STACKPROBE)
    add_compile_definitions(AMINETXDUO_STACKPROBE)
endif()
if(AMINETXDUO_LOG)
    add_compile_definitions(AMINETXDUO_LOG)
endif()

# The event ring, which is what a shipped binary has instead of that log.  A
# code, an interface and a value per event, in BSS, with the sentences in
# ShowNetStatus.  Not an option: a diagnostic that can be switched off is a
# diagnostic that is off on the machine that needed it, which is the defect the
# serial log already has.
#
# The SIZE is the option.  An AmigaOS hunk records BSS as a length and no
# bytes, so this costs nothing in any image and 16 bytes of RAM per entry on
# the machine.  The floor is 8: a bring-up and the shutdown that follows it are
# eight events on a one-card machine, and a ring that cannot hold one sequence
# answers nothing.
set(AMINETXDUO_EVENT_RING "32" CACHE STRING
    "Events the diagnostic ring keeps (8 or more)")
if(AMINETXDUO_EVENT_RING LESS 8)
    message(FATAL_ERROR
        "AMINETXDUO_EVENT_RING=${AMINETXDUO_EVENT_RING} is below the floor of 8")
endif()
# Applied to src/common alone, where the ring is, and not with
# add_compile_definitions(): a define in every compile line of the tree changes
# the LTO options record of every object, and anxnet.device -- which does not
# link src/common and has no ring in it -- moved 8 bytes for it.  A build
# option that changes an image it does not belong to is a measurement nobody
# can trust afterwards.

# HOW MANY INTERFACES CAN BE ONLINE AT ONCE.  Four, which is what an A1200 with
# a PiStorm32 has: two conventional cards plus genet.device and wifipi.device
# from the accelerator.  port/netxduo-amiga/inc/nx_user.h carries the
# measurement -- 4,032 bytes of the one allocation the stack makes and 808 more
# of interface-list floor, against 2 -- and the argument for taking it on every
# machine.
#
# A SMALLER MACHINE CAN HAVE FEWER, and this is the knob rather than a patch:
#
#   cmake -DAMINETXDUO_MAX_INTERFACES=2 ...
#
# It is one number wearing two names -- NX_MAX_PHYSICAL_INTERFACES sizes the
# NX_INTERFACE array inside every NX_IP, AMI_CFG_MAX_ATTACHED sizes our own
# per-slot tables -- so both are set here together and src/netstack/netstack.c
# has a _Static_assert that they agree.  A user who defines one by hand gets a
# compile error rather than a wrong binary.
#
# add_compile_definitions() DELIBERATELY, against the caution written just
# above: this constant changes the layout of NX_IP, so a translation unit that
# saw a different value would index past the end of an array.  Every TU has to
# see the same number, which is exactly what a global define is for.  Nothing
# is defined at the default, so the shipped build's compile lines -- and its
# LTO options record -- are the bytes they were before this option existed.
# Packets reserved for DNS queries.  The pool is allocated only when DNS is
# created, rather than embedded in every AmiNetStack, but remains independent
# of the main data-path pool.  The resolver issues one synchronous query at a
# time and retries at most three times, so four packets is its established
# capacity.
set(AMINETXDUO_DNS_PACKETS "4" CACHE STRING
    "Packets in the DNS client's on-demand private pool (4 ships)")
add_compile_definitions(
    "NX_DNS_PACKET_POOL_SIZE=(${AMINETXDUO_DNS_PACKETS}*(NX_DNS_PACKET_PAYLOAD+sizeof(NX_PACKET)))")

# Half-open connections held with their options recorded exactly, and the
# SYNs a listening port holds unanswered while every parked socket is taken
# (NX_TCP_SYNCACHE_DEFERRED_MAXIMUM, half of this, port/netxduo-amiga/inc/
# nx_user.h).  Past the cache the SYN cookie takes over and rebuilds the
# connection from the sequence number it echoes, carrying the MSS, window
# scale, SACK and timestamp options with it (nx_api.h says so at length).
#
# The held SYNs are why the size is more than option fidelity.  A cookie is
# answered whether or not a socket is parked, so a cache full of held SYNs
# answers every new one, finishes it into a full accept queue and resets it:
# 128 held SYNs in 32 entries had 64 clients on an Amiberry A1200 driving 170
# handshakes a second while the server accepted 2.
#
# Buckets are a quarter of the entries, which is NetX Duo's own ratio.
#
# Measured sizeof(NX_IP.nx_ip_tcp_syncache), 2026-10-24:
#
#     entries   syncache
#         256      23,376     <- ships
#          32       2,992
#
# The minimal and micro presets pin 32 (CMakePresets.json), which holds 16
# SYNs.  tests/syncache/ inherits this define, so it always runs against
# whatever ships.
set(AMINETXDUO_TCP_SYNCACHE "256" CACHE STRING
    "Half-open connections cached with exact options (256 ships)")
if(NOT AMINETXDUO_TCP_SYNCACHE EQUAL 512)
    math(EXPR _anxd_syncache_buckets "${AMINETXDUO_TCP_SYNCACHE} / 4")
    if(_anxd_syncache_buckets LESS 1)
        set(_anxd_syncache_buckets 1)
    endif()
    add_compile_definitions(
        NX_TCP_SYNCACHE_SIZE=${AMINETXDUO_TCP_SYNCACHE}
        NX_TCP_SYNCACHE_BUCKETS=${_anxd_syncache_buckets})
endif()

# The full build's deeper transmit ring buys throughput.  Minimal and micro
# deliberately spend fewer than three kilobytes per attached interface on it.
set(AMINETXDUO_TX_SLOTS "32" CACHE STRING
    "SANA-II writes in flight per interface (1..32; full defaults to 32)")
if(AMINETXDUO_TX_SLOTS LESS 1 OR AMINETXDUO_TX_SLOTS GREATER 32)
    message(FATAL_ERROR
        "AMINETXDUO_TX_SLOTS=${AMINETXDUO_TX_SLOTS} is outside 1..32")
endif()
add_compile_definitions(AMINETXDUO_TX_SLOTS=${AMINETXDUO_TX_SLOTS})

set(AMINETXDUO_MAX_INTERFACES "4" CACHE STRING
    "Interfaces that can be online at once (1 or more; 4 ships)")
if(AMINETXDUO_MAX_INTERFACES LESS 1)
    message(FATAL_ERROR
        "AMINETXDUO_MAX_INTERFACES=${AMINETXDUO_MAX_INTERFACES} is below the\
 floor of 1: a stack with no interface slot cannot bring anything up")
endif()
if(NOT AMINETXDUO_MAX_INTERFACES EQUAL 4)
    add_compile_definitions(
        NX_MAX_PHYSICAL_INTERFACES=${AMINETXDUO_MAX_INTERFACES}
        AMI_CFG_MAX_ATTACHED=${AMINETXDUO_MAX_INTERFACES})
endif()

# The TCP: AmigaDOS handler, a socket opened as a file handle, so a program
# that speaks DOS files speaks the network without knowing this library
# exists, and `Type TCP:host/port` works from the Shell.  AmiTCP and Roadshow
# both shipped one.
#
# Off, bsdsocket.library loses the handler process and its file-handle
# machinery: 4,976 bytes of text, and one fewer Process holding no OpenCnt
# reference for bsd_lib_expunge() to decline over.  Off in the floor tier,
# where the programs that reach for a device rather than a socket are not
# installed.
# Symbols are stripped from every binary that ships: the commands, the three
# libraries, and the profiler in Developer/.  -DAMINETXDUO_KEEP_SYMBOLS=ON keeps
# them, which is what a debugging session wants; the profiler does not need them,
# since it reads the linker map and the object files.  ssh comes from
# clients/dropbear/build.sh, outside this tree, and strips there (-k keeps).
option(AMINETXDUO_KEEP_SYMBOLS "Keep the symbol table in the built binaries" OFF)
# An LTO link writes one object per partition (bsdsocket.library.ltrans0.ltrans.o
# and on), and those, not the source objects, hold the code the map places and
# the static functions' names.  The pcrel check below deletes them after its
# pass.  -DAMINETXDUO_KEEP_LTO_TEMPS=ON keeps them, so geiger-report names every
# function of an LTO build from its map; the binaries do not change.
option(AMINETXDUO_KEEP_LTO_TEMPS "Keep the LTO partition objects for the profiler" OFF)

option(AMINETXDUO_TCPDEVICE "Build the TCP: AmigaDOS handler" ON)
if(AMINETXDUO_TCPDEVICE)
    add_compile_definitions(AMINETXDUO_TCPDEVICE)
endif()

# Multicast group membership, both families: nx_igmp_enable() and the five
# IPPROTO_IP socket options, plus NX_ENABLE_IPV6_MULTICAST and the five
# IPPROTO_IPV6 ones in an AMINETXDUO_IPV6 build.  On by default, because the
# programs this stack exists to run, SSDP/UPnP clients, a ported mDNS, open
# their own multicast sockets and get ENOPROTOOPT without it.  Global:
# src/netstack/ calls nx_igmp_enable(), port/netxduo-amiga/inc/nx_user.h reads
# this to size NX_IP, and src/bsdsocket/ carries the per-socket state; all
# three must agree about whether the membership exists.
#
# The v6 half joins without MLD, which there is none of in the vendored NetX
# Duo.  port/netxduo-amiga/inc/nx_user.h says what that does and does not buy.
#
# Off is the floor tier's answer (dist/make-dist.sh's 68000-minimal drawer).
# NetX Duo keeps a statistics counter set per protocol, and NOTHING IN THIS
# TREE READS ONE.  Checked by name across the whole repository, third_party
# excluded: nx_ip_total_packets_received, nx_ip_tcp_packets_sent,
# nx_ip_udp_packets_received, nx_icmp_pings_sent, nx_arp_requests_sent and
# their families were believed to be referenced nowhere.  See below: three of
# them are.  What `netstat -s` and
# `ShowNetStatus` print is our own ToolStats accounting, which is untouched.
#
# TWO FAMILIES ARE DELIBERATELY NOT HERE.  NX_DISABLE_PACKET_INFO: netstack.c
# reads nx_packet_pool_invalid_releases into ms_PoolBadRelease.
# NX_DISABLE_IP_INFO and NX_DISABLE_ICMP_INFO: tests/ipv6 asserts on them --
# "FAIL the reassembly is counted" (ipv6_frag) and "a report below the minimum
# link MTU is counted invalid" (ipv6_ptb). Both were caught by ctest and by
# nothing that could be read: a counter a test reads is a counter in use.
#
# 1,904 bytes of the minimal library, on a machine that keeps it resident.
#
# -DAMINETXDUO_NX_COUNTERS=ON puts them back, for a diagnostic build only.
# They are the only way to count a retransmit or a duplicate segment from
# inside the stack, and that question is open: the real-path profile spends
# 2.4-2.5% in _nx_tcp_socket_state_data_trim_front, which
# nx_tcp_socket_state_data_check.c:383 reaches only for data already
# acknowledged arriving a second time.  Without these there is no number for
# how much, only the cost of trimming it.  OFF is what ships and this changes
# nothing about it.
# NetX Duo's and ThreadX's argument validation: every public API has an _nxe_
# or _txe_ wrapper that checks the caller's pointers and handles before calling
# the real one.  ON is what ships, because a wrong argument from a program
# through bsdsocket.library should come back as an error and not as a jump
# through a null pointer on a machine with no MMU.
#
# The floor build turns it off.  Nothing outside this tree calls NetX Duo
# directly -- bsdsocket.library validates at its own vectors first -- so what
# the wrappers re-check there is what we already checked.  Worth 8,808 bytes
# measured on the micro arm, 7,788 of it NetX and 1,020 ThreadX.
# NetStackQuery() and NetStackControl(), the two PRIVATE vectors netstat,
# ShowNetStatus and CheckNetConfig read the live stack through.  They are the
# largest single file in the bsdsocket surface and they report; nothing routes
# a packet through them.
#
# The floor build answers both with ENOSYS, the way AMINETXDUO_BPF answers its
# five (src/bsdsocket/bpf.c:135).  The vectors stay in the table whatever the
# build -- an LVO that moved would be an ABI break -- so this removes the
# bodies and not the slots.  The shared command set is still installed; tools
# which require these private report vectors explain that the profile omits them.
# RFC 3542 ancillary data: IP_PKTINFO, IP_RECVDSTADDR and the IPv6 half, the
# control messages sendmsg() and recvmsg() carry beside the payload.
#
# The most entangled of these options -- five entry points reaching options.c,
# in6.c, socket.c, transfer.c and raw.c -- so each stub matches a convention the
# built version already has rather than inventing one:
#
#   bsd_cmsg_option()       1, "not ours" (cmsg.c:734), so options.c falls
#                           through to its own switch and IP_PKTINFO lands on
#                           the default that answers ENOPROTOOPT.
#   bsd_cmsg_parse()        0 with no control data, EINVAL with some -- exactly
#                           what the built version does with a cmsg it cannot
#                           recognise (cmsg.c:390-392 and :398).
#   bsd_cmsg_source_index() -1, its documented failure; unreachable anyway,
#                           because transfer.c:673 gates it on cs_Have and
#                           nothing can set that now.
#   bsd_cmsg_reset()        STILL ZEROES as_CmsgSticky.  transfer.c:1717 and
#                           :1781 read that struct whatever this option says.
option(AMINETXDUO_CMSG "Build RFC 3542 ancillary data" ON)
if(AMINETXDUO_CMSG)
    add_compile_definitions(AMINETXDUO_CMSG)
endif()

# TCP urgent data: MSG_OOB, SIOCATMARK and SIGURG.  No vector of its own -- it
# is a flag on send() and recv() and an ioctl -- so this gates oob.c and the
# three entry points transfer.c and socket.c reach it through.
#
# telnet is the classic caller.  The shared command set still installs it, but
# a micro stack cannot send or receive TCP urgent data.
#
# bsd_tcp_urgent_notify() stays a real function and is still handed to
# nx_tcp_socket_create() (socket.c:991, :1337); off, it is a no-op, so the
# callback registration is unchanged and socket.c is not edited.  MSG_OOB on
# send() answers ENOSYS and bsd_oob_take() reports no mark.
option(AMINETXDUO_OOB "Build TCP urgent data (MSG_OOB, SIOCATMARK)" ON)
if(AMINETXDUO_OOB)
    add_compile_definitions(AMINETXDUO_OOB)
endif()

# SOCK_RAW.  No vector of its own -- a raw socket is reached through socket()
# with a protocol number -- so what this gates is raw.c and the NetX Duo raw
# hook underneath it.  ping and traceroute are the callers; a floor drawer does
# not install them.
#
# socket(AF_INET, SOCK_RAW, n) fails with EPROTONOSUPPORT because bsd_raw_open()
# fails and socket.c:975 already returns -1 on that, so socket.c needs no edit.
#
# NX_ENABLE_IP_RAW_PACKET_FILTER goes with it (port/netxduo-amiga/inc/nx_user.h),
# which is the larger half: the filter changes the NX_IP layout and every
# translation unit sees it, so it is not something LTO can collect.

# The network monitoring hooks: AddNetMonitorHookTagList and its Remove, and
# the three internal helpers socket.c and transfer.c call to decide whether a
# hook wants to see a bind, a connect or a send.
#
# Off, bsd_netmon_have() is a function that returns FALSE and nothing else, so
# the three call sites -- transfer.c:1665, socket.c:1172 and socket.c:2393 --
# fold away entirely rather than testing a counter that can never be non-zero.
# That is why this option does not touch either file.
#
# bsd_netmon_dispatch() answers 0, which is "not denied": a hook that is not
# there cannot veto a bind or a connect.
option(AMINETXDUO_NETMONITOR "Build the network monitoring hooks" ON)
if(AMINETXDUO_NETMONITOR)
    add_compile_definitions(AMINETXDUO_NETMONITOR)
endif()

# Handing a socket from one task to another: ReleaseSocket, ReleaseCopyOfSocket
# and ObtainSocket, the inetd-style pattern where one process accepts and
# another serves.  ObtainServerSocket and ProcessIsServer are vectors of the
# same family and already answer ENOENT and FALSE in the built version, so they
# do not change.
#
# Off, ObtainSocket answers AMI_ENOENT -- the same code the built version gives
# for an id nobody released, which is exactly the situation, and which
# tcp_handler.c:400 already maps to ERROR_OBJECT_NOT_FOUND.  The two Release
# calls answer AMI_ENOSYS: they are handed a live socket, so "there is no such
# id" would be the wrong thing to say.
#
# bsd_handoff_init() still clears the list.  Nothing reads sb_Handoffs with the
# feature off, but library.c:566 already zeroes a child's copy and leaving the
# master's undefined would be a trap for whoever adds the next reader.

# The address-allocation message: CreateAddrAllocMessageA, its Delete, and the
# BeginInterfaceConfig/AbortInterfaceConfig pair a configuration program drives
# it with.  Four vectors and one internal helper.
#
# This is the interface Roadshow's own DHCP-style configurators use to ask the
# stack to bring an interface up asynchronously.  A floor machine is given a
# static address in DEVS:NetInterfaces and never runs one -- and with
# AMINETXDUO_DHCP off there is no client to drive it either.
#
# bsd_aam_busy() stays and answers FALSE.  library.c's expunge asks it whether
# a configuration is outstanding (library.c:1215); with nothing able to start
# one the answer is no, and the expunge proceeds as it should.
option(AMINETXDUO_ADDRALLOC "Build the AddressAllocationMessage interface" ON)
if(AMINETXDUO_ADDRALLOC)
    add_compile_definitions(AMINETXDUO_ADDRALLOC)
endif()

# The Roadshow routing API: AddRoute/ChangeRoute/DeleteRouteTagList and the
# GetRouteInfo/FreeRouteInfo pair.  Five vectors, no caller inside the library.
#
# THIS IS NOT THE STACK'S ROUTING.  A machine's own addresses and its default
# gateway come from DEVS:NetInterfaces through netstack.c and
# netstack_gateway.c, which are untouched by this; what goes is the interface
# a PROGRAM uses to add or delete a route at runtime.  A floor machine has one
# interface and one gateway and nothing to say about either.
#
# Off, the three TagList calls answer AMI_ENOSYS, GetRouteInfo() answers NULL
# (its documented failure) and FreeRouteInfo() accepts the NULL back.
# The interface-configuration and Roadshow-administration vectors: eleven of
# them, and no Aminet caller for any one.  The survey attributes 833 binaries
# and AddInterfaceTagList, ConfigureInterfaceTagList, RemoveInterface,
# if_nameindex, if_indextoname, if_freenameindex, AddDomainNameServer,
# RemoveDomainNameServer, SetDefaultDomainName, In_LocalAddr and In_CanForward
# score zero between them -- see docs/aminet-survey/lvo-usage.tsv.
#
# if_nametoindex and GetDefaultDomainName are NOT here: they have no Aminet
# caller either, but our own tools call them (own-tools.tsv), and a vector our
# shipped tools need is not dead because the corpus does not use it.
#
# Off, each answers the way the built version answers when it cannot do the
# job -- EINVAL, ENXIO, or 0 for "not one of ours" -- so no caller sees a
# return value it does not already handle.
option(AMINETXDUO_NETADMIN "Build the interface and Roadshow admin vectors" ON)
if(AMINETXDUO_NETADMIN)
    add_compile_definitions(AMINETXDUO_NETADMIN)
endif()

option(AMINETXDUO_ROUTING "Build the Roadshow AddRoute/DeleteRoute API" ON)
if(AMINETXDUO_ROUTING)
    add_compile_definitions(AMINETXDUO_ROUTING)
endif()

# Point-to-point SANA-II interfaces (#437): a PPP, SLIP, CSLIP or PLIP wire,
# or POINTTOPOINT=YES, carries raw IPv4 with no link header, no ARP and no
# IPv6, and DESTINATION= names the other end.  vpn.device, the OpenVPN
# port's tunnel, is one.  Off, POINTTOPOINT and DESTINATION are read and
# dropped with a note, as before, and nothing is defined: the compile lines,
# and so the images, are the ones the tree built before the option existed.
option(AMINETXDUO_PTP "Build point-to-point interface support" ON)
if(AMINETXDUO_PTP)
    add_compile_definitions(AMINETXDUO_PTP)
endif()

# getaddrinfo(), getnameinfo(), freeaddrinfo() and gai_strerror(): POSIX's
# protocol-independent name lookup.  Four vectors and no caller inside the
# library, which is what makes it separable at all.
#
# Off, all four answer through the vector table as usual -- getaddrinfo() and
# getnameinfo() with EAI_NONAME, a value every caller already handles because a
# name that does not resolve is the ordinary outcome they are written for.
# A program that predates the API uses gethostbyname(), which is in
# resolver.c and is not touched by this.
option(AMINETXDUO_ADDRINFO "Build getaddrinfo/getnameinfo" ON)
if(AMINETXDUO_ADDRINFO)
    add_compile_definitions(AMINETXDUO_ADDRINFO)
endif()

# GetNetworkStatistics() rides the same option: 4.4BSD's ipstat/tcpstat/
# udpstat/icmpstat is a report too, and an option each would be two names for
# one decision.
#
# Shipping profiles keep this on.  NetStackControl is not merely a report:
# AddNetInterface, Online and Offline use its private interface operations to
# change the persistent library task.  Disabling it in micro made the first
# AddNetInterface fail with ENOSYS, so an installed micro machine booted with
# no network even though S:Network-Startup was correct.  The option remains
# useful for API-floor builds whose purpose is to exercise the stubs.
option(AMINETXDUO_NETSTATUS
       "Build the live-stack reports: NetStackQuery/Control, GetNetworkStatistics" ON)
if(AMINETXDUO_NETSTATUS)
    add_compile_definitions(AMINETXDUO_NETSTATUS)
endif()

# OFF, AND THE DEFAULT MOVED ON A MEASUREMENT.  The `_nxe_*` and `_txe_*`
# wrappers validate pointers, IDs and caller context in front of every NetX Duo
# and ThreadX API entry, and the only caller of those APIs in this tree is this
# tree.  Six sittings on playhouse3, three arms position-balanced A B C C B A,
# five rounds each, three distinct library md5s printed before any round ran:
#
#     arm                          tcp-rx      tcp-tx
#     A  base                      5,957,717   3,183,053
#     B  A + the capture change     5,920,716   3,201,533
#     C  B + this option OFF        5,988,292   3,306,244
#
# C against B isolates it: +3.27% transmit, +1.14% receive.  C against A is
# +3.87% transmit.  The two arms' transmit samples do not overlap.  A NULL
# CONTROL THE SAME DAY -- four sittings against a byte-identical library --
# put the floor at 0.90% receive and 0.83% transmit, so the transmit figure is
# four times the noise and the receive one is at it.  Claim transmit; do not
# claim receive.
#
# WHY TRANSMIT AND NOT RECEIVE: the send path crosses more API entries per
# packet than the receive path does, and the profile agrees -- on a pure
# RECEIVE run the three visible shims are only 1.1% together
# (`_nxe_packet_allocate` 0.5, `_nxe_packet_release` 0.5,
# `_nxe_packet_transmit_release` 0.1).  Per rate-baseline.txt, a change that
# shortens the CPU path between an arriving ACK and the window reopening shows
# MORE on transmit than on receive, because a bulk send drains one or two
# frames a wake and per-wake fixed cost is a larger share of it.
#
# WHAT IS GIVEN UP: a NULL or a bad ID that would have come back NX_PTR_ERROR
# is undefined behaviour instead.  The `instr` arm builds it ON so both sides
# stay compiled, and micro/microcompat have shipped without it since the micro
# profile landed.
#
# CROSS ONLY, AND CI IS WHAT SAID SO.  The macro does not just remove a check,
# it changes WHICH SYMBOL the shipping source calls: `nx_arp_entry_delete()`
# expands to `_nxe_arp_entry_delete` with checking on and `_nx_arp_entry_delete`
# without it.  The host tier links a curated subset of NetX and stubs the rest
# BY ENTRY-POINT NAME -- fourteen `_nxe_*` stubs in test_dhcp6_host.c alone,
# and ten more host files do the same -- so flipping this under them broke the
# link in test_dhcp6 and fuzz_mdns with undefined references to
# `_nx_arp_entry_delete`, `_nxd_nd_cache_entry_set` and `_tx_timer_change`.
#
# The option is a property of the SHIPPED library; which name a stub must carry
# is a property of the harness.  So the definitions go to the cross build only,
# and the host tier keeps linking what it has always linked.
#
# MY LOCAL `tools/ci.sh host` PASSED BEFORE THE PUSH AND WAS WRONG: it reused a
# build directory configured before the flip, so the option never reached it.
# A clean configure is the only run that tests an option change.
option(AMINETXDUO_NX_ERROR_CHECKING
       "Compile NetX Duo and ThreadX argument checking" OFF)
if(NOT AMINETXDUO_NX_ERROR_CHECKING AND CMAKE_CROSSCOMPILING)
    add_compile_definitions(
        NX_DISABLE_ERROR_CHECKING
        TX_DISABLE_ERROR_CHECKING)
endif()

option(AMINETXDUO_NX_COUNTERS
       "Compile NetX Duo's TCP/UDP/ARP/RARP/IGMP counters, for diagnosis" OFF)
#
# THREE OF THE FIVE CAME BACK, 2026-09-08, BY THE RULE STATED ABOVE.
# "referenced nowhere" was wrong: TCP, UDP and ARP info are read by SHIPPED
# code on six paths, and every one of them was handing out zeros.
#
#   src/bsdsocket/netstats.c:71,93     GetNetworkStatistics NETSTATUS_tcp/udp
#   src/bsdsocket/netstatus.c:946,956,963  the extended ShowNetStatus block
#   src/bsdsocket/interfaces.c:315     the interface's ARP counters
#   src/netstack/netstack_rexx_vars.c:366,390  the ARexx host's variables
#
# NX_DISABLE_*_INFO guards only the INCREMENTS; nx_udp_info_get() still
# returns NX_SUCCESS (netstat.c:508-518 says so and prints "not enabled"
# instead).  So these four callers could not tell a quiet stack from a
# disabled counter, and neither could anything reading them.  Caught by
# tests/tools/run-ifquery.sh:502 -- "udpstat came back zeroed or the wrong
# size" -- against a guest that had just taken a DHCP lease from
# 192.168.1.1 over UDP.  That is the rule the IP and ICMP families are
# already exempt under: a counter a test reads is a counter in use.
#
# RARP and IGMP stay off.  Nothing reads them: no nx_rarp_info_get() or
# nx_igmp_info_get() call exists outside third_party/.
if(NOT AMINETXDUO_NX_COUNTERS)
    add_compile_definitions(
        NX_DISABLE_RARP_INFO
        NX_DISABLE_IGMP_INFO)
endif()

option(AMINETXDUO_MULTICAST "Build multicast membership (IGMP, IPv6 groups)" ON)
if(AMINETXDUO_MULTICAST)
    add_compile_definitions(AMINETXDUO_MULTICAST)
else()
    # Leaving mcast.c out is NOT enough to keep IGMP out of the link, whatever
    # src/bsdsocket/CMakeLists.txt used to say: nx_ipv4_packet_receive.c calls
    # _nx_igmp_multicast_check on every received datagram and
    # nx_ip_interface_detach.c calls _nx_igmp_multicast_interface_leave_internal,
    # both unconditionally, and between them they pulled 736 bytes of IGMP into
    # a build that cannot join a group.  The fork guards those two call sites on
    # NX_DISABLE_IGMP; with no group ever joined the check answered false and the
    # leave loop found nothing, so what is compiled out is what could not run.
    add_compile_definitions(NX_DISABLE_IGMP)
endif()

option(AMINETXDUO_TESTS "Build the on-Amiga test harnesses"           ON)

# ASan and UBSan over the host test tier.  The target has no MMU and no
# sanitizer runtime, so the lever is the host builds, which compile the real
# stack sources against the Linux/macOS shims.  Inert when cross-compiling for
# that reason; tools/ci.sh's sanitize stage is what turns it on.  A host whose
# compiler cannot link the ASan runtime for the requested flags (-m32 without
# a 32-bit libasan, macOS with -m32 at all) degrades to UBSan alone and says
# so; a compiler with neither is a hard error, because a sanitize build that
# sanitizes nothing would read as coverage.
option(AMINETXDUO_SANITIZE "Build the host test tier under ASan/UBSan" OFF)
if(AMINETXDUO_SANITIZE AND NOT CMAKE_CROSSCOMPILING)
    include(CheckCSourceCompiles)
    set(_san_flags -fsanitize=address,undefined -fno-sanitize-recover=all
                   -fno-omit-frame-pointer -g)
    set(CMAKE_REQUIRED_FLAGS "-fsanitize=address,undefined")
    check_c_source_compiles("int main(void){return 0;}" AMINETXDUO_SANITIZE_ASAN)
    unset(CMAKE_REQUIRED_FLAGS)
    if(NOT AMINETXDUO_SANITIZE_ASAN)
        set(CMAKE_REQUIRED_FLAGS "-fsanitize=undefined")
        check_c_source_compiles("int main(void){return 0;}" AMINETXDUO_SANITIZE_UBSAN)
        unset(CMAKE_REQUIRED_FLAGS)
        if(NOT AMINETXDUO_SANITIZE_UBSAN)
            message(FATAL_ERROR "AMINETXDUO_SANITIZE=ON but this compiler has"
                                " neither ASan nor UBSan for these flags")
        endif()
        set(_san_flags -fsanitize=undefined -fno-sanitize-recover=all
                       -fno-omit-frame-pointer -g)
        message(STATUS "sanitize: undefined only (no ASan runtime for these flags)")
    else()
        message(STATUS "sanitize: address,undefined")
    endif()
    add_compile_options(${_san_flags})
    add_link_options(${_san_flags})
elseif(AMINETXDUO_SANITIZE)
    message(STATUS "sanitize: inert in a cross build, the target has no runtime")
endif()

# The SANA-II raw-framing probe posts a CMD_READ with SANA2IOF_RAW and takes it
# straight back with AbortIO(). Commodore's a2065.device 2.16 does not abort it,
# so ami_sana2_open() never returns, verified under FS-UAE, 2026-07-25. Raw
# framing is off by default anyway (AMI_SANA2_RAW_DEFAULT), so the probe buys
# nothing but a hang; leave it off unless you are working on the raw path.
option(AMINETXDUO_SANA2_PROBE_RAW "Probe SANA-II devices for raw framing" OFF)
if(AMINETXDUO_SANA2_PROBE_RAW)
    add_compile_definitions(AMI_SANA2_PROBE_RAW=1)
else()
    add_compile_definitions(AMI_SANA2_PROBE_RAW=0)
endif()

# Count the ThreadX brackets bsdsocket.library takes and time them, reporting
# both to the serial log when a base closes.  OFF: it puts two ReadEClock()
# calls around the thing it is measuring.  It exists so that "how many brackets
# does one `fetch` cost, and what fraction of the wall clock are they?" can
# be answered by measurement rather than by arithmetic on a throughput delta --
# see the census note in src/bsdsocket/netx_call.c.
# Build tests/perf/prof: profverify, tcpprof and wireprof, three programs
# that link Geiger's PC sampler (third_party/geiger/src/sampler.c).  OFF, and
# it stays OFF, it is a tool for answering where the 78% of a transfer that
# tests/perf/perf_test.c cannot account for actually goes, not something the
# library ships.  It adds nothing to src/.  Geiger itself, the shipped
# profiler, is built in every cross configuration (tools/profiler).
option(AMINETXDUO_PROFILER "Build the sampler programs in tests/perf/prof" OFF)

# EIGHT PER CENT OF THE RECEIVE PROFILE SITS IN THREE SYMBOLS WHOSE CONTENTS
# THE TOOL CANNOT SEE.  `_bsd_recv_iov` 2.7 is bsd_recv_tcp() inlined into it
# -- static, one call site, transfer.c:1522 -- `_ami_sana2_rx_thread` 3.1 has
# the whole drain and ami_sana2_rx_complete() inside it, and
# `_ami_sana2_rx_post_slot` 2.4 swallows ami_sana2_rx_arm() and _mark().  A
# sample lands on the outermost surviving symbol, so reading those shares
# against the code they name gives cycle counts three to ten times what the
# visible statements can account for, and several ticks of this campaign were
# spent on exactly that arithmetic.
#
# -fno-inline-functions-called-once is the one that matters: at -Os GCC folds
# every static helper with a single caller, which is most of the receive path.
# The others keep the small leaf helpers separate too.
#
# THIS CHANGES WHAT IS BEING PROFILED.  Calls that the shipped image does not
# make are made here, so the SHARES move and the total rate falls.  It answers
# "which statement inside this blob" and nothing else -- never quote a share
# from a build with this on, and never compare one against a build without it.
option(AMINETXDUO_PROFILER_NOINLINE
       "Keep static helpers as their own symbols, so the profile can name them"
       OFF)
if(AMINETXDUO_PROFILER_NOINLINE)
    if(NOT AMINETXDUO_PROFILER)
        message(FATAL_ERROR
            "AMINETXDUO_PROFILER_NOINLINE needs AMINETXDUO_PROFILER=ON: it is "
            "an attribution aid for the sampler, not a build mode.")
    endif()
    add_compile_options(
        -fno-inline-functions-called-once
        -fno-inline-small-functions)
endif()

option(AMINETXDUO_NXCENSUS "Count and time the ThreadX bracket" OFF)
if(AMINETXDUO_NXCENSUS)
    add_compile_definitions(AMINETXDUO_NXCENSUS)
endif()

# Tag every ami_alloc() with the file and line it came from, and print what is
# still held when the stack tears down.  OFF, and byte-identical when off: the
# tags are string literals, and on this target string literals live in plain
# .text (the note at the head of src/tools/tool_devdiag.c), so a shipping
# binary would carry every one of them.
#
# ms_Live in aminetxduo/compat.h already says HOW MANY blocks are outstanding.
# This says WHICH, which is the question every leak found so far turned on.
# include/aminetxduo/alloccensus.h; the report is read by tools/alloc-census.sh.
option(AMINETXDUO_ALLOCCENSUS "Tag allocations and report the outstanding set" OFF)
if(AMINETXDUO_ALLOCCENSUS)
    add_compile_definitions(AMINETXDUO_ALLOCCENSUS)
endif()

# How many live allocations the census table holds.  Only meaningful with
# AMINETXDUO_ALLOCCENSUS; the report says `lost=` when it was not enough.
set(AMINETXDUO_ALLOCCENSUS_SLOTS "2048" CACHE STRING
    "Allocation census table size, a power of two")
if(AMINETXDUO_ALLOCCENSUS)
    add_compile_definitions(
        AMINETXDUO_ALLOCCENSUS_SLOTS=${AMINETXDUO_ALLOCCENSUS_SLOTS})
endif()

# Count how often the scheduling primitives are entered.  The PC sampler says
# where samples land; this says how many calls they landed in, and the two
# together give a cost per call.  OFF, and free when off, see the counter
# block in port/threadx-amiga/inc/tx_port.h.
option(AMINETXDUO_SCHEDCOUNT "Count the scheduling primitive calls" OFF)
if(AMINETXDUO_SCHEDCOUNT)
    add_compile_definitions(AMINETXDUO_SCHEDCOUNT)
endif()

# Keep the calling task's TX_THREAD between brackets instead of building and
# deleting one per call.  ON, and the OFF arm is the control: two libraries out
# of one tree differing in this one decision, which is how the before and after
# were measured.  src/bsdsocket/netx_call.c has the mechanism and the cost.
option(AMINETXDUO_NXCACHE "Cache the ThreadX adoption per task" ON)
if(NOT AMINETXDUO_NXCACHE)
    add_compile_definitions(AMINETXDUO_NXCACHE=0)
endif()

# PIN the TCP receive window at this many bytes, floor and ceiling together,
# instead of letting ami_bsd_tcp_window() size it from the packet pool and the
# live socket count.  Exists so that "is the window the limiter?" can be
# answered by building two libraries out of one tree and measuring, which is
# how tests/trace/ settled it, see the note on BSD_TCP_WINDOW in
# src/bsdsocket/bsdsocket_internal.h.  Empty means pool-derived, which is what
# ships; 8192 reproduces the fixed window that shipped before it.
# The receiver's window-update threshold, as a divisor of RCV.BUFF.  2 is
# RCV.BUFF/2, which ships.  BOTH SIDES ARE NOW MEASURED and 2 is an optimum:
#
#   divisor 1, announce only on a whole free buffer   4,134,551  -23.4%
#   divisor 2, RCV.BUFF/2, ships                      5,398,483      --
#   divisor 3, RCV.BUFF/3                             5,268,734   -2.4%
#
# a2065 / A1200, five rounds per arm, medians, the comparison arm rebuilt in
# the same sitting.  With RFC 1122's min(MSS, ...) term at -25.7% to -32.2%
# across three cards in the long note in
# third_party/netxduo/common/src/nx_tcp_fast_periodic_processing.c, the axis is
# characterised end to end: too many announcements and too few cost about the
# same quarter of the read path.  Do not sweep it again; the knob is kept so
# the answer stays reproducible, not because a better value is expected.
set(AMINETXDUO_WINDOW_UPDATE_DIVISOR "" CACHE STRING
    "Window-update threshold as a divisor of RCV.BUFF (default 2)")
if(NOT AMINETXDUO_WINDOW_UPDATE_DIVISOR STREQUAL "")
    add_compile_definitions(
        AMINETXDUO_WINDOW_UPDATE_DIVISOR=${AMINETXDUO_WINDOW_UPDATE_DIVISOR})
endif()

# The Exec priority boost a parked Task takes in _tx_amiga_thread_park().
# Empty or 1 keeps it, which is what ships.  0 equates the handoff priority
# with the band, which makes tx_thread_system_return.c:143 skip both of its
# SetTaskPri() calls -- that pair is 1.8% of the wire profile -- and gives up
# the strict-priority preempt in exchange, so the switch lands at the
# signaller's own Wait() instead of at its Signal().  A knob rather than an
# opinion: two libraries out of one tree, measured on the rig.
set(AMINETXDUO_HANDOFF_BOOST "" CACHE STRING
    "Exec priority boost while parked (1 keeps it, 0 removes it)")
if(NOT AMINETXDUO_HANDOFF_BOOST STREQUAL "")
    add_compile_definitions(AMINETXDUO_HANDOFF_BOOST=${AMINETXDUO_HANDOFF_BOOST})
endif()

# AND IT IS NOT THE LIMITER ON A DELAYED LINK EITHER, WHICH IS WHERE A WINDOW
# CAN ACT AT ALL.  The five-arm sweep above ran at 0 ms, where window over RTT
# bounds nothing, so it was fair to suspect it of the mistake "SACK (neutral)"
# made.  Asked at 50 ms with no loss, nine arms an arm, both builds against one
# recorded baseline so only the window differs:
#
#     metric        default    65535
#     read_kbs        538.0    534.0    -0.7%   (iqr 0.6%)
#     write_kbs       223.0    223.0    +0.0%
#     dropped_rx      158.0    133.0   -15.8%
#
# A bigger window trims drops and moves no data.  The prediction that motivated
# the run was half right and worth keeping: 26 KB over 50 ms is about 520 KB/s
# and read measured 538, so the window is very nearly binding -- but relieving
# it changed nothing, so something else holds at 538 against the ~690 this rig
# does at 0 ms.  That is open, and it is not the window.
set(AMINETXDUO_TCP_WINDOW "" CACHE STRING "Pin the TCP receive window, bytes")
if(NOT AMINETXDUO_TCP_WINDOW STREQUAL "")
    add_compile_definitions(BSD_TCP_WINDOW=${AMINETXDUO_TCP_WINDOW}
                            BSD_TCP_WINDOW_CEILING=${AMINETXDUO_TCP_WINDOW})
endif()

# Randomise the IP identification field.  OFF, and measured rather than assumed:
# NetX Duo draws it from NX_RAND once per transmitted datagram, NX_RAND here is
# a SHA-256 DRBG, and that is 5% of loopback throughput on the floor target.
# port/netxduo-amiga/inc/nx_user.h has the arms and says what ships instead.
# docs/RESEARCH.md 33.4.
option(AMINETXDUO_IP_ID_RANDOMIZATION "Randomise the IPv4 ID field" OFF)
if(AMINETXDUO_IP_ID_RANDOMIZATION)
    add_compile_definitions(AMINETXDUO_IP_ID_RANDOMIZATION)
endif()

# TCP keepalive's idle timer, in SECONDS.  Empty keeps NetX Duo's default of
# 7200, two hours, which is BSD's and is what ships.  It exists because a
# two-hour timer cannot be observed inside an emulator run: the keepalive arm
# in docs/RESEARCH.md 33.1 is built with 5 so that tests/tcpdrill can watch the
# probe leave.  nx_tcp.h guards the macro with #ifndef, so this reaches it
# without nx_user.h having to hold a number nobody ships.
set(AMINETXDUO_TCP_KEEPALIVE_INITIAL "" CACHE STRING
    "TCP keepalive idle timer in seconds (default 7200)")
if(NOT AMINETXDUO_TCP_KEEPALIVE_INITIAL STREQUAL "")
    add_compile_definitions(
        NX_TCP_KEEPALIVE_INITIAL=${AMINETXDUO_TCP_KEEPALIVE_INITIAL})
endif()

# RFC 1323 window scaling.  The note in port/netxduo-amiga/inc/nx_user.h says
# what it needed before it could be turned on and what turning it on measured.
#
# Build with -DAMINETXDUO_TCP_WINDOW_SCALING=OFF to take it out.
#
# It is an option for the same reason AMINETXDUO_TCP_WINDOW above is: "what
# does it cost and what does it buy?" is answerable only by building libraries
# out of ONE tree that differ in this alone, and this is how those arms were
# taken.  It changes the layout of NX_TCP_SOCKET, so it cannot be a per-target
# define.
option(AMINETXDUO_TCP_WINDOW_SCALING "Offer the RFC 1323 window scale option" ON)
if(AMINETXDUO_TCP_WINDOW_SCALING)
    add_compile_definitions(AMINETXDUO_TCP_WINDOW_SCALING)
endif()

# RFC 1323 section 3 timestamps, on every segment once both SYNs carry the
# option.  Also a layout change to NX_TCP_SOCKET, so also whole-tree.  It costs
# twelve bytes of every segment that carries data -- MSS 1460 becomes 1448 on a
# 1500-byte link -- and it is parsed on every arriving segment, which the wire
# profile shows as nx_tcp_timestamp_option_get at 1.8%.
#
# OFF BY DEFAULT since the measurement below.  READ THE WORKLOAD CAVEAT FIRST.
#
# The note that used to sit here said the read rate "does not move", and it
# named its instrument: run-fitzbench.sh, a file copy over a link with
# latency.  The measurement below is tools/check-rate.sh, which is bulk iperf.
# THOSE ARE DIFFERENT WORKLOADS AND BOTH CLAIMS CAN BE TRUE.  This option was
# flipped on the iperf figure alone; run-fitzbench.sh cannot run on the lab rig
# (tests/HARNESSES:265 -- the fitz-serve peer is absent from both machines), so
# the file-copy read rate is UNMEASURED for this change.  That is the workload
# the one external report of a read regression was taken on.  Do not read the
# table below as covering it.
#
# Three sittings of tools/check-rate.sh, five rounds each, medians, comparison
# point rebuilt in the same sitting:
#
#   sitting   read ON      read OFF     delta
#   q2        4,998,825    5,336,530    +6.8%
#   q3        4,982,103    5,251,218    +5.4%
#
# Two same-code baselines in different sittings came out 0.29% apart, so a
# median of five rounds resolves well under one per cent and both deltas are
# real.  The write rate moves with it, +5.3% and +3.9% on the same two arms.
#
# What is given up is PAWS and RFC 1323 round-trip timing.  PAWS guards against
# a wrapped sequence number, which at five megabits needs about two hours of
# continuous transfer on one connection to become possible at all, and the
# retransmit timer falls back to Karn's algorithm on unretransmitted segments.
# Neither is worth six per cent of the read rate on this machine.
#
# Build with -DAMINETXDUO_TCP_TIMESTAMP=ON to put it back.
option(AMINETXDUO_TCP_TIMESTAMP "Offer the RFC 1323 timestamps option" OFF)
if(NOT AMINETXDUO_TCP_TIMESTAMP)
    add_compile_definitions(AMINETXDUO_TCP_TIMESTAMP_OFF)
endif()

# Acknowledge every Nth data segment instead of the byte-threshold policy.
# The policy that ships is the else arm of nx_tcp_socket_state_data_check.c:
# an acknowledgment leaves when half the receive buffer is outstanding, see
# the NX_TCP_ACK_EVERY_N_PACKETS note in port/netxduo-amiga/inc/nx_user.h for
# why a segment count was retired.  Empty means that policy; a number brings
# the vendored counter arm back with that N, which is how one tree measures
# the two against each other on a machine the X-Surf sweep never ran on.
#
# BOTH DIRECTIONS ARE CLOSED, AND N=1 IS NOT THE WHOLE OF IT.  The refuted note
# says only "N=1 is -23% rx", which reads as though some larger N were still
# open.  It is not, and neither half needs a rig to see:
#
#   MORE ACKs than ships.  The byte threshold sends one when half the receive
#   buffer is outstanding -- about 26 KB of window against a 1460-byte segment,
#   so roughly every ninth segment.  Every N below that is MORE acknowledgment
#   traffic, in the same direction as the N=1 arm that cost 23% of receive.
#   N=2, 3, 4 are all on that side of the default.
#
#   FEWER ACKs than ships.  An N above nine is fewer, and that direction is
#   already measured next door: the window-update divisor sweep put 3 at -2.4%
#   against the 2 that ships, and a window update IS the acknowledgment that
#   reopens the sender.  Withholding them starves the far end faster than it
#   saves us the send.
#
# So the knob stays empty and this is why, rather than "N=1 was bad".
set(AMINETXDUO_TCP_ACK_EVERY_N ""
    CACHE STRING "ACK every Nth data segment instead of the byte threshold")
if(NOT AMINETXDUO_TCP_ACK_EVERY_N STREQUAL "")
    add_compile_definitions(
        NX_TCP_ACK_EVERY_N_PACKETS=${AMINETXDUO_TCP_ACK_EVERY_N})
endif()

# Lazy SANA-II transmit-completion collection, and what ships.  The arm this
# replaced signalled a reader per completed CMD_WRITE; during a bulk receive
# that wake preempts the thread emitting the acknowledgment to collect a reply
# the next send's own reap walk would have collected anyway, measured at
# ~0.7 ms of exec glue and two scheduler transitions per acknowledgment on the
# A1200.  ON parks the reply port PA_IGNORE while sends flow and moves the
# quiet-link safety net, the lesson in sana2_tx.c's header, to a one-tick timer
# that bounds any completion's collection at ~20 ms.  Behaviour, not layout, so
# it could be per-target; whole-tree like its neighbours so one flag is one arm
# of an A/B.
#
# UNVERIFIED ON REAL HARDWARE AS OF 2026-08-27, AND THE ONE MACHINE THAT CAN
# SAY IS amiga-1200 (192.168.1.219), a PiStorm32-accelerated A1200.  What this
# option removes is CPU work -- exec glue and scheduler transitions -- and that
# machine's CPU is enormously faster than its chipset, its Gayle bus and its
# 3c589, so the cost this exists to remove is the cost that got cheap there.
# The emulated win may shrink or invert.  A measurement is running; until it
# reports, this default rests on emulation alone.
#
# WHAT MOVED THE DEFAULT.  A1200 at 68020 under Amiberry, bridged, three cards,
# three interleaved rounds of tests/perf/run-fitzbench.sh -k 512 -r 3 against
# playhouse4, ON and OFF alternating inside one block:
#
#   a2065          read 530.7 vs 498.7 KB/s  +6.4%   write +2.3%
#   ariadne2       read 442.0 vs 430.7 KB/s  +2.6%   write +2.2%
#   ne2000_pcmcia  read 466.5 vs 446.7 KB/s  +4.4%   write +1.2%
#
# Every round on every card is above its OFF neighbour, and the read figure is
# the one the project compares on.  Build with -DAMINETXDUO_TX_LAZY_COLLECT=OFF
# to take it out; the `pathswap` arm in tools/ci.sh is what compiles that side.
option(AMINETXDUO_TX_LAZY_COLLECT
       "Collect TX completions lazily, signalling only on a quiet link" ON)
if(AMINETXDUO_TX_LAZY_COLLECT)
    add_compile_definitions(AMINETXDUO_TX_LAZY_COLLECT)
endif()

# Complete a waiting stream recv() directly on the IP thread.  The shipped
# design wakes the caller per receive notify and lets it re-enter the library
# to dequeue -- the budget's fetch leg, ~7.3 ms of wall behind the burst on
# the A1200.  ON has the blocking caller publish its buffer and park in a
# plain Wait(); the receive notify, already on the IP thread with the
# protection mutex held, dequeues, copies into that buffer and posts the one
# boundary Signal, so the caller returns without re-entering NetX and the
# window credit reopens at settle time instead of fetch time.  Anything but
# the plain blocking stream read (MSG_PEEK, MSG_WAITALL, OOB, non-blocking,
# finite timeouts) declines and takes the shipped path unchanged.
#
# WHY THE DEFAULT DID NOT MOVE.  A1200 at 68020 under Amiberry, bridged,
# ON and OFF alternating inside one block:
#
#   run-fitzbench.sh -k 512 -r 3, three rounds, read KB/s, ON vs OFF
#     a2065          492.0 vs 498.7   -1.3%
#     ariadne2       425.0 vs 430.7   -1.3%
#     ne2000_pcmcia  423.7 vs 446.7   -5.1%
#   tests/tools/run-iperf.sh tcp-rx (a plain BLOCKING recv, the shape this
#   fork serves), four rounds, bit/s, ON vs OFF: 4650914 vs 4680660, -0.6%,
#   inside the +-0.6% one-block spread and not the same sign in every round.
#
# The coverage counter says why, from an RXPROBE build of the same tcp-rx arm:
# `direct: 4 completed on the IP thread, 1125 classic dequeues`.  The fork is
# entered only on the FIRST iteration of the fill loop and only when the
# socket is empty at the call (transfer.c's `copied == 0` gate, and the pump
# declining in rxdirect.c when a packet is already queued).  A 68020 is the
# slow end of a bulk transfer, so the socket is nearly always non-empty when
# recv() is called and the buffer's remaining packets are classic by
# construction: it fires on 0.35% of dequeues and cannot move a bulk figure.
#
# THAT MEASUREMENT HAS NOW BEEN MADE, and it does not revisit anything.
# tests/perf/run-reqresp.sh against playhouse2, clean link, 30 fetches, five
# runs a side, both builds made in one sitting:
#
#     OFF   380  380  380  340  380   median 380 ms
#     ON    400  420  380  460  400   median 400 ms
#
# ON is about five per cent SLOWER on the very workload it was supposed to
# suit, and noisier with it -- 380..460 against 340..380.  So the request and
# response case agrees with the bulk case and the default stays OFF.
#
# The first single run said the opposite, 440 against 420, which is why it got
# five: max_ms is 20 on every run, so one fetch landing in another quantum is
# the whole of a 20 ms difference.
#
# The `copied > 0` continuations were once written down here as the untested
# remainder.  They are not: the code answers it without a rig.  This fork does
# NOT remove a copy: bsd_rxdirect_pump() extracts into the user buffer
# (rxdirect.c:59) exactly as the classic path does (transfer.c:1215), so both
# shapes copy the payload once.  If anything the fork is on the SLOWER
# extractor -- the classic path goes through bsd_packet_extract(), the inline
# single-fragment fast path that bottoms out in the tuned m68k memcpy, while
# the fork still calls the generic chain-walking
# nx_packet_data_extract_offset().  All it can
# ever save is the wakeup: the IP thread copies and signals, instead of
# queueing and signalling a caller that then copies.  A continuation iteration
# passes NX_NO_WAIT -- `now` is `wait` only while `first` or under MSG_WAITALL
# (transfer.c:1112, `first` cleared at :1235), and the fork's own gate excludes
# MSG_WAITALL -- so a continuation never parks and has no wakeup to elide.
# Completing one on the IP thread would also run the copy inside the receive
# notify with the protection mutex held, delaying the next segment.  So the fork is a latency change, not a bandwidth one, which is
# also why measuring it 5 per cent slower on a bandwidth-bound path is not the
# contradiction it reads as: what it buys applies to 0.35 per cent of dequeues,
# what it costs is arm-and-disarm bookkeeping on every blocking recv.
option(AMINETXDUO_RX_DIRECT_COMPLETE
       "Complete a waiting stream recv() directly on the IP thread" OFF)
if(AMINETXDUO_RX_DIRECT_COMPLETE)
    add_compile_definitions(AMINETXDUO_RX_DIRECT_COMPLETE)
endif()

# RFC 2018 selective acknowledgment on the receive side.  Also a layout change
# to NX_TCP_SOCKET, so also whole-tree.  Both arms of a with/without
# measurement come out of one tree the same way as the option above.
#
# IT IS CARRYING THE LOSSY CASE, AND THE LEDGER SAID "NEUTRAL".  That verdict
# came off a CLEAN link, where SACK cannot do anything by construction, and it
# reads as an invitation to save the per-segment parse.  Measured on the
# workload it exists for -- tests/perf/run-lossgate.sh, nine arms, counters
# build, same baseline both ways:
#
#     metric        SACK=ON   SACK=OFF
#     read_kbs        314.0      96.0    -69%, a third of the rate
#     write_kbs     2,527.0   1,286.0    -49%, and FAIL against baseline
#     dropped_rx       13.0      84.0    6.5x the receive drops
#     verdict          PASS      FAIL
#
# Those are three to six times, against a gate whose own spread is 10-28%
# interquartile, so nothing but SACK accounts for them.  It earns its
# per-packet cost many times over the moment a packet goes missing.  DO NOT
# turn it off to buy back parse time on a clean-link profile.
option(AMINETXDUO_TCP_SACK "Report out-of-order data in RFC 2018 SACK blocks" ON)
if(NOT AMINETXDUO_TCP_SACK)
    add_compile_definitions(AMINETXDUO_TCP_SACK_OFF)
endif()

# RFC 6298 round-trip time estimation, so the retransmission timer starts from
# a measured base rather than a fixed second.  Another NX_TCP_SOCKET layout
# change, so whole-tree for the same reason as the two above.
option(AMINETXDUO_TCP_RTT "Estimate the retransmission timeout per RFC 6298" ON)
if(NOT AMINETXDUO_TCP_RTT)
    add_compile_definitions(AMINETXDUO_TCP_RTT_OFF)
endif()

# Software segmentation trades code and a larger pool for fewer TCP calls.
# The micro preset omits it; checksum and other interface capabilities remain.
option(AMINETXDUO_TCP_GSO "Batch TCP segments on capable interfaces" ON)
if(AMINETXDUO_TCP_GSO)
    add_compile_definitions(AMINETXDUO_TCP_GSO)
endif()

# Batched transmit (ANXD_S2F_TX_BATCH): each copied TCP GSO block goes to a
# device that offers it, anxgenet.device, as one write, and the device cuts
# the frames.  Code in the library and the drivers, and 64 KB more of the
# GENET's transmit ring; it needs TCP GSO.  The micro preset omits it, and
# then the library never asks for it and no driver offers it.
option(AMINETXDUO_TX_BATCH "Send each copied TCP GSO block as one batched write" ON)
if(AMINETXDUO_TX_BATCH AND AMINETXDUO_TCP_GSO)
    add_compile_definitions(AMINETXDUO_TX_BATCH)
endif()

# RFC 5827 early retransmit: below four segments in flight, three duplicate
# acknowledgments cannot happen, so the threshold drops to what the flight can
# reach.  No layout change, but a with/without measurement wants the whole tree
# built the same way, like the options above.
option(AMINETXDUO_TCP_EARLY_RETRANSMIT "Lower the fast retransmit threshold on a small flight, RFC 5827" ON)
if(NOT AMINETXDUO_TCP_EARLY_RETRANSMIT)
    add_compile_definitions(AMINETXDUO_TCP_EARLY_RETRANSMIT_OFF)
endif()

# RFC 8985 section 7.2 tail loss probe: one extra transmission two round trips
# after the last acknowledgment, instead of waiting out the timeout.  An
# NX_TCP_SOCKET layout change, so whole-tree.
option(AMINETXDUO_TCP_LOSS_PROBE "Probe for a lost tail segment before the timeout, RFC 8985" ON)
if(NOT AMINETXDUO_TCP_LOSS_PROBE)
    add_compile_definitions(AMINETXDUO_TCP_LOSS_PROBE_OFF)
endif()

# What ami_log_level() STARTS at: 0 = errors only ... 4 = trace.  Empty keeps
# compat.c's own default (WARN in release, DEBUG when AMINETXDUO_DEBUG is set).
# A running machine is turned up with ENV:ANXDLOGLEVEL, not with this.
set(AMINETXDUO_LOG_LEVEL "" CACHE STRING "Where ami_log() verbosity starts (0..4)")
if(NOT AMINETXDUO_LOG_LEVEL STREQUAL "")
    add_compile_definitions(AMINETXDUO_LOG_LEVEL=${AMINETXDUO_LOG_LEVEL})
    set(_aminetxduo_log_level_shown "${AMINETXDUO_LOG_LEVEL}")
elseif(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(_aminetxduo_log_level_shown "3 (debug)")
else()
    set(_aminetxduo_log_level_shown "1 (warn)")
endif()

set(AMINETXDUO_THREADX  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/threadx")
set(AMINETXDUO_NETXDUO  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/netxduo")

if(NOT EXISTS "${AMINETXDUO_THREADX}/common/inc/tx_api.h")
    message(FATAL_ERROR "Submodules missing. Run: git submodule update --init --recursive")
endif()

# ---------------------------------------------------------------- version --
#
# Must come after the submodule paths above: it reads nx_api.h and tx_api.h,
# checks them against the pins it records, and generates
# ${CMAKE_BINARY_DIR}/include/aminetxduo/version.h.
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/AmiNetXDuoVersion.cmake")

# ------------------------------------------------------------ include sets --

# The port headers (tx_port.h, nx_port.h, nx_user.h) must come FIRST on the
# include path, ThreadX and NetX Duo pick their port up by plain #include.
set(AMINETXDUO_PORT_INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/port/threadx-amiga/inc"
    "${CMAKE_CURRENT_SOURCE_DIR}/port/netxduo-amiga/inc")

set(AMINETXDUO_CORE_INCLUDES
    ${AMINETXDUO_PORT_INCLUDES}
    "${AMINETXDUO_THREADX}/common/inc"
    "${AMINETXDUO_NETXDUO}/common/inc"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    # Generated <aminetxduo/version.h> lives here, alongside the hand-written
    # headers of the same prefix.
    "${CMAKE_BINARY_DIR}/include")

if(AMIGA_NDK_INCLUDE)
    # One public socket ABI for the stack and every application we build.
    # These two headers are staged unchanged into the Developer drawer;
    # never modify the shared compiler cache to select a different ABI.
    list(APPEND AMINETXDUO_CORE_INCLUDES
        "${CMAKE_CURRENT_SOURCE_DIR}/developer/netinclude")
    list(APPEND AMINETXDUO_CORE_INCLUDES "${AMIGA_NDK_INCLUDE}")
endif()

# ------------------------------------------------------- vendored libraries --

file(GLOB THREADX_SOURCES "${AMINETXDUO_THREADX}/common/src/*.c")
file(GLOB NETXDUO_SOURCES "${AMINETXDUO_NETXDUO}/common/src/*.c")

if(NOT AMINETXDUO_IPV6)
    # Keep the IPv6 objects out of the floor build (~30 KB, docs/RESEARCH.md §5.4).
    list(FILTER NETXDUO_SOURCES EXCLUDE REGEX "/(nx_icmpv6|nx_ipv6|nx_nd|nx_mld)_")
endif()

# src/net68k/ supplies _nx_ip_checksum_compute(), so the vendored object must
# not.  This is the mechanism for replacing a NetX Duo inner loop without
# editing third_party/: drop the file from the glob and every internal caller
# resolves to ours instead.  See src/net68k/n68k_checksum.c for what changes
# (the loop) and what deliberately does not (everything else).
#
# Turning the option OFF restores the vendored object and drops net68k's hook.
# That is how the before/after measurements in docs/RESEARCH.md were taken --
# two libraries built from one tree, differing in this one file, and it is
# the way to bisect a suspected checksum bug from the outside.
option(AMINETXDUO_NET68K_CHECKSUM
       "Replace NetX Duo's IP checksum with src/net68k's" ON)

if(AMINETXDUO_NET68K_CHECKSUM)
    list(FILTER NETXDUO_SOURCES EXCLUDE REGEX "/nx_ip_checksum_compute\\.c$")
endif()

# The same mechanism again, for the source address selection: src/ipv6 supplies
# _nxd_ipv6_interface_find(), so the vendored object must not.  Unconditional
# rather than behind AMINETXDUO_IPV6, because the vendored file is #ifdef
# FEATURE_NX_IPV6 end to end and compiles to nothing in the floor build, where
# src/ipv6 is not added either.  There is no option to turn this off: the
# vendored routine is not a second implementation to compare against, it is
# the first-match walk docs/CONFORMANCE.md had a row for.
list(FILTER NETXDUO_SOURCES EXCLUDE REGEX "/nxd_ipv6_interface_find\\.c$")

# Verify receive checksums in the driver glue and tell NetX Duo, through
# NX_ENABLE_INTERFACE_CAPABILITY, not to walk them again.
#
# ami_sana2_copy_to_buff() reads every longword of the frame anyway, so it sums
# as it copies and the slot carries an answer nothing paid a second pass for;
# n68k_rx_verify_sum() checks the datagram against it.  A slot that could not
# sum (odd on one side, or no slot) falls back to n68k_rx_verify(), which walks
# and costs a second parse of the IP header.  src/net68k/n68k_rx_verify.c.
#
# It needs the fork's per-packet capability check: upstream NetX Duo consults
# only the interface flag, which would leave the glue answerable for frames it
# cannot verify.
#
# ON: this gates the fused copy-and-sum itself, not just the verify. Built OFF
# from a0f0c3e until now, which compiled the fusion out of every default build
# and left the receive path copying and then walking the same bytes again.
#
# MEASURED 2026-09-05 on playhouse3, five bridged rounds each way, both builds
# made in one sitting:
#
#     RX_VERIFY   tcp-rx      tcp-tx      bsdsocket.library
#     ON          5,006,222   2,664,507   351,292
#     OFF         4,741,319   2,574,317   348,340
#
# 5.6 per cent of receive and 3.5 of transmit, for 2,952 bytes.  Transmit
# moves because a transmit run still takes its ACKs through the receive path,
# so a cheaper receive feeds the sender.  This is the only knob measured so
# far that moves the rate at all: RX_RUN_MAX at 8, 16 and 32 lands inside the
# round-to-round spread, and every transmit-side knob is masked by the rig's
# 4.5 ms round trip (tests/perf/rate-baseline.txt).
option(AMINETXDUO_RX_VERIFY
       "Verify receive checksums in the SANA-II glue" ON)

if(AMINETXDUO_RX_VERIFY)
    add_compile_definitions(AMINETXDUO_RX_VERIFY)
endif()

# The first optional SANA-II receive capability is deliberately independent
# of GRO: a driver may verify a frame's IP and TCP/UDP checksums while copying
# it and set ANXD_S2_RXF_VERIFIED without tracking flows or chaining packets.
# The ordinary RX_VERIFY pass remains the fallback for every other driver.
option(AMINETXDUO_RX_CHECKSUM_OFFLOAD
       "Use driver-verified receive checksums when negotiated" ON)

if(AMINETXDUO_RX_CHECKSUM_OFFLOAD AND NOT AMINETXDUO_RX_VERIFY)
    message(STATUS "AMINETXDUO_RX_CHECKSUM_OFFLOAD is off: it needs AMINETXDUO_RX_VERIFY")
    set(AMINETXDUO_RX_CHECKSUM_OFFLOAD OFF)
endif()
if(AMINETXDUO_RX_CHECKSUM_OFFLOAD)
    add_compile_definitions(AMINETXDUO_RX_CHECKSUM_OFFLOAD)
endif()

# GRO is stack-side.  The SANA-II glue verifies each eligible TCP frame from
# the sum its ordinary CopyToBuff hook already made, matches stream headers,
# and chains up to AMI_SANA2_GRO_MAX frames.  A negotiated hardware/device
# verdict skips the verification work but is not required.  Measured
# 2026-09-15, A1200 + PiStorm32, anxgenet.device, iperf into the Amiga:
# 142 -> 186 Mbit/s.
option(AMINETXDUO_GRO
       "Receive offload: coalesce contiguous TCP segments in SANA-II" ON)

if(AMINETXDUO_GRO AND NOT AMINETXDUO_RX_VERIFY)
    # Not an error: the norxverify CI arm turns the verify path off alone,
    # and a build that cannot verify every original cannot safely chain them.
    message(STATUS "AMINETXDUO_GRO is off: it needs AMINETXDUO_RX_VERIFY")
    set(AMINETXDUO_GRO OFF)
endif()
if(AMINETXDUO_GRO)
    add_compile_definitions(AMINETXDUO_GRO)
endif()

# ANXD_CMD_RX_BATCH: the reader posts one request per burst of received
# frames instead of one CMD_READ per frame, on a driver that delivers bursts
# (anxgenet.device; the classic cores refuse it).  Measured 2026-09-20, A1200
# + PiStorm32, iperf into the Amiga: 399 -> 805 Mbit/s.  Off in the micro
# profile, whose machines have no such card.
option(AMINETXDUO_RX_BATCH
       "Receive in batches: one IORequest per burst on a bursting driver" ON)

if(AMINETXDUO_RX_BATCH)
    add_compile_definitions(AMINETXDUO_RX_BATCH)
endif()

# Transmit runs: a send() of several segments brackets its writes so a
# driver that negotiated ANXD_S2F_TX_MORE (anxgenet.device) starts them
# together and the peer acknowledges pairs.  Measured 2026-09-20, A1200 +
# PiStorm32, iperf out of the Amiga: 364-371 -> 412-430 Mbit/s.  Off in the
# micro profile with the batch, for the same machines.
option(AMINETXDUO_TX_RUN
       "Transmit runs: a multi-segment send() leaves the wire together" ON)

if(AMINETXDUO_TX_RUN)
    add_compile_definitions(AMINETXDUO_TX_RUN)
endif()

# Opt-in per-socket small-write cork: setsockopt(TCP_NODELAY, 0) holds
# sub-segment writes on the socket for up to a tick and sends them as one
# segment (src/bsdsocket/cork.c).  A layout change to NX_IP and AmiSocket, so
# whole-tree.  OFF: none of it is compiled and TCP_NODELAY=0 stays EINVAL.
option(AMINETXDUO_TCP_CORK
       "Per-socket small-write cork behind setsockopt(TCP_NODELAY, 0)" OFF)

if(AMINETXDUO_TCP_CORK)
    add_compile_definitions(AMINETXDUO_TCP_CORK)
endif()

# The cork's append fast path: a write that fits the pending segment is copied
# without entering the ThreadX bracket.  The bracket is ~4% of a small write's
# CPU; the coalescing is the rest, so this stays off until it is measured.
option(AMINETXDUO_TCP_CORK_FASTPATH
       "Cork appends outside the ThreadX bracket (needs AMINETXDUO_TCP_CORK)"
       OFF)

if(AMINETXDUO_TCP_CORK AND AMINETXDUO_TCP_CORK_FASTPATH)
    add_compile_definitions(AMINETXDUO_TCP_CORK_FASTPATH)
endif()

# anxzz9000.device, the MNT ZZ9000's Ethernet on the fork's firmware, is
# built by every configuration (its code and tests stay compiled) but goes
# into the release payload and the archive only when this is ON.  It is OFF
# while the A3000 still freezes under a long receive on it (2026-09-20,
# docs/plans/zz9000-ethernet.md); the Installer treats the file as optional
# and never resolves a ZZ9000 to it when the archive does not carry it.
option(AMINETXDUO_ZZ9000
       "Ship anxzz9000.device in the release archive" OFF)

# The four rxverify counters that fire on every received frame, inside the
# protection hold.  Off by default; see src/net68k/net68k.h.  The error and
# skip counters are unconditional and do not need this.
option(AMINETXDUO_RX_VERIFY_STATS
       "Count rxverify fast-path hits per frame (diagnostic, costs receive)"
       OFF)

if(AMINETXDUO_RX_VERIFY_STATS)
    add_compile_definitions(AMINETXDUO_RX_VERIFY_STATS)
endif()

add_library(threadx STATIC ${THREADX_SOURCES})
target_include_directories(threadx PUBLIC
    ${AMINETXDUO_PORT_INCLUDES} "${AMINETXDUO_THREADX}/common/inc")

# ---------------------------------------------------------------------------
# The hot translation units, at -O2.
#
# Everything else stays -Os; see the note at the top of this file.  These were
# picked from a ranked profile of an A600 fitz transfer and from Geiger WATCH
# over the copy routine, which named its callers.  -O2 mainly buys inlined
# small copies here: at -Os GCC calls memcpy for a 20-byte struct assignment,
# and nx_tcp_socket_packet_process does exactly that once per received packet.
#
# AMINETXDUO_HOT_O2=OFF puts them back at -Os, which is the comparison to make
# when deciding whether the size is worth it.
# ---------------------------------------------------------------------------
option(AMINETXDUO_HOT_O2 "Build the profiled hot paths at -O2" ON)

set(AMINETXDUO_HOT_SOURCES
    "${AMINETXDUO_NETXDUO}/common/src/nx_tcp_socket_packet_process.c"
    "${AMINETXDUO_NETXDUO}/common/src/nx_tcp_socket_send_internal.c"
    "${AMINETXDUO_NETXDUO}/common/src/nx_tcp_socket_state_ack_check.c"
    "${AMINETXDUO_NETXDUO}/common/src/nx_tcp_packet_process.c"
    "${AMINETXDUO_NETXDUO}/common/src/nx_packet_data_append.c"
    "${AMINETXDUO_NETXDUO}/common/src/nx_packet_data_extract_offset.c"
    "${AMINETXDUO_NETXDUO}/common/src/nx_packet_allocate.c"
    "${AMINETXDUO_NETXDUO}/common/src/nx_packet_release.c")

# nx_tcp_socket_state_data_trim_front.c was in this list from 7fa4ad6 and does
# not exist; the function lives in nx_tcp_socket_state_data_check.c, so the
# entry warned into a configure log and built at -Os for as long as it was
# here.  Naming the real file costs 484 bytes and measures worse -- that
# function goes 49 samples to 59, wire 421/445 to 420/430 -- so the entry is
# gone rather than corrected.  The warning is fatal now.
#
# MEASURED AND NOT TAKEN, 2026-08-07.  With the receive fusion on the ranking
# is ours rather than NetX Duo's -- ami_sana2_rx_thread 3.8% against 1.8% for
# the largest NetX Duo entry -- so the obvious move was to add our sana2,
# transfer, select and rx_verify files, four ThreadX scheduler and mutex files,
# and two more NetX Duo ones.  Eleven files, +7444 bytes, A1200 wire:
#
#     wire 422/446 against 421/445, total samples 2476 against 2486
#
# Nothing, for 2.4% of the library.  The per-function counts moved (recv_iov
# +11, rx_verify_sum +12, mutex_put +18) with the total flat, which is code
# being inlined from one name into another and not work going away.
#
# Our files compile in subdirectories, so adding them needs the source
# property to carry a DIRECTORY, and that directory has to be added first --
# the list would have to be applied below add_subdirectory(), not here.  That
# is worth knowing if a future profile makes the case; this one did not.

if(AMINETXDUO_HOT_O2)
    foreach(_hot IN LISTS AMINETXDUO_HOT_SOURCES)
        if(EXISTS "${_hot}")
            # After the -Os in CMAKE_C_FLAGS_RELEASE, and the last one wins.
            set_source_files_properties("${_hot}" PROPERTIES COMPILE_OPTIONS "-O2")
        else()
            # Fatal, not a warning.  A name that does not resolve builds the
            # file at -Os and says so in a configure log, which is indis-
            # tinguishable from the list working.
            message(FATAL_ERROR "hot source not found, the list is stale: ${_hot}")
        endif()
    endforeach()
endif()

add_library(netxduo STATIC ${NETXDUO_SOURCES})
target_include_directories(netxduo PUBLIC
    ${AMINETXDUO_CORE_INCLUDES})
target_link_libraries(netxduo PUBLIC threadx)

# NetX Duo add-ons we actually use.
set(NETXDUO_ADDON_SOURCES
    "${AMINETXDUO_NETXDUO}/addons/auto_ip/nx_auto_ip.c")

if(AMINETXDUO_DHCP)
    list(APPEND NETXDUO_ADDON_SOURCES
        "${AMINETXDUO_NETXDUO}/addons/dhcp/nxd_dhcp_client.c")
endif()

list(APPEND NETXDUO_ADDON_SOURCES
    "${AMINETXDUO_NETXDUO}/addons/dns/nxd_dns.c")

# The DHCPv6 client, in the IPv6 build only.  It is the largest single addon
# here and every byte of it is unreachable without IPv6, so the floor build
# does not compile it -- the same arrangement src/netstack/CMakeLists.txt uses
# for netstack_ipv6.c.
if(AMINETXDUO_IPV6 AND AMINETXDUO_DHCP)
    list(APPEND NETXDUO_ADDON_SOURCES
        "${AMINETXDUO_NETXDUO}/addons/dhcp/nxd_dhcpv6_client.c")
endif()
set(NETXDUO_ADDON_INCLUDES
    "${AMINETXDUO_NETXDUO}/addons/dhcp"
    "${AMINETXDUO_NETXDUO}/addons/dns"
    "${AMINETXDUO_NETXDUO}/addons/auto_ip")

if(AMINETXDUO_MDNS)
    list(APPEND NETXDUO_ADDON_SOURCES "${AMINETXDUO_NETXDUO}/addons/mdns/nxd_mdns.c")
    list(APPEND NETXDUO_ADDON_INCLUDES "${AMINETXDUO_NETXDUO}/addons/mdns")
endif()

add_library(netxduo_addons STATIC ${NETXDUO_ADDON_SOURCES})
target_include_directories(netxduo_addons PUBLIC
    ${AMINETXDUO_CORE_INCLUDES}
    ${NETXDUO_ADDON_INCLUDES})
target_link_libraries(netxduo_addons PUBLIC netxduo)

# -ffunction-sections ON THE VENDORED ARCHIVES ONLY, so the --gc-sections the
# three libraries now link with has something to collect.
#
# A pulled archive member is kept whole, and the core's one-function-per-file
# convention already makes that granular enough.  The add-ons do not follow it:
# nxd_mdns.c, nxd_dhcp_client.c and nxd_dns.c are one translation unit each for
# a whole protocol, and bsdsocket.library reaches a fraction of every one of
# them.  Splitting those three is where the saving is -- nxd_dhcp_client 2,176
# bytes, nxd_mdns 1,960, nxd_dns 1,484, nx_utility 1,056.
#
# NOT on src/, measured: our own objects are all reachable, so the flag buys
# padding.  Adding src/netstack, src/sana2 and src/bpf to this list put 1,316
# bytes BACK on bsdsocket.library and the tree-wide version 3,348, measured
# when -fno-optimize-sibling-calls still travelled with the flag.
# 68000-minimal, the drawer with the least room, gains the most: 249,488 to
# 239,540, 9,948 bytes and 3.99%, against 2.81% for the default build.
#
# NOT -fdata-sections: it isolates a $VER: tag so nothing relocates to it and
# the collector takes it, which is what cmake/check-version-tag.cmake exists to
# catch.  The vendored code carries no version tags and would be safe, but 168
# bytes is not worth a flag that means something different two directories away.
foreach(_vendored threadx netxduo netxduo_addons)
    target_compile_options(${_vendored} PRIVATE -ffunction-sections)
endforeach()

if(AMINETXDUO_MDNS)
    # The mDNS module's tunables, set HERE and PUBLIC rather than in
    # port/netxduo-amiga/inc/nx_user.h, because they are the add-on's knobs and
    # not the core's, nx_user.h changes the layout of NX_IP and NX_PACKET for
    # the whole tree, and nothing about mDNS should reach that far.  PUBLIC so
    # nxd_mdns.c and src/netstack/netstack_mdns.c cannot disagree about the
    # size of an NX_MDNS.
    #
    # NX_MDNS_ENABLE_IPV6 is deliberately NOT set even in the IPv6 build: the
    # v6 half wants MLD group membership this stack does not run, and the whole
    # point of the module here is that a machine is reachable by name over the
    # network it actually has.
    target_compile_definitions(netxduo_addons PUBLIC
        # RFC 6762 §9 renaming stops after this many collisions and reports
        # failure.  Four is plenty: past "amiga (4)" the answer is to set
        # HOSTNAME, not to keep counting.
        NX_MDNS_CONFLICT_COUNT=4)
endif()

# --------------------------------------------------------- our components ---

# Host builds register their parser/VM tests with add_test() in the component
# directories. enable_testing() has to be called HERE as well, or the build
# root's CTestTestfile.cmake never descends into them and `ctest` from the top
# reports "No tests were found" even though each subdirectory has some.
# Wraps add_test() so that what CI builds is computed from what is registered
# instead of being kept in step by hand.  Must precede every add_test() call
# and every add_subdirectory() below.  cmake/HostTests.cmake says why.
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/HostTests.cmake")

if(NOT CMAKE_CROSSCOMPILING)
    enable_testing()

    # tools/version.sh answers the same questions as the generated header, by
    # its own parse of the same files, because CI has to be able to name an
    # artefact without configuring a build. Two implementations means they can
    # drift; this is what stops that, and it needs no build step.
    if(UNIX)
        add_test(NAME version_scheme
                 COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tools/version.sh"
                         --check "${CMAKE_BINARY_DIR}/include/aminetxduo/version.h")

        # Three vendored files are dropped from their glob so that ours are
        # what the linker resolves to. Nothing about that is visible from
        # third_party/, so an upstream fix to one of them can sit in the tree
        # with no effect on the binary, which is how the shared TLS record
        # block buffer stayed in the shipped record path after the submodule
        # was fixed. This is the alarm for the next one.
        add_test(NAME shadowed_sources
                 COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tools/check-shadowed-sources.sh"
                         "${CMAKE_CURRENT_SOURCE_DIR}")

        # A forward-declared struct in bsdsocket_vectors.h makes GCC drop the
        # __asm() register annotations of every vector that names it, with no
        # diagnostic at any warning level. if_freenameindex() read its argument
        # off the stack for as long as one was there.
        add_test(NAME vector_abi
                 COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tools/check-vector-abi.sh"
                         "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
endif()

# No local register variable on a5 in our sources.  a5 is the frame pointer;
# GCC does not support a register variable on it in a framed function, and
# after LTO inlined one into a `link a5` caller the epilogue returned through
# the clobbered register (beta5 anxnet.device, netdev_cache.c; genet.c had the
# same pin).  Enter Supervisor() through an out-of-line stub that saves a5.
# cmake/check-a5-frame.cmake catches the codegen; this catches the source.
file(GLOB_RECURSE _a5_sources LIST_DIRECTORIES false
     "${CMAKE_SOURCE_DIR}/src/*.c" "${CMAKE_SOURCE_DIR}/src/*.h"
     "${CMAKE_SOURCE_DIR}/tests/*.c" "${CMAKE_SOURCE_DIR}/tests/*.h"
     "${CMAKE_SOURCE_DIR}/tools/*.c" "${CMAKE_SOURCE_DIR}/tools/*.h")
set(_a5_bad "")
foreach(_f IN LISTS _a5_sources)
    file(STRINGS "${_f}" _hits REGEX "register[^;]*__asm(__)?[ \t]*\\([ \t]*\"a5\"[ \t]*\\)")
    if(_hits)
        list(APPEND _a5_bad "${_f}")
    endif()
endforeach()
if(_a5_bad)
    list(JOIN _a5_bad "\n  " _a5_msg)
    message(FATAL_ERROR "register variable pinned to a5 (the frame pointer):\n  ${_a5_msg}")
endif()

# Every linked AmigaOS image gets an exact check of its 32-bit PC-relative
# relocations: each field the linker wrote must hold target + addend - address,
# read back against the input objects the map names.  A POST_BUILD check,
# because the wrong address exists only in the linked image; the object file's
# relocation is well formed.  `ping` rebooted the machine on one of these.
# See cmake/check-pcrel-branches.cmake and docs/RESEARCH.md §25.
find_program(AMINETXDUO_PYTHON3 NAMES python3 REQUIRED)
# A build that asked for -save-temps itself (tools/check-stack-frames.sh reads
# the ltrans .s and .su files) keeps them; otherwise they go after a pass.
if(CMAKE_C_FLAGS MATCHES "-save-temps" OR AMINETXDUO_KEEP_LTO_TEMPS)
    set(_pcrel_keep_temps ON)
else()
    set(_pcrel_keep_temps OFF)
endif()
function(aminetxduo_check_pcrel target)
    if(NOT CMAKE_CROSSCOMPILING)
        return()
    endif()
    # The map names every input object and where it went.  $<TARGET_FILE>.map
    # is the path every target in this tree that already asks for one uses, so
    # a second ask is a no-op.  -save-temps keeps the LTO ltrans objects the
    # map names, next to the image (plain -save-temps; =obj loses them); the image
    # is byte-identical with and without it.
    target_link_options(${target} PRIVATE
        "-Wl,-Map=$<TARGET_FILE:${target}>.map"
        "-save-temps")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
                "-DPYTHON3=${AMINETXDUO_PYTHON3}"
                "-DTOOL=${CMAKE_SOURCE_DIR}/tools/check-pcrel-exact.py"
                "-DBINARY=$<TARGET_FILE:${target}>"
                "-DMAPFILE=$<TARGET_FILE:${target}>.map"
                "-DDIRS=${CMAKE_BINARY_DIR}|${CMAKE_CURRENT_BINARY_DIR}|$<TARGET_FILE_DIR:${target}>"
                "-DKEEP_TEMPS=${_pcrel_keep_temps}"
                -P "${CMAKE_SOURCE_DIR}/cmake/check-pcrel-branches.cmake"
        VERBATIM)
    # And for a write to a5 inside a function framed with `link a5`: the
    # A3000 Line-F reboot of beta5's anxnet.device.  See cmake/check-a5-frame.cmake.
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}"
                "-DBINARY=$<TARGET_FILE:${target}>"
                "-DMAPFILE=$<TARGET_FILE:${target}>.map"
                "-DOBJDUMP=${CMAKE_OBJDUMP}"
                -P "${CMAKE_SOURCE_DIR}/cmake/check-a5-frame.cmake"
        VERBATIM)
endfunction()

# Applied to every image rather than to the ones that remembered to ask.  Four
# CMakeLists called the function above and twenty-four others link m68k
# executables without it, smoke, bracket and soak among them, and those are
# the harnesses that say whether the machine survived something.  A branch into
# the middle of a function reboots an A1200 wherever it lands, and the four that
# were covered were the four that had already been bitten.
#
# Overriding add_executable rather than editing twenty-four files: the check is
# only worth having if a harness added next month cannot be added without it.
# The old command is available as _add_executable.  IMPORTED and ALIAS targets
# have no file to check.
function(add_executable name)
    _add_executable(${name} ${ARGN})
    if(NOT "IMPORTED" IN_LIST ARGN AND NOT "ALIAS" IN_LIST ARGN)
        aminetxduo_check_pcrel(${name})
    endif()
endfunction()

add_subdirectory(port/threadx-amiga)
add_subdirectory(port/netxduo-amiga)

# net68k before anything that links netxduo: it supplies a symbol the vendored
# core now leaves undefined, so netxduo carries it as a PUBLIC dependency and
# every consumer picks it up without listing it.
add_subdirectory(src/net68k)
if(AMINETXDUO_NET68K_CHECKSUM)
    target_link_libraries(netxduo PUBLIC aminetxduo_net68k)
endif()

# src/ipv6, on the same terms: it supplies _nxd_ipv6_interface_find(), which
# the vendored core now leaves undefined, so netxduo carries it as a PUBLIC
# dependency and every consumer picks it up without listing it.
if(AMINETXDUO_IPV6)
    add_subdirectory(src/ipv6)
    target_link_libraries(netxduo PUBLIC aminetxduo_ipv6)
endif()

add_subdirectory(src/common)
add_subdirectory(src/config)
add_subdirectory(src/sana2)
# The far side of src/sana2: anxnet.device is a SANA-II provider, not a
# consumer, and links none of the stack.
add_subdirectory(src/netdev)
# anxwifipi.device: the Pi 4's Wi-Fi, built from third_party/wifipi.
add_subdirectory(src/wifipi)
add_subdirectory(src/mbuf)
if(AMINETXDUO_BPF)
    add_subdirectory(src/bpf)
endif()
add_subdirectory(src/netstack)
add_subdirectory(src/bsdsocket)
add_subdirectory(src/usergroup)
add_subdirectory(src/codesets)
if(AMINETXDUO_TLS)
    add_subdirectory(src/tls)
endif()
# After src/tls: crypto68k reuses aminetxduo_m68k_rt when that target exists.
add_subdirectory(src/crypto68k)

# tls.library. After src/crypto68k, because it names that target directly: the
# archives go on the link line as FILES rather than as CMake targets, so that
# nothing pulls `netxduo` in transitively (see src/tlslib/CMakeLists.txt).
if(AMINETXDUO_TLS)
    add_subdirectory(src/tlslib)
endif()
add_subdirectory(src/tools)

# The remote-framebuffer frame encoder. Nothing links it yet; it is the shared
# half of the screen-streaming prototype, and it builds here so the m68k
# warning gate and the host round-trip cover it from the start.
add_subdirectory(src/rfb)

# Geiger, the sampling profiler, from the third_party/geiger submodule.  Built
# for every cross configuration and packed in the archive: it depends on
# nothing in this tree, it is useful to anyone with an Amiga and a program
# that is slower than they expected, and it is the only way to see what this
# stack costs on real hardware, no emulator above a 68020 has a usable cycle
# model.  tools/profiler/CMakeLists.txt.
add_subdirectory(tools/profiler)

# forbidrec, every Forbid()/Disable() hold on a running machine, with its
# workload.  Instruments, not shipped.  tools/forbidrec/CMakeLists.txt.
add_subdirectory(tools/forbidrec)

if(CMAKE_CROSSCOMPILING)
    # The archive needs substantially less than the default ALL target, which
    # also compiles every on-Amiga harness and benchmark.  Keep the payload
    # boundary in CMake so the release builder cannot grow another hand-kept
    # target list.  The smaller drawers contribute libraries only; commands,
    # the profiler and the trust store always come from the full build.
    add_custom_target(release_libraries)
    add_dependencies(release_libraries
        bsdsocket_library usergroup_library anxnet_device anxgenet_device)
    if(AMINETXDUO_ZZ9000)
        add_dependencies(release_libraries anxzz9000_device)
    endif()
    if(TARGET anxwifipi_device)
        add_dependencies(release_libraries anxwifipi_device)
    endif()

    add_custom_target(release_payload)
    add_dependencies(release_payload
        release_libraries tools Geiger geigerspin geigerchain codesets_library)
    if(TARGET tls_library)
        add_dependencies(release_payload tls_library certstore)
    endif()
endif()

# THE PROFILE WAS APPLIED.  An AMINETXDUO_PGO=USE build reads the profile in
# silence: a profile gcc cannot use, out of date or from another compiler
# gives no error, and the image is then the one an empty profile gives.  That
# happened once (the .gcda files had no object summary).  tools/check-pgo.py
# reads what gcc did with each function and fails the build; its header says
# what it checks.  The release payload depends on it.  The second command is
# its regression test for that shape of profile.
if(AMINETXDUO_PGO STREQUAL "USE")
    get_property(_pgo_images GLOBAL PROPERTY AMINETXDUO_PGO_IMAGES)
    # The profile's flags: every profiled image and every archive it links,
    # through the link libraries of the link libraries.  An archive this
    # misses is an object pgo_check fails as compiled without the profile.  A command that
    # links one of those archives gets those objects as they are, and its
    # own objects as without PGO.  -fdump-ipa-profile is what pgo_check
    # reads: one small file beside each object, no change to the code.
    set(_pgo_targets ${_pgo_images})
    set(_pgo_todo ${_pgo_images})
    while(_pgo_todo)
        list(POP_FRONT _pgo_todo _pgo_t)
        get_target_property(_pgo_libs ${_pgo_t} LINK_LIBRARIES)
        get_target_property(_pgo_ilibs ${_pgo_t} INTERFACE_LINK_LIBRARIES)
        foreach(_pgo_l IN LISTS _pgo_libs _pgo_ilibs)
            # $<TARGET_FILE:x> too: tls.library names its archives as files.
            string(REGEX REPLACE "^\\$<(LINK_ONLY|TARGET_FILE):(.*)>$" "\\2" _pgo_l "${_pgo_l}")
            if(NOT TARGET "${_pgo_l}")
                continue()
            endif()
            get_target_property(_pgo_real ${_pgo_l} ALIASED_TARGET)
            if(_pgo_real)
                set(_pgo_l ${_pgo_real})
            endif()
            get_target_property(_pgo_imported ${_pgo_l} IMPORTED)
            if(_pgo_imported OR _pgo_l IN_LIST _pgo_targets)
                continue()
            endif()
            list(APPEND _pgo_targets ${_pgo_l})
            list(APPEND _pgo_todo ${_pgo_l})
        endforeach()
    endwhile()
    foreach(_pgo_t IN LISTS _pgo_targets)
        get_target_property(_pgo_type ${_pgo_t} TYPE)
        if(NOT _pgo_type STREQUAL "INTERFACE_LIBRARY")
            target_compile_options(${_pgo_t} PRIVATE
                "$<$<COMPILE_LANGUAGE:C>:${AMINETXDUO_PGO_USE_FLAGS};-fdump-ipa-profile>")
        endif()
    endforeach()
    foreach(_pgo_t IN LISTS _pgo_images)
        target_link_options(${_pgo_t} PRIVATE ${AMINETXDUO_PGO_USE_FLAGS})
    endforeach()

    add_custom_target(pgo_check ALL
        COMMAND "${AMINETXDUO_PGO_PYTHON3}" tools/check-pgo.py
                --build "${CMAKE_BINARY_DIR}"
                --profile "${AMINETXDUO_PGO_USE_DIR}"
                --compiler "${CMAKE_C_COMPILER}"
        # The regression test: a .gcda without the object summary is caught.
        COMMAND "${AMINETXDUO_PGO_PYTHON3}" tools/check-pgo.py --selftest
                --build "${CMAKE_BINARY_DIR}"
                --profile "${AMINETXDUO_PGO_USE_DIR}"
                --compiler "${CMAKE_C_COMPILER}"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMENT "Checking that the profile was applied"
        VERBATIM)
    add_dependencies(pgo_check ${_pgo_images})
    if(TARGET release_libraries)
        add_dependencies(release_libraries pgo_check)
    endif()
endif()

if(AMINETXDUO_TESTS)
    add_subdirectory(tests)
    # Diagnostic probes, built, never auto-run.  Two of them crash on
    # purpose; see tools/smoke/CMakeLists.txt.
    add_subdirectory(tools/smoke)
endif()

# Every add_test() in the tree has now run.  Write out the targets they need,
# for tools/ci.sh's host and sanitize stages to build.  Here and not earlier:
# a target defined in a directory added after the test that names it is still
# a target by this point, and was not one when the registration was recorded.
if(NOT CMAKE_CROSSCOMPILING)
    anx_write_host_test_targets("${CMAKE_BINARY_DIR}/host-test-targets.txt")
endif()

# ------------------------------------------------------------ the stamp ----
#
# aminetxduo_version_stamp rewrites <aminetxduo/version_git.h> with the commit
# actually being built (cmake/AmiNetXDuoVersion.cmake says why that cannot be
# done at configure time).  It has to finish before anything compiles, and
# every binary in the tree carries the string, so the dependency is added to
# every target rather than to the ones that remembered to ask -- same reason
# add_executable() is overridden above.  A target added next month gets it
# without anyone thinking about it.
#
# Only the header's CONTENT decides what recompiles: the stamp leaves the file
# untouched when the commit has not moved, so this edge costs a no-op build one
# git query and nothing else.
function(anx_stamp_all_targets dir)
    get_property(_targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_target IN LISTS _targets)
        if(NOT _target STREQUAL "aminetxduo_version_stamp")
            add_dependencies(${_target} aminetxduo_version_stamp)
        endif()
    endforeach()
    get_property(_subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
    foreach(_subdir IN LISTS _subdirs)
        anx_stamp_all_targets("${_subdir}")
    endforeach()
endfunction()

anx_stamp_all_targets("${CMAKE_CURRENT_SOURCE_DIR}")

# ------------------------------------------------------------------ report --

message(STATUS "AmiNetXDuo configuration:")
message(STATUS "  version ....... ${AMINETXDUO_VERSION_COMPOUND}")
message(STATUS "  built on ...... NetX Duo ${AMINETXDUO_NETXDUO_VERSION}, ThreadX ${AMINETXDUO_THREADX_VERSION}")
string(REPLACE ";" " " _amiga_arch_shown "${AMIGA_ARCH_FLAGS}")
message(STATUS "  CPU ........... ${AMINETXDUO_CPU} (${_amiga_arch_shown})")
message(STATUS "  optimisation .. ${AMINETXDUO_OPT_FLAGS_STRING}")
message(STATUS "  IPv6 .......... ${AMINETXDUO_IPV6}")
message(STATUS "  TLS ........... ${AMINETXDUO_TLS}")
message(STATUS "  BPF ........... ${AMINETXDUO_BPF}")
message(STATUS "  RX probe ...... ${AMINETXDUO_RXPROBE}")
message(STATUS "  mDNS .......... ${AMINETXDUO_MDNS}")
message(STATUS "  multicast ..... ${AMINETXDUO_MULTICAST}")
message(STATUS "  ARexx host .... ${AMINETXDUO_AREXX}")
message(STATUS "  serial log .... always; starts at ${_aminetxduo_log_level_shown}")
message(STATUS "  event ring .... ${AMINETXDUO_EVENT_RING} entries")
message(STATUS "  TCP: device ... ${AMINETXDUO_TCPDEVICE}")

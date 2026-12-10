# Geiger, the sampling profiler, built from third_party/geiger.
#
# Geiger started here as tools/profiler (the program was called Profile) and
# now lives in its own repository, https://github.com/tinic/geiger, pinned as
# the submodule third_party/geiger.  This file only builds it with this tree's
# toolchain and flags, for the archive's Developer/Geiger drawer.  Its sources,
# its documentation and its host report (third_party/geiger/host/geiger-report)
# are Geiger's; change them there.
#
#   cmake --build <build> --parallel --target Geiger geigerspin geigerchain
#
# Prove it before believing it, on more than one CPU, because the exception
# frame is what is in question.  third_party/geiger/README.md, "Proving it",
# has the commands: geigerspin with geiger-report --contain, and geigerchain
# CALLS=8 with geiger-report --expect-stack.  Both must end in PASS.
#
# SPDX-License-Identifier: MIT

if(NOT CMAKE_CROSSCOMPILING)
    return()
endif()

set(GEIGER_DIR "${CMAKE_SOURCE_DIR}/third_party/geiger")
if(NOT EXISTS "${GEIGER_DIR}/src/sampler.c")
    message(FATAL_ERROR
        "third_party/geiger is empty: git submodule update --init third_party/geiger")
endif()

# The sampler, which tests/perf/prof links as well.  vector.S needs no arch
# flags, MOVEC is hand-encoded there precisely so it assembles for the 68000
# profile too, but pass them anyway so the object matches the rest of the
# build.
#
# GEIGER_HAVE_SNIPRINTF: the pinned toolchain's libnix has the integer-only
# printf family.  The double formatter it keeps out drags in
# mathieeedoubbas.library, which is not on every machine (src/compat.h).
add_library(geiger_core STATIC
    "${GEIGER_DIR}/src/sampler.c"
    "${GEIGER_DIR}/src/vector.S")
target_include_directories(geiger_core PUBLIC "${GEIGER_DIR}/src")
target_compile_definitions(geiger_core PUBLIC GEIGER_HAVE_SNIPRINTF)
target_compile_options(geiger_core PRIVATE -Wall -Wextra)
set_source_files_properties("${GEIGER_DIR}/src/vector.S" PROPERTIES
    COMPILE_OPTIONS "${AMIGA_ARCH_FLAGS}")

if(AMIGA_NDK_INCLUDE)
    target_include_directories(geiger_core PUBLIC "${AMIGA_NDK_INCLUDE}")
endif()

# A linker map for every binary that might be profiled, this tool's own
# included.  geiger-report needs it: the statics the linker drops from
# HUNK_SYMBOL are recoverable only from the map's placement of each object
# plus nm on that object.
function(geiger_binary name)
    # --gc-sections is required here for correctness, not for size.
    #
    # These are the only binaries here that link the toolchain's crt0.o and
    # libc.a, and those carry DWARF.  ld's amiga backend gives every .debug_*
    # section a loadable DATA hunk, and an executable that has one comes out
    # with no HUNK_RELOC32 at all.  Measured on the same objects:
    #
    #   as linked        12 hunks, 0 relocations
    #   --gc-sections     3 hunks, 1152 relocations
    #
    # LoadSeg() then relocates nothing, so every absolute address keeps its
    # link-time value and the program jumps into low memory before reaching
    # main().  This rebooted the guest twelve seconds into every run that
    # staged the profiler, with no output of its own, so it looked like a fault
    # in the program under test.  -Wl,-s and -Wl,--strip-debug do not prevent
    # it; both leave the twelve hunks.
    #
    # src/tools/ passes this already, which is why nothing else in the tree
    # has ever shown it.
    target_link_options(${name} PRIVATE -Wl,--gc-sections)
    target_link_options(${name} PRIVATE
        "-Wl,-Map=$<TARGET_FILE_DIR:${name}>/${name}.map")
    target_compile_options(${name} PRIVATE -Wall -Wextra)
    target_compile_definitions(${name} PRIVATE GEIGER_HAVE_SNIPRINTF)

    # Compiler runtime, not stack: -u pulls the archive before LTRANS invents
    # the 64-bit libcall, which is the only moment it can beat libgcc's copy
    # to it.
    if(TARGET aminetxduo_m68k_rt)
        target_link_libraries(${name} PRIVATE aminetxduo_m68k_rt)
        target_link_options(${name} PRIVATE -Wl,-u,_ami_rt_cpu_select)
    endif()
    if(AMIGA_NDK_INCLUDE)
        target_include_directories(${name} PRIVATE "${AMIGA_NDK_INCLUDE}")
    endif()
    # Symbols, after the map is written and before the size is printed, as in
    # src/tools/.  All three ship in Developer/Geiger/ and none reads its own
    # HUNK_SYMBOL: geigerspin takes its kernel ranges from link-time addresses
    # the compiler put in the code, and the report is built on the host from
    # the map beside each binary.
    if(CMAKE_STRIP AND NOT AMINETXDUO_KEEP_SYMBOLS)
        add_custom_command(TARGET ${name} POST_BUILD
            COMMAND "${CMAKE_STRIP}" "$<TARGET_FILE:${name}>"
            VERBATIM)
    endif()

    if(AMIGA_SIZE)
        add_custom_command(TARGET ${name} POST_BUILD
            COMMAND "${AMIGA_SIZE}" "$<TARGET_FILE:${name}>"
            COMMENT "${name} size")
    endif()
endfunction()

# The tool.
add_executable(Geiger
    "${GEIGER_DIR}/src/geiger.c"
    "${GEIGER_DIR}/src/symbols.c")
target_link_libraries(Geiger PRIVATE geiger_core)
geiger_binary(Geiger)

# An ordinary program to point it at.  It links NOTHING from Geiger, that is
# the point of it: the profiler has to work on a program that was not built
# for it, and geigerspin is the one whose exact byte ranges we happen to know.
add_executable(geigerspin
    "${GEIGER_DIR}/test/geigerspin.c"
    "${GEIGER_DIR}/test/geigerspin.S")
set_source_files_properties("${GEIGER_DIR}/test/geigerspin.S" PROPERTIES
    COMPILE_OPTIONS "${AMIGA_ARCH_FLAGS}")
# With LTO, like the commands: built without it, the link takes libgcc's
# 64-bit helpers instead of aminetxduo_m68k_rt's (tools/check-rt-helpers.sh).
# Under LTO its file-static functions are in an ltrans object that is gone by
# report time, so geiger-report --contain needs --allow-unresolved.  The check
# reads the kernel ranges the program wrote; the statics do not change them.
geiger_binary(geigerspin)

# Known call chains, for CALLS= and --expect-stack.  Frame pointers and no
# inlining, as Geiger's Makefile builds it: the chains are what is being
# tested.  No LTO either, so these flags are the ones the code is generated
# with, not the ones the link step would choose.
add_executable(geigerchain "${GEIGER_DIR}/test/geigerchain.c")
target_compile_options(geigerchain PRIVATE
    -O1 -fno-omit-frame-pointer -fno-inline -fno-optimize-sibling-calls
    -fno-lto)
target_link_options(geigerchain PRIVATE -fno-lto)
geiger_binary(geigerchain)

#!/usr/bin/env python3
"""Verify the pinned newlib allocator in every installed toolchain multilib.

The 16.2.2 packages shipped a bootstrap libc despite pinning fixed newlib
source. Compare the actual installed allocator member in both libc.a and libg.a,
using a separate map for each pinned runtime. Source, compiler or flag changes
require a reviewed map update and runtime validation; unknown bytes fail closed.
The AmigaPorts profile is covered by its newlib simulator suite, not by the
historical runtime Enforcer evidence for the legacy profile.
"""

import hashlib
import pathlib
import subprocess
import sys


# Paths are relative to <prefix>/m68k-amigaos/lib. The paired libc/libg
# archive members must match for each variant. Eight distinct hashes cover
# eleven multilibs produced by the pinned newlib source's final make step.
# Asset series 16.2.6 to 16.2.9 (GCC AmigaPorts 0edaa619 + PR #82, 1d4ca5d4, f098a8ef): each installed
# malloc.o is the object newlib's final build left in newlib/libc/sys/amigaos/,
# on Linux and macOS.  The newlib source is unchanged from 16.2.5; the bytes
# moved with the compiler.
EXPECTED_MALLOC_SHA256 = {
    "": "8108818fb83a4641aa355979fc53a5f58d784c1139d0067051ba95b50949f23a",
    "libm020": "65ec1680da2fadb21f2a863c334944903e748e930e0c24ee3a5bdc2768456111",
    "libm020/libm881": "65ec1680da2fadb21f2a863c334944903e748e930e0c24ee3a5bdc2768456111",
    "libm060": "7d6109741ec975d7748364c7e288f40553c545dd19db5e6016711845cbf86dab",
    "libb": "18417b53615ecd5bb072b62a41a60530b11a9f60571ff3f35ed5ab57393df0fe",
    "libb/libm020": "8acc5ecfa90b9445eec4b8a2545931492cedd9d3d2d49c101fdf2f9ff50e2ecb",
    "libb/libm020/libm881": "8acc5ecfa90b9445eec4b8a2545931492cedd9d3d2d49c101fdf2f9ff50e2ecb",
    "libb/libm060": "885869098305a7bdc89bd7b7740f92ce728a577352ab57f63092689329c0fe9f",
    "libb32/libm020": "1151be0f4f0d47ca1a0c975523605dc92e3cf7981abfe116e56f9647abc7436f",
    "libb32/libm020/libm881": "1151be0f4f0d47ca1a0c975523605dc92e3cf7981abfe116e56f9647abc7436f",
    "libb32/libm060": "6e6c9d04fbf03e34a15a9e60adf87f9c22d8c0779dfe5701cee48e1fe917c1cf",
}


# AmigaPorts 16.2-rc28. Verified identical allocator objects across the
# Linux and macOS releases, in both libc and libg for all eight multilibs.
# libc_a-malloc.o wraps _malloc_r. Pin the implementation in mallocr.cpp.
AMIGAPORTS_MALLOC_SHA256 = {
    "libb": "9c81d70340c73bce29719ff61116db95a81f29046f181bea71a308123773ac8e",
    "libb/libm020": "5d91e55e51b59b7760efa1ee1afa298fb6c2ff5ef5869691b3e7d4b2d368c999",
    "libb/libm020/libm881": "fd37eca8b94162ef8923ee6741dc93b9608c1dc09bcf6b4fc5593fbaff3ebe54",
    "libb32/libm020": "3364053d9df0620899158924fb3cc609bc727bbec44d05a43b7ba43a83342a3a",
    "libb32/libm020/libm881": "9faf1a675b85537d0bc5a20cdc503c65ff7c44dd257126e3d8929830f247c743",
    "": "d360e36e45e415a0decad63df7e7b118676fb7b15a1b96004e67c82db107b575",
    "libm020": "71553be400841e560abdfc2267305cc9571f21a211e2850ef19163736781e6f7",
    "libm020/libm881": "7c1633e7d93a25c5cf78b94769dd496c9713628766198d18f10dfcea1f14206c"
}


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <toolchain-prefix>", file=sys.stderr)
        return 2
    prefix = pathlib.Path(sys.argv[1]).resolve()
    ar = prefix / "bin/m68k-amigaos-ar"
    gcc = prefix / "bin/m68k-amigaos-gcc"
    libdir = prefix / "m68k-amigaos/lib"
    if not ar.is_file() or not gcc.is_file() or not libdir.is_dir():
        print(f"missing cross-gcc, cross-ar or library directory under {prefix}", file=sys.stderr)
        return 1

    failures = []
    multilibs = subprocess.run(
        [str(gcc), "-print-multi-lib"], check=False, capture_output=True, text=True
    )
    if multilibs.returncode:
        print("cross-gcc could not enumerate multilibs", file=sys.stderr)
        return 1
    compiler_variants = set()
    for line in multilibs.stdout.splitlines():
        if line.strip():
            variant = line.split(";", 1)[0]
            compiler_variants.add("" if variant == "." else variant)
    expected_malloc = EXPECTED_MALLOC_SHA256
    allocator_member = "malloc.o"
    if compiler_variants == set(AMIGAPORTS_MALLOC_SHA256):
        expected_malloc = AMIGAPORTS_MALLOC_SHA256
        allocator_member = "libc_a-mallocr.o"
    if compiler_variants != set(expected_malloc):
        failures.append(
            "compiler multilib paths differ from pinned allocator map: "
            f"{sorted(compiler_variants)}"
        )

    for archive_name in ("libc.a", "libg.a"):
        expected = {
            str(pathlib.PurePosixPath(variant) / archive_name)
            for variant in expected_malloc
        }
        actual = {
            archive.relative_to(libdir).as_posix()
            for archive in libdir.rglob(archive_name)
        }
        for extra in sorted(actual - expected):
            failures.append(f"m68k-amigaos/lib/{extra}: unexpected unverified multilib")
    for variant, want in expected_malloc.items():
        # newlib's startup is newlib-crt0.o from AmigaPorts 16.2-rc22 on.
        for companion in (("crt0.o", "newlib-crt0.o"), ("libm.a",)):
            path = libdir / variant / companion[-1]
            if not any((libdir / variant / name).is_file() for name in companion):
                failures.append(f"{path.relative_to(prefix)}: missing multilib companion")
        for archive_name in ("libc.a", "libg.a"):
            archive = libdir / variant / archive_name
            if not archive.is_file():
                failures.append(f"{archive.relative_to(prefix)}: missing archive")
                continue
            result = subprocess.run(
                [str(ar), "p", str(archive), allocator_member],
                check=False,
                capture_output=True,
            )
            if result.returncode or not result.stdout:
                failures.append(f"{archive.relative_to(prefix)}: missing {allocator_member}")
                continue
            got = hashlib.sha256(result.stdout).hexdigest()
            if got != want:
                failures.append(
                    f"{archive.relative_to(prefix)}: {allocator_member} {got}, want {want}"
                )

    if failures:
        print("toolchain allocator verification FAILED:", file=sys.stderr)
        for failure in failures:
            print(f"  {failure}", file=sys.stderr)
        return 1
    print(f"toolchain allocator verification passed: {len(expected_malloc)} libc and {len(expected_malloc)} libg multilibs ({allocator_member})")
    return 0


if __name__ == "__main__":
    sys.exit(main())

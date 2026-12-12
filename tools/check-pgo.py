#!/usr/bin/env python3
"""The profile of an AMINETXDUO_PGO=USE build was applied, is current, and
fits the compiler.

  tools/check-pgo.py --build BUILDDIR --profile PROFILEDIR --compiler CC
  tools/check-pgo.py --selftest --build BUILDDIR --profile PROFILEDIR

The pgo_check target of a USE build runs both (CMakeLists.txt).  PROFILEDIR
is pgo/<flavour>: profile.pgo and profile.txt (pgo/README.md).

gcc applies a profile in silence.  A profile it cannot use gives no error and
no warning: the build is then the build an empty profile gives.  That shipped
on a branch once -- the .gcda files had no object summary, and two different
trainings and an empty directory gave the same bytes.  So this reads what gcc
did, from the -fdump-ipa-profile file beside each object of a USE build: a
function whose count is "(precise)" was built with its profile, any other
was not.

Which objects: the ones the linker put into a trained image (profile.txt
`images=`), from that image's link map.  Which functions: a function the
training ran is one with a counted arc in the .gcda files configure wrote
(<build>/pgo-gcda); its ident there is the profile id the dump prints for it.

THREE GATES, each one key=value line, exit 1 when any fails:

  pgo_toolchain  the compiler's --version line is the one in profile.txt.
                 Another compiler drops almost all of the profile: the move
                 to a new toolchain lost 858 functions of 1,500.
  pgo_applied    every C object linked into a trained image was compiled with
                 the profile and has profile data. Each image must have
                 applied counts. Across all images at least half the
                 functions the training ran were built with their counts.
                 A new source file in bsdsocket.library or httpd fails
                 here.
  pgo_stale      at most STALE_MAX functions the training ran were built
                 without their counts: changed since the training (gcc
                 -Wcoverage-mismatch, "out of date") or gone.  Two weeks of
                 main lost 18; STALE_MAX allows about a month of that.

Each failure says how to train again.

--selftest is the regression test for the object summary.  It compiles one
object of the build again, twice, with that object's own flags: with its
.gcda as tools/pgo-summary.py writes it, and with the same file without the
object summary.  The first must build functions with their profile and the
second none, or the gate above could not tell the two apart.

SPDX-License-Identifier: MIT
"""
import argparse
import glob
import importlib.util
import os
import re
import shlex
import subprocess
import sys
import tempfile

STALE_MAX = 40
APPLIED_MIN = 0.5
RETRAIN = ("train the profile again: run the Emulator workflow by hand with "
           "run_pgo_train ticked and commit its pgo-<flavour> artifact to "
           "pgo/<flavour>/, or on a host with Amiberry: "
           "tests/tools/run-pgo-train-all.sh -p <flavour>.  pgo/README.md")

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location(
    "pgo_summary", os.path.join(HERE, "pgo-summary.py"))
pgo = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(pgo)


def read_profile_txt(profdir):
    out = {}
    with open(os.path.join(profdir, "profile.txt")) as f:
        for line in f:
            line = line.strip()
            if line and not line.startswith("#") and "=" in line:
                k, v = line.split("=", 1)
                out[k.strip()] = v.strip()
    return out


def load_gcda(build):
    """{object .gcda name: parse_gcda() result} of the .gcda files the build
    read: <build>/pgo-gcda, which configure wrote from profile.pgo."""
    out = {}
    d = os.path.join(build, "pgo-gcda")
    for n in sorted(os.listdir(d)):
        with open(os.path.join(d, n), "rb") as f:
            out[n.replace("#", "/")] = pgo.parse_gcda(f.read(), n, summary_ok=True)
    return out


def compiler_line(cc):
    r = subprocess.run([cc, "--version"], capture_output=True, text=True)
    return r.stdout.splitlines()[0].strip() if r.returncode == 0 and r.stdout else ""


def find_map(build, image):
    """The link map of a trained image: a library, a device, or a command
    such as httpd, whose map is <command>.map."""
    for suffix in (".library.map", ".device.map", ".map"):
        hits = sorted(glob.glob(os.path.join(build, "**", image + suffix),
                                recursive=True))
        if hits:
            return hits[0]
    return None


ARCHIVE_MEMBER = re.compile(r"^(\S+\.a)\(([^)]+)\)$")


def linked_objects(build, mapfile):
    """Build-relative paths of the .obj files the link map names."""
    mapdir = os.path.dirname(mapfile)
    build = os.path.realpath(build)
    out = set()

    def rel(path):
        p = os.path.realpath(os.path.join(mapdir, path))
        return os.path.relpath(p, build) if p.startswith(build + os.sep) else None

    with open(mapfile, errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            if line.startswith("LOAD "):
                r = rel(line[5:].strip())
                if r and r.endswith(".obj"):
                    out.add(r)
                continue
            m = ARCHIVE_MEMBER.match(line)
            if not m:
                continue
            archive = rel(m.group(1))
            if not archive:
                continue                # the toolchain's own libraries
            target = os.path.basename(archive)
            target = target[3:] if target.startswith("lib") else target
            target = target[:-2]
            adir = os.path.dirname(archive)
            hits = glob.glob(os.path.join(build, adir, "CMakeFiles", target + ".dir",
                                          "**", m.group(2)), recursive=True)
            if not hits:
                hits = glob.glob(os.path.join(build, "**", "CMakeFiles", target + ".dir",
                                              "**", m.group(2)), recursive=True)
            for h in hits:
                out.add(os.path.relpath(h, build))
    return out


DUMP = re.compile(r"\.[A-Za-z]+\.\d+i\.profile$")


def dump_of(objpath):
    """The -fdump-ipa-profile file of an object, or None."""
    base = objpath[:-4]
    for d in glob.glob(glob.escape(base) + ".*.profile"):
        if DUMP.fullmatch(d[len(base):]):
            return d
    return None


FUNC_HEAD = re.compile(r"^;; Function (\S+) \((\S+), funcdef_no=")
SYM_HEAD = re.compile(r"^(\S+)/\d+ \((\S+)\)$")


def read_dump(path):
    """{asm name: [name, profile id, precise]} of every function the object
    defines, from the symbol table at the end of the dump."""
    names = {}
    syms = {}
    sym = None
    with open(path, errors="replace") as f:
        for line in f:
            m = FUNC_HEAD.match(line)
            if m:
                names.setdefault(m.group(2), m.group(1))
                sym = None
                continue
            m = SYM_HEAD.match(line)
            if m:
                sym = m.group(2)
                continue
            if sym is None:
                continue
            if line.startswith("  Profile id: "):
                syms.setdefault(sym, [None, None, False])[1] = int(line.split(":")[1])
            elif line.startswith("  Function flags:"):
                syms.setdefault(sym, [None, None, False])[2] = "(precise)" in line
                sym = None
    out = {}
    for asm, name in names.items():
        e = syms.get(asm, [None, None, False])
        out[asm] = [name, e[1], e[2]]
    return out


def judge_object(dump, parsed):
    """(functions, with_profile, executed, lost names) of one object.  The
    gcda ident of a function is its profile id, which the dump prints."""
    fns = read_dump(dump)
    by_id = {pid: (name, precise) for name, pid, precise in fns.values()
             if pid is not None}
    with_profile = sum(1 for _, _, p in fns.values() if p)
    executed = 0
    lost = []
    for ident, ran in pgo.functions(parsed):
        if not ran:
            continue
        executed += 1
        f = by_id.get(ident)
        if f is None:
            lost.append(f"id{ident}")
        elif not f[1]:
            lost.append(f[0])
    return len(fns), with_profile, executed, lost


def gate(args):
    info = read_profile_txt(args.profile)
    flavour = info.get("flavour", "?")
    retrain = RETRAIN.replace("<flavour>", flavour)
    rc = 0

    want = info.get("compiler", "")
    have = compiler_line(args.compiler)
    ok = bool(want) and want == have
    print(f"pgo_toolchain={'PASS' if ok else 'FAIL'} profile=\"{want}\" build=\"{have}\"")
    if not ok:
        print(f"pgo_toolchain: the profile was trained with another compiler; {retrain}")
        rc = 1

    merged = load_gcda(args.build)
    total = dict(objects=0, objects_without_profile=0, functions=0,
                 with_profile=0, executed=0, lost=0)
    missing = []
    lost_all = []
    unprofiled_images = []
    seen = set()
    for image in [i for i in info.get("images", "").split(",") if i]:
        mapfile = find_map(args.build, image)
        if not mapfile:
            print(f"pgo_image image={image} result=FAIL reason=no_link_map")
            unprofiled_images.append(image)
            continue
        t = dict(objects=0, objects_without_profile=0, functions=0,
                 with_profile=0, executed=0, lost=0)
        for obj in sorted(linked_objects(args.build, mapfile)):
            if os.path.basename(obj) == "ami_pgo_dump.c.obj" or obj in seen:
                continue                # the writer is never profiled
            seen.add(obj)
            dump = dump_of(os.path.join(args.build, obj))
            if not dump:
                if obj.endswith(".c.obj"):
                    # C, linked into the image, compiled without the profile.
                    t["objects"] += 1
                    t["objects_without_profile"] += 1
                    missing.append(obj + " (compiled without -fprofile-use)")
                continue                # assembler
            if not read_dump(dump):
                continue                # data only: nothing to profile
            t["objects"] += 1
            name = obj[:-4] + ".gcda"
            if name not in merged:
                t["objects_without_profile"] += 1
                missing.append(obj)
                continue
            n, wp, ex, lost = judge_object(dump, merged[name])
            t["functions"] += n
            t["with_profile"] += wp
            t["executed"] += ex
            t["lost"] += len(lost)
            lost_all += [f"{image} {os.path.basename(obj)[:-4]} {fn}" for fn in lost]
        print(f"pgo_image image={image} " + " ".join(f"{k}={v}" for k, v in t.items()))
        if not t["with_profile"]:
            unprofiled_images.append(image)
        for k in total:
            total[k] += t[k]

    floor = int(total["executed"] * APPLIED_MIN)
    applied = (not unprofiled_images and total["objects"] > 0 and total["objects_without_profile"] == 0
               and total["with_profile"] >= floor and total["with_profile"] > 0)
    print(f"pgo_applied={'PASS' if applied else 'FAIL'} objects={total['objects']} "
          f"objects_without_profile={total['objects_without_profile']} "
          f"functions={total['functions']} with_profile={total['with_profile']} "
          f"floor={floor} executed_in_training={total['executed']}")
    for image in unprofiled_images:
        print(f"pgo_applied: no counts applied for {image}")
    for obj in missing:
        print(f"pgo_applied: no profile data for {obj}")
    if not applied:
        print(f"pgo_applied: the build did not use the profile; {retrain}")
        rc = 1

    stale = total["lost"] <= STALE_MAX
    print(f"pgo_stale={'PASS' if stale else 'FAIL'} lost={total['lost']} "
          f"stale_max={STALE_MAX}")
    for line in lost_all:
        print(f"pgo_stale: built without its profile: {line}")
    if not stale:
        print(f"pgo_stale: more than {STALE_MAX} functions the training ran were "
              f"built without their counts; {retrain}")
        rc = 1
    return rc


def flags_of(build, obj):
    """The compile command line parts of an object, from its target's
    flags.make, and its source from the object's depfile."""
    tdir = obj.split(".dir" + os.sep)[0] + ".dir"
    flags = {}
    with open(os.path.join(build, tdir, "flags.make")) as f:
        for line in f:
            m = re.match(r"^(C_DEFINES|C_INCLUDES|C_FLAGS) = (.*)$", line.rstrip("\n"))
            if m:
                flags[m.group(1)] = m.group(2)
    with open(os.path.join(build, obj + ".d")) as f:
        deps = f.read().replace("\\\n", " ").split()
    src = next(d for d in deps[1:] if d.endswith(".c"))
    return flags, src


def selftest(args):
    """Compile one object with and without the object summary."""
    info = read_profile_txt(args.profile)
    merged = load_gcda(args.build)
    # The object of a trained image with the most functions the training
    # ran: the clearest difference between the two compiles.
    best = None
    for image in [i for i in info.get("images", "").split(",") if i]:
        mapfile = find_map(args.build, image)
        if not mapfile:
            continue
        for obj in linked_objects(args.build, mapfile):
            name = obj[:-4] + ".gcda"
            if name in merged and dump_of(os.path.join(args.build, obj)):
                ran = sum(1 for _, x in pgo.functions(merged[name]) if x)
                if best is None or ran > best[0]:
                    best = (ran, obj, name)
    if not best:
        print("pgo_selftest=FAIL reason=no_object_with_profile")
        return 1
    _, obj, name = best
    flags, src = flags_of(args.build, obj)
    cc = args.compiler
    sum_max = max(c for p in merged.values() for r in p[2] if r[2] for c in r[2])
    counts = {}
    with tempfile.TemporaryDirectory(prefix="check-pgo-") as tmp:
        # GCC uses the physical working directory for .gcda names. macOS
        # temp paths through /var or /tmp otherwise miss the prefix match.
        tmp = os.path.realpath(tmp)
        for case, smax in (("with_summary", sum_max), ("without_summary", None)):
            gcda = os.path.join(tmp, case, "gcda")
            # As the build compiles it: from the object's CMake directory,
            # with a relative -o, which is what gcc names the .gcda after.
            parts = obj.split(os.sep)
            cut = parts.index("CMakeFiles")
            cwd = os.path.join(tmp, case, "build", *parts[:cut])
            out = os.path.join(*parts[cut:])
            os.makedirs(gcda)
            os.makedirs(os.path.join(cwd, os.path.dirname(out)))
            with open(os.path.join(gcda, name.replace("/", "#")), "wb") as f:
                f.write(pgo.emit(merged[name], smax))
            cflags = []
            for a in shlex.split(flags.get("C_FLAGS", "")):
                if a.startswith("-fprofile-use="):
                    a = "-fprofile-use=" + gcda
                elif a.startswith("-fprofile-prefix-path="):
                    a = "-fprofile-prefix-path=" + os.path.join(tmp, case, "build")
                cflags.append(a)
            cmd = ([cc] + shlex.split(flags.get("C_DEFINES", ""))
                   + shlex.split(flags.get("C_INCLUDES", "")) + cflags
                   + ["-o", out, "-c", src])
            r = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
            dump = dump_of(os.path.join(cwd, out))
            if r.returncode != 0 or not dump:
                print(f"pgo_selftest=FAIL case={case} reason=compile rc={r.returncode}")
                sys.stdout.write(r.stderr[-2000:])
                return 1
            n, wp, ex, lost = judge_object(dump, merged[name])
            counts[case] = (n, wp, ex, len(lost))
    a, b = counts["with_summary"], counts["without_summary"]
    ok = a[1] > 0 and a[3] <= STALE_MAX and b[1] == 0 and b[3] == b[2] and b[2] > 0
    print(f"pgo_selftest={'PASS' if ok else 'FAIL'} object={obj} functions={a[0]} "
          f"executed_in_training={a[2]} with_summary_with_profile={a[1]} "
          f"with_summary_lost={a[3]} without_summary_with_profile={b[1]} "
          f"without_summary_lost={b[3]}")
    if not ok:
        print("pgo_selftest: the gate cannot tell a profile gcc applied from one "
              "it dropped (a .gcda without the object summary)")
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--build", required=True)
    ap.add_argument("--profile", required=True)
    ap.add_argument("--compiler", required=True)
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args()
    sys.exit(selftest(args) if args.selftest else gate(args))


if __name__ == "__main__":
    main()

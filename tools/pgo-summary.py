#!/usr/bin/env python3
"""Turn the profile of a training run into what gcc can use.

  tools/pgo-summary.py --stream OUTFILE --notes GENBUILD --root K=DIR... INPUT...
  tools/pgo-summary.py [--root K=DIR...] INPUT... OUTDIR

An INPUT is a <image>.pgo stream written by src/common/ami_pgo_dump.c, a
directory of them, or a stream this script wrote with --stream.

--stream writes every object of every INPUT into ONE stream, in name order
and without the object summary: pgo/<flavour>/profile.pgo, one file in the
tree where the .gcda files are hundreds.  With it go the source locations of
every function, read from the .gcno files of the instrumented build
GENBUILD (see PATHS).

OUTDIR gets one .gcda file per object, under the name that
-fprofile-use=OUTDIR -fprofile-prefix-path=<build dir> looks for: the
object's path below the build directory with every '/' made '#'.  An
AMINETXDUO_PGO=USE configure runs this on pgo/<flavour>/profile.pgo.

On the way:

  The streams are split into objects.

  An object that is in two streams (an archive member that two images link,
  or one image in two legs of the training) has its counters added.  The two
  records must describe the same functions, or this stops.

  Every .gcda file gets the GCOV_TAG_OBJECT_SUMMARY record.  The images write
  their files with libgcov's __gcov_info_to_gcda(), the freestanding entry,
  which leaves it out (libgcov writes it only from its own exit-time dump).
  gcc -fprofile-use finds a file without it, reads it, prints no warning, and
  then drops every count: the profile pass says "Profile info is missing;
  giving up" in its dump and the image is the one an empty profile directory
  gives.  The record is runs = 1 and sum_max = the largest arc counter of the
  whole run, the same in every file, which is what libgcov's own summary of a
  one-run program holds.  tools/check-pgo.py --selftest proves that a file
  without it is caught.

PATHS.  gcc names a static function in the profile by a checksum of its
source file's path as the compiler saw it -- an absolute path -- and checks
every function's source line against a checksum of the same path.  A profile
trained in one checkout would lose every static function in another (500 of
1,500 for the fat flavour).  So --stream keeps, for each function, its name,
its line and its file with the directories of the --root options replaced by
their keys (S the source tree, B the build tree, T the toolchain), and the
OUTDIR form computes both checksums again for the directories its own --root
options give.  --stream stops when it cannot compute the training build's own
checksums, so the two forms cannot silently disagree with gcc.

Output is one key=value line per input and one for the whole.  Exit 1 on a
stream or a record this does not understand.

SPDX-License-Identifier: MIT
"""
import os
import struct
import sys

STREAM_MAGIC = b"ANXPGO1\n"
GCDA_MAGIC = 0x67636461       # "gcda"
GCNO_MAGIC = 0x67636e6f       # "gcno"
TAG_FUNCTION = 0x01000000
TAG_SUMMARY = 0xA1000000
TAG_ARCS = 0x01A10000


def die(msg):
    sys.exit(f"pgo-summary: {msg}")


# ---------------------------------------------------------------- streams ---

def split_stream(path):
    """Return [(name, gcda bytes, source lines or None)] of one stream."""
    data = open(path, "rb").read()
    if data[:8] != STREAM_MAGIC:
        die(f"{path}: not an ANXPGO1 stream")
    pos = 8
    objects = []
    cur = None
    ended = None
    while pos + 8 <= len(data):
        tag, length = struct.unpack(">4sI", data[pos:pos + 8])
        pos += 8
        if tag == b"END ":
            ended = length
            break
        if pos + length > len(data):
            die(f"{path}: record runs past the end of the file")
        chunk = data[pos:pos + length]
        pos += length
        if tag == b"NAME":
            if cur is not None:
                objects.append((cur[0], bytes(cur[1]), cur[2]))
            cur = [chunk.decode("ascii"), bytearray(), None]
        elif tag in (b"DATA", b"SRCS"):
            if cur is None:
                die(f"{path}: {tag.decode()} before the first name")
            if tag == b"DATA":
                cur[1] += chunk
            else:
                cur[2] = chunk.decode("utf-8")
        else:
            die(f"{path}: unknown record {tag!r}")
    if cur is not None:
        objects.append((cur[0], bytes(cur[1]), cur[2]))
    if ended is None:
        die(f"{path}: no END record, the dump did not finish")
    if ended != len(objects):
        die(f"{path}: END says {ended} objects, the stream holds {len(objects)}")
    return objects


# ------------------------------------------------------------------- gcda ---

def parse_gcda(data, what, summary_ok=False):
    """Return [endian, header bytes, [[tag, payload or None, counters or None]]].
    An object summary is an error unless summary_ok, and is dropped."""
    if len(data) < 16:
        die(f"{what}: too short for a gcda file")
    if struct.unpack(">I", data[:4])[0] == GCDA_MAGIC:
        e = ">"
    elif struct.unpack("<I", data[:4])[0] == GCDA_MAGIC:
        e = "<"
    else:
        die(f"{what}: not a gcda file")
    records = []
    pos = 16
    while pos + 8 <= len(data):
        tag, length = struct.unpack(e + "Ii", data[pos:pos + 8])
        pos += 8
        if tag == 0:
            break
        if tag == TAG_SUMMARY:
            if not summary_ok:
                die(f"{what}: already has an object summary")
            pos += length
            continue
        if tag == TAG_ARCS:
            n = abs(length) // 8
            if length < 0:          # a block of counters that are all zero
                counters = [0] * n
            else:
                counters = []
                for i in range(pos, pos + length, 8):
                    lo, hi = struct.unpack(e + "II", data[i:i + 8])
                    counters.append((hi << 32) | lo)
                pos += length
            records.append([tag, None, counters])
        elif tag == TAG_FUNCTION:
            records.append([tag, data[pos:pos + length], None])
            pos += length
        else:
            die(f"{what}: record {tag:#010x} is not one this knows how to merge")
    return [e, data[:16], records]


def merge(a, b, what):
    """Add b's counters to a's.  Both are parse_gcda() results."""
    if a[0] != b[0] or a[1] != b[1] or len(a[2]) != len(b[2]):
        die(f"{what}: two images hold different builds of this object")
    for ra, rb in zip(a[2], b[2]):
        if ra[0] != rb[0] or ra[1] != rb[1]:
            die(f"{what}: two images hold different functions in this object")
        if ra[2] is not None:
            if len(ra[2]) != len(rb[2]):
                die(f"{what}: two images disagree about a counter block")
            ra[2] = [x + y for x, y in zip(ra[2], rb[2])]


def emit(parsed, sum_max):
    """The .gcda bytes of a parse_gcda() result; with the object summary
    unless sum_max is None."""
    e, header, records = parsed
    out = bytearray(header)
    if sum_max is not None:
        out += struct.pack(e + "IIII", TAG_SUMMARY, 8, 1, min(sum_max, 0xFFFFFFFF))
    for tag, payload, counters in records:
        if counters is None:
            out += struct.pack(e + "Ii", tag, len(payload)) + payload
        elif not any(counters):
            out += struct.pack(e + "Ii", tag, -8 * len(counters))
        else:
            out += struct.pack(e + "Ii", tag, 8 * len(counters))
            for c in counters:
                out += struct.pack(e + "II", c & 0xFFFFFFFF, c >> 32)
    return bytes(out)


def functions(parsed):
    """[(ident, executed)] of one object: executed is any arc counted."""
    out = []
    for tag, payload, counters in parsed[2]:
        if tag == TAG_FUNCTION:
            if len(payload) >= 4:
                out.append([struct.unpack(parsed[0] + "I", payload[:4])[0], False])
        elif counters is not None and out and any(counters):
            out[-1][1] = True
    return [tuple(f) for f in out]


# -------------------------------------------------------- gcc's checksums ---

def crc32_string(chksum, string):
    """gcc's crc32_string(): CRC-32, MSB first, polynomial 0x04c11db7, over
    the bytes of STRING and its terminating NUL."""
    for b in string.encode("utf-8") + b"\0":
        value = b << 24
        for _ in range(8):
            feedback = 0x04C11DB7 if (value ^ chksum) & 0x80000000 else 0
            chksum = ((chksum << 1) & 0xFFFFFFFF) ^ feedback
            value = (value << 1) & 0xFFFFFFFF
    return chksum


def public_id(name):
    """coverage_compute_profile_id() of an externally visible function."""
    c = crc32_string(0, name) & 0x7FFFFFFF
    return c + (not c)


def static_id(path, name, aux):
    """coverage_compute_profile_id() of a static function, the default
    --param=profile-func-internal-id=0."""
    c = crc32_string(crc32_string(crc32_string(0, path), name), aux) & 0x7FFFFFFF
    return c + (not c)


def lineno_checksum(line, path, name):
    """coverage_compute_lineno_checksum()."""
    return crc32_string(crc32_string(line, path), name)


def aux_of(name):
    """gcc's aux base name of an object: the -o path as CMake gives it,
    relative to the object's CMake directory, without the suffix."""
    parts = name[:-len(".gcda")].split("/")
    return "/".join(parts[parts.index("CMakeFiles"):])


def parse_gcno(data, what):
    """[(ident, lineno checksum, name, file, line)] of a .gcno file."""
    if struct.unpack("<I", data[:4])[0] == GCNO_MAGIC:
        e = "<"
    elif struct.unpack(">I", data[:4])[0] == GCNO_MAGIC:
        e = ">"
    else:
        die(f"{what}: not a gcno file")
    pos = 16

    def u32():
        nonlocal pos
        v = struct.unpack_from(e + "I", data, pos)[0]
        pos += 4
        return v

    def string():
        nonlocal pos
        n = u32()
        s = data[pos:pos + n].split(b"\0")[0].decode("utf-8")
        pos += n
        return s

    string()                    # the compiler's working directory
    u32()                       # has_unexecuted_blocks
    out = []
    while pos + 8 <= len(data):
        tag, length = u32(), u32()
        end = pos + length
        if tag == TAG_FUNCTION:
            ident, lcs, _ = u32(), u32(), u32()
            name = string()
            u32()               # artificial
            path = string()
            out.append((ident, lcs, name, path, u32()))
        pos = end
    return out


def parse_roots(args):
    """--root K=DIR options, longest DIR first."""
    roots = []
    for a in args:
        k, _, d = a.partition("=")
        if not k or not d:
            die(f"--root {a}: want KEY=DIR")
        roots.append((k, d.rstrip("/") + "/"))
    return sorted(roots, key=lambda r: -len(r[1]))


def to_key(path, roots):
    for k, d in roots:
        if path.startswith(d):
            return "@" + k + "/" + path[len(d):]
    return path


def from_key(path, roots):
    if path.startswith("@"):
        k, _, rest = path[1:].partition("/")
        for kk, d in roots:
            if kk == k:
                return d + rest
        die(f"no --root for {k}, which the profile names")
    return path


def sources_of(gcno, name, roots, what):
    """The SRCS record of one object: a line per function, checked against
    the training build's own checksums."""
    aux = aux_of(name)
    lines = []
    for ident, lcs, fname, path, line in gcno:
        static = ident != public_id(fname)
        if static and ident != static_id(path, fname, aux):
            die(f"{what}: {fname}: cannot compute gcc's id of this function")
        if lcs != lineno_checksum(line, path, fname):
            die(f"{what}: {fname}: cannot compute gcc's line checksum")
        lines.append(f"{ident}\t{'s' if static else 'p'}\t{fname}\t{to_key(path, roots)}\t{line}")
    return "\n".join(lines)


def relocate(parsed, srcs, name, roots):
    """Rewrite the ident and the line checksum of every function for the
    directories ROOTS give.  Returns how many idents changed."""
    if not srcs:
        return 0
    table = {}
    for row in srcs.split("\n"):
        ident, kind, fname, path, line = row.split("\t")
        path = from_key(path, roots)
        new = static_id(path, fname, aux_of(name)) if kind == "s" else int(ident)
        table[int(ident)] = (new, lineno_checksum(int(line), path, fname))
    e = parsed[0]
    changed = 0
    for r in parsed[2]:
        if r[0] == TAG_FUNCTION and len(r[1]) >= 8:
            ident = struct.unpack(e + "I", r[1][:4])[0]
            if ident in table:
                new, lcs = table[ident]
                changed += new != ident
                r[1] = struct.pack(e + "II", new, lcs) + r[1][8:]
    return changed


# ------------------------------------------------------------------- main ---

def expand(args):
    """The stream files that the INPUT arguments name."""
    streams = []
    for arg in args:
        if os.path.isdir(arg):
            found = sorted(os.path.join(arg, n) for n in os.listdir(arg)
                           if n.endswith(".pgo"))
            if not found:
                die(f"{arg}: no .pgo files")
            streams += found
        else:
            streams.append(arg)
    return streams


def load(streams, report=None):
    """({object name: parse_gcda() result}, {object name: SRCS text}),
    every stream added up."""
    merged = {}
    srcs = {}
    for path in streams:
        objects = split_stream(path)
        counters = nonzero = with_counts = 0
        for name, data, src in objects:
            parsed = parse_gcda(data, f"{path}: {name}")
            flat = [c for r in parsed[2] if r[2] is not None for c in r[2]]
            counters += len(flat)
            nz = sum(1 for c in flat if c)
            nonzero += nz
            with_counts += 1 if nz else 0
            if name in merged:
                merge(merged[name], parsed, name)
            else:
                merged[name] = parsed
            if src:
                srcs[name] = src
        if report:
            image = os.path.basename(path)
            image = image[:-4] if image.endswith(".pgo") else image
            report(f"image={image} objects={len(objects)} objects_with_counts={with_counts} "
                   f"counters={counters} counters_nonzero={nonzero}")
    return merged, srcs


def main():
    args = sys.argv[1:]
    stream_out = notes = None
    root_args = []
    while args and args[0].startswith("--"):
        opt = args.pop(0)
        if not args:
            sys.exit(__doc__)
        if opt == "--stream":
            stream_out = args.pop(0)
        elif opt == "--notes":
            notes = args.pop(0)
        elif opt == "--root":
            root_args.append(args.pop(0))
        else:
            sys.exit(__doc__)
    roots = parse_roots(root_args)
    if stream_out is None:
        if len(args) < 2:
            sys.exit(__doc__)
        outdir, args = args[-1], args[:-1]
    elif not args:
        sys.exit(__doc__)

    merged, srcs = load(expand(args), report=print)
    sum_max = 0
    for parsed in merged.values():
        for r in parsed[2]:
            if r[2]:
                sum_max = max(sum_max, max(r[2]))

    if stream_out:
        out = bytearray(STREAM_MAGIC)
        for name in sorted(merged):
            if notes:
                gcno = os.path.join(notes, name[:-len(".gcda")] + ".gcno")
                if not os.path.exists(gcno):
                    die(f"{gcno}: no notes file; build GENBUILD with -ftest-coverage")
                srcs[name] = sources_of(parse_gcno(open(gcno, "rb").read(), gcno),
                                        name, roots, name)
            data = emit(merged[name], None)
            out += struct.pack(">4sI", b"NAME", len(name)) + name.encode("ascii")
            out += struct.pack(">4sI", b"DATA", len(data)) + data
            if srcs.get(name):
                s = srcs[name].encode("utf-8")
                out += struct.pack(">4sI", b"SRCS", len(s)) + s
        out += struct.pack(">4sI", b"END ", len(merged))
        with open(stream_out, "wb") as f:
            f.write(out)
        executed = sum(1 for p in merged.values() for _, x in functions(p) if x)
        print(f"objects={len(merged)} functions_executed={executed} "
              f"with_sources={sum(1 for n in merged if srcs.get(n))} "
              f"sum_max={sum_max} bytes={len(out)} out={stream_out}")
        return

    moved = 0
    for name, parsed in merged.items():
        moved += relocate(parsed, srcs.get(name), name, roots)
    os.makedirs(outdir, exist_ok=True)
    for name, parsed in merged.items():
        with open(os.path.join(outdir, name.replace("/", "#")), "wb") as f:
            f.write(emit(parsed, sum_max))
    print(f"gcda_files={len(merged)} static_ids_moved={moved} sum_max={sum_max} out={outdir}")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Turn the profile of a training run into the .gcda files gcc can use.

  tools/pgo-summary.py INPUT... OUTDIR

An INPUT is a <image>.pgo stream written by src/common/ami_pgo_dump.c, or a
directory of them.  OUTDIR gets one .gcda file per object, under the name
that -fprofile-use=OUTDIR -fprofile-prefix-path=<build dir> looks for: the
object's path below the build directory with every '/' made '#'.

Three things happen on the way.

  The streams are split into objects.

  An object that is linked into two images is in two streams (an archive
  member both use); its counters are added.  The two records must describe the
  same functions, or this stops.

  Every file gets the GCOV_TAG_OBJECT_SUMMARY record.  The images write their
  files with libgcov's __gcov_info_to_gcda(), the freestanding entry, which
  leaves it out (libgcov writes it only from its own exit-time dump).  gcc
  -fprofile-use finds a file without it, reads it, prints no warning, and
  then drops every count: the profile pass says "Profile info is missing;
  giving up" in its dump and the image is the one an empty profile directory
  gives.  The record is runs = 1 and sum_max = the largest arc counter of the
  whole run, the same in every file, which is what libgcov's own summary of a
  one-run program holds.

Output is one key=value line per image and one for the whole.  Exit 1 on a
stream or a record this does not understand.

SPDX-License-Identifier: MIT
"""
import os
import struct
import sys

STREAM_MAGIC = b"ANXPGO1\n"
GCDA_MAGIC = 0x67636461       # "gcda"
TAG_FUNCTION = 0x01000000
TAG_SUMMARY = 0xA1000000
TAG_ARCS = 0x01A10000


def die(msg):
    sys.exit(f"pgo-summary: {msg}")


def split_stream(path):
    """Return [(name, gcda bytes)] of one <image>.pgo."""
    data = open(path, "rb").read()
    if data[:8] != STREAM_MAGIC:
        die(f"{path}: not an ANXPGO1 stream")
    pos = 8
    objects = []
    name = None
    body = bytearray()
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
            if name is not None:
                objects.append((name, bytes(body)))
            name = chunk.decode("ascii")
            body = bytearray()
        elif tag == b"DATA":
            if name is None:
                die(f"{path}: data before the first name")
            body += chunk
        else:
            die(f"{path}: unknown record {tag!r}")
    if name is not None:
        objects.append((name, bytes(body)))
    if ended is None:
        die(f"{path}: no END record, the dump did not finish")
    if ended != len(objects):
        die(f"{path}: END says {ended} objects, the stream holds {len(objects)}")
    return objects


def parse_gcda(data, what):
    """Return [endian, header bytes, [[tag, payload or None, counters or None]]]."""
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
            die(f"{what}: already has an object summary")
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
    e, header, records = parsed
    out = bytearray(header)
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


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    outdir = sys.argv[-1]
    streams = []
    for arg in sys.argv[1:-1]:
        if os.path.isdir(arg):
            found = sorted(os.path.join(arg, n) for n in os.listdir(arg)
                           if n.endswith(".pgo"))
            if not found:
                die(f"{arg}: no .pgo files")
            streams += found
        else:
            streams.append(arg)

    merged = {}
    shared = 0
    for path in streams:
        objects = split_stream(path)
        counters = nonzero = with_counts = 0
        for name, data in objects:
            parsed = parse_gcda(data, f"{path}: {name}")
            flat = [c for r in parsed[2] if r[2] is not None for c in r[2]]
            counters += len(flat)
            nz = sum(1 for c in flat if c)
            nonzero += nz
            with_counts += 1 if nz else 0
            if name in merged:
                merge(merged[name], parsed, name)
                shared += 1
            else:
                merged[name] = parsed
        image = os.path.basename(path)
        image = image[:-4] if image.endswith(".pgo") else image
        print(f"image={image} objects={len(objects)} objects_with_counts={with_counts} "
              f"counters={counters} counters_nonzero={nonzero}")

    sum_max = 0
    for parsed in merged.values():
        for r in parsed[2]:
            if r[2]:
                sum_max = max(sum_max, max(r[2]))
    os.makedirs(outdir, exist_ok=True)
    for name, parsed in merged.items():
        with open(os.path.join(outdir, name.replace("/", "#")), "wb") as f:
            f.write(emit(parsed, sum_max))
    print(f"gcda_files={len(merged)} merged_from_two_images={shared} "
          f"sum_max={sum_max} out={outdir}")


if __name__ == "__main__":
    main()

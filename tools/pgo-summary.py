#!/usr/bin/env python3
"""Add the object summary that gcc needs to the .gcda files of a training run.

  tools/pgo-summary.py INDIR OUTDIR

src/bsdsocket/pgo_dump.c writes each file with libgcov's __gcov_info_to_gcda(),
the freestanding entry, and that one leaves out the GCOV_TAG_OBJECT_SUMMARY
record (libgcov writes it only from its own exit-time dump).  gcc -fprofile-use
finds such a file, reads it, prints no warning, and then drops every count:
the profile pass says "Profile info is missing; giving up" in its dump and the
image is the one an empty profile directory gives.

This writes each file again with the record after the header: runs = 1 and
sum_max = the largest arc counter of the whole run, the same in every file,
which is what libgcov's own summary of a one-run program holds.

Output is one key=value line.  Exit 1 when a file is not a gcda file or
already has a summary.

SPDX-License-Identifier: MIT
"""
import os
import struct
import sys

MAGIC = 0x67636461            # "gcda"
TAG_FUNCTION = 0x01000000
TAG_SUMMARY = 0xA1000000
TAG_ARCS = 0x01A10000


def parse(data, name):
    """Return (endian, [counters]) and refuse a file that has a summary."""
    if len(data) < 16:
        sys.exit(f"{name}: too short for a gcda file")
    if struct.unpack(">I", data[:4])[0] == MAGIC:
        e = ">"
    elif struct.unpack("<I", data[:4])[0] == MAGIC:
        e = "<"
    else:
        sys.exit(f"{name}: not a gcda file")
    counters = []
    pos = 16
    while pos + 8 <= len(data):
        tag, length = struct.unpack(e + "Ii", data[pos:pos + 8])
        pos += 8
        if tag == 0:
            break
        if tag == TAG_SUMMARY:
            sys.exit(f"{name}: already has an object summary")
        if length < 0:              # a block of counters that are all zero
            continue
        if tag == TAG_ARCS:
            for i in range(pos, pos + length, 8):
                lo, hi = struct.unpack(e + "II", data[i:i + 8])
                counters.append((hi << 32) | lo)
        pos += length
    return e, counters


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    indir, outdir = sys.argv[1:3]
    names = sorted(n for n in os.listdir(indir) if n.endswith(".gcda"))
    if not names:
        sys.exit(f"{indir}: no .gcda files")
    files = {}
    total = nonzero = with_counts = 0
    sum_max = 0
    for n in names:
        data = open(os.path.join(indir, n), "rb").read()
        e, counters = parse(data, n)
        files[n] = (e, data)
        total += len(counters)
        nz = sum(1 for c in counters if c)
        nonzero += nz
        with_counts += 1 if nz else 0
        sum_max = max([sum_max] + counters)
    os.makedirs(outdir, exist_ok=True)
    for n, (e, data) in files.items():
        summary = struct.pack(e + "IIII", TAG_SUMMARY, 8, 1, min(sum_max, 0xFFFFFFFF))
        with open(os.path.join(outdir, n), "wb") as f:
            f.write(data[:16] + summary + data[16:])
    print(f"gcda_files={len(names)} gcda_with_counts={with_counts} "
          f"counters={total} counters_nonzero={nonzero} sum_max={sum_max} out={outdir}")


if __name__ == "__main__":
    main()

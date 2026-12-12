# Profiles

The fat flavour is built with profile-guided optimisation (PGO). gcc reads
how often each branch and each function ran in a training run, and builds
the paths that ran for speed. `cmake --preset fat` uses `pgo/fat/`. The
other flavours do not use a profile.

## What is in pgo/fat

- `profile.pgo`: the counts of the training run, one stream for all
  objects. Configure turns it into the `.gcda` files gcc reads, in
  `<build>/pgo-gcda` (`tools/pgo-summary.py`).
- `profile.txt`: the compiler, the images, the emulated machines and cards,
  and the source commit of the training.

The training covers `bsdsocket.library`, `tls.library`, `anxnet.device`
and `httpd`. `anxgenet.device`, `anxzz9000.device` and `anxwifipi.device`
have no emulated card, so they have no counts.

httpd is trained on the first leg (`tests/tools/run-pgo-train.sh -H`). The
host sends it a fixed load (`tests/tools/pgo-httpd-load.py`): WebDAV,
`/run`, `/screen.png`, `/input`, `/console` on a chipset screen and on an
800x600 32-bit screen of Amiberry's graphics card, and `/shell`. Then it
stops httpd, and httpd writes its counts as it exits.

## The toolchain

The profile is tied to the compiler in `profile.txt`. Another compiler
drops almost all of it. A change to the pinned toolchain
(`tools/toolchain-version.sh`) must include a new profile.

## The checks

Every fat build runs `tools/check-pgo.py` (the `pgo_check` target). The
build fails when:

- `pgo_toolchain`: the compiler is not the one in `profile.txt`.
- `pgo_applied`: a C file in a trained image was built without profile
  data, any trained image received no counts, or fewer than half of the
  functions exercised in training received their counts overall.
- `pgo_stale`: more than 40 functions the training ran were built without
  their counts. gcc drops the counts of a function that changed after the
  training.

Each failure prints the retrain instruction.

## Train again

No real Amiga is needed. Either:

- Run the Emulator workflow by hand with `run_pgo_train` ticked. Copy the
  two files of its `pgo-fat` artifact to `pgo/fat/` and open a pull request.
- Or, on a host with Amiberry, the Kickstart ROMs (`AMINETXDUO_KICKSTART`),
  the Workbench 3.1 disks (`AMINETXDUO_ADF_DIR`), Picasso96
  (`AMINETXDUO_P96_DIR`) and Xvfb:

      tests/tools/run-pgo-train-all.sh -p fat

  It builds the instrumented images, boots three emulated A1200s (A2065,
  X-Surf-100, PCMCIA NE2000), runs a fixed workload on each and writes
  `pgo/fat/`. About 18 minutes, 10 of them the httpd load.

Train on the final source of a change. Two trainings of the same source
do not give identical files, so a profile is always committed, never made
inside a release build.

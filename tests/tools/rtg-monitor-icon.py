#!/usr/bin/env python3
"""Write the icon of a Picasso96 monitor driver for a graphics board.

    tests/tools/rtg-monitor-icon.py OUT BOARD

OUT is DEVS:Monitors/<board>.info of a guest drive, BOARD the board name
(uaegfx under Amiberry).  The monitor reads its board from the tool types
of this icon: tests/tools/run-console.sh and tests/tools/run-pgo-train.sh
stage it beside a copy of Devs/Monitors/Picasso96.

SPDX-License-Identifier: MIT
"""
import struct
import sys

board = sys.argv[2]
# NO SettingsFile.  The one the archive ships is configured for a PicassoIV --
# its own installer says so and tells you to re-attach it with Picasso96Mode --
# and a settings file naming another board is worse than none: uaegfx reports
# its own resolutions and wants no timing list at all.
tools = ["IgnoreMask=Yes",
         "BoardType=" + board]

W, H, D = 8, 8, 1
rowbytes = ((W + 15) // 16) * 2

# struct Gadget, 44 bytes, inside the DiskObject at offset 4.  GadgetRender is
# non-NULL so the Image below it is read; SelectRender and GadgetText are not.
gadget = struct.pack(">LhhhhHHHLLLLLHL",
                     0,            # NextGadget
                     0, 0, W, H,   # LeftEdge, TopEdge, Width, Height
                     0x0004,       # Flags: GADGIMAGE
                     0, 1,         # Activation, GadgetType (BOOLGADGET)
                     1,            # GadgetRender, any non-zero
                     0, 0, 0, 0,   # SelectRender, GadgetText, Mutual, Special
                     0, 0)         # GadgetID, UserData
assert len(gadget) == 44, len(gadget)

# struct DiskObject: magic, version, the gadget, then the pointers that say
# which of the sections after it are present.
obj = struct.pack(">HH", 0xE310, 1) + gadget + struct.pack(
    ">BBLLLLLLL",
    3, 0,       # do_Type = WBTOOL, pad
    0,          # DefaultTool: none
    1,          # ToolTypes: present
    0x80000000, 0x80000000,   # CurrentX, CurrentY = NO_ICON_POSITION
    0,          # DrawerData
    0,          # ToolWindow
    4096)       # StackSize
assert len(obj) == 78, len(obj)

image = struct.pack(">hhhhhLBBL", 0, 0, W, H, D, 1, 0x1, 0x0, 0)
bits = bytes([0xFF] + [0x81] * (H - 2) + [0xFF]) if rowbytes == 1 else \
       b"".join(struct.pack(">H", v) for v in
                [0xFF00] + [0x8100] * (H - 2) + [0xFF00])

tt = struct.pack(">L", (len(tools) + 1) * 4)
for t in tools:
    b = t.encode("latin-1") + b"\0"
    tt += struct.pack(">L", len(b)) + b

with open(sys.argv[1], "wb") as fh:
    fh.write(obj + image + bits + tt)

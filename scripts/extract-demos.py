#!/usr/bin/env python3
"""Extracts the original's attract mode demos into res/demos.

When the title screen has waited 200 of its 6 frame loops with no key pressed,
the original plays one of the demos it carries, picked at random, then shows
the high score table and goes back to the title. They are in UNPACKED_DAVE.EXE
at DEMOS, the far pointer 0b31:0000 the game keeps at DS:0x57a4:

- a u32 count (5), then that many u32 offsets from DEMOS to each demo;
- a demo is the level it plays (0 based, as the game's level index at
  DS:0x56f4) followed by one byte per frame of the game's main loop, up to the
  END byte;
- a frame byte holds the direction in its low 4 bits, as the input reader at
  0x61af returns it (0 up, 1 up and right, 2 right, 3 down and right, 4 down,
  5 down and left, 6 left, 7 up and left, 8 none), the fire button (Ctrl) in
  bit 7 and the jetpack button (Alt) in bit 6;
- GAP followed by a count n stands for n + 1 frames with nothing pressed.

The game decodes them at 0x4827 and records them the same way (with the
debug switch at DS:0xa8). Each demo is written as is, the level byte through
the END byte, to res/demos/demoN.dav, N from 1; game.c plays them.

usage: extract-demos.py [original directory] [res directory]
"""

import os
import struct
import sys

# The image starts after the 0x200 byte MZ header; 0b31:0000 is image 0xb310.
DEMOS = 0x200 + 0xB310
GAP = 0x20
END = 0x30


def demo(d, start):
    """The bytes of the demo at start, the level through END, checked as it goes."""
    p = start + 1
    while d[p] != END:
        if d[p] == GAP:
            p += 2
            continue
        if (d[p] & 0x0F) > 8:
            raise SystemExit("demo at 0x%x: direction %d at 0x%x" % (start, d[p] & 0x0F, p))
        p += 1
    return d[start:p + 1]


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    original = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, "..", "original")
    res = sys.argv[2] if len(sys.argv) > 2 else os.path.join(here, "..", "res")
    with open(os.path.join(original, "UNPACKED_DAVE.EXE"), "rb") as f:
        d = f.read()

    count = struct.unpack_from("<I", d, DEMOS)[0]
    offsets = struct.unpack_from("<%dI" % count, d, DEMOS + 4)
    folder = os.path.join(res, "demos")
    os.makedirs(folder, exist_ok=True)
    for index, offset in enumerate(offsets):
        data = demo(d, DEMOS + offset)
        path = os.path.join(folder, "demo%d.dav" % (index + 1))
        with open(path, "wb") as f:
            f.write(data)
        print("wrote %s: level %d, %d bytes" % (path, data[0] + 1, len(data)))


if __name__ == "__main__":
    main()

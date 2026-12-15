#!/usr/bin/env python3
"""Writes a random demo, in the original's demo format, for a level.

usage: random_demo.py <level 1..10> <seed> <steps> <out.dav>

Random runs of the original's eight directions and nothing, held for a few
steps each and biased to the right, with now and then a press of fire or of
the jetpack. trace_demo.py --dav plays one in the original, -verify-demo in
the port; tests/demos/demo11.dav to demo20.dav are one per level, which is
how the levels the original's five demos never visit are checked. The same
level, seed and steps always give the same file.
"""
import random, sys

# (direction, fewest and most steps held); 8 is nothing.
MOVES = [(2, 10, 60), (2, 10, 60), (6, 5, 30), (0, 1, 3), (1, 5, 40), (1, 5, 40), (7, 5, 30),
         (4, 5, 25), (8, 3, 30), (0, 10, 30)]
GAP = 0x20   # n + 1 steps with nothing pressed
END = 0x30


def main():
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    level, seed, steps, out = int(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
    rng = random.Random(seed)
    frames = []
    while len(frames) < steps:
        direction, fewest, most = rng.choice(MOVES)
        held = rng.randint(fewest, most)
        fire = rng.random() < 0.15
        jetpack = rng.random() < 0.06
        for i in range(held):
            frame = direction
            if i == 0 and fire:
                frame |= 0x80
            if i == 0 and jetpack:
                frame |= 0x40
            frames.append(frame)
    data = bytearray([level - 1])
    idle = 0
    for frame in frames[:steps] + [None]:
        if frame == 8:
            idle += 1
            continue
        while idle > 0:
            run = min(idle, 256)
            data += bytes([GAP, run - 1])
            idle -= run
        if frame is not None:
            data.append(frame)
    data.append(END)
    open(out, 'wb').write(data)


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
"""Plays a demo in the original game and writes what happens, step by step.

usage: trace_demo.py <n> <out.trace> [--dav file.dav]

Runs original/UNPACKED_DAVE.EXE (gitignored) headless in emu.py's 8086
interpreter, lets the title screen time out into demo n (1 to 5) and, after
each pass of the main loop the demo plays, writes the state the port's
-verify-demo checks it against (trace.c, tests/demos/demo<n>.trace): the
level, Dave's x, y, state flags and sprite, the score and the lives left, and the
monsters in play and the shots in flight, in level pixels. With --dav the demo
played is that file instead, in the original's demo format (a recording the
port made with -record, or any other), so the original can be checked on any
level. After a death the original waits for a key before the next life, which
a demo never presses, so the trace ends there, with a line saying so. Needs
capstone (pip install capstone).
A demo takes the interpreter 10 to 50 seconds.
"""
import os, sys, time
from emu import Halt, SI
from dos import DOS, LOAD_SEG

DSEG = LOAD_SEG + 0x254D
CSEG = LOAD_SEG

# The original's globals (offsets in its data segment).
MODE = 0xAA          # 1 while a demo plays, 2 the high score table after it
LEVEL = 0x56F4       # 0 based
DAVE_X = 0x56EA      # on its screen
DAVE_Y = 0x56EC
DAVE_FLAGS = 0x6156
DAVE_SPRITE = 0x573E
SCORE = 0x4C60       # u32
LIVES = 0x56EE       # besides the one being played
SCROLL = 0x57A0      # the screen's first column
DEMO_POS = 0x57A2    # the demo byte read next
DEMO_PTR = 0x57A4    # far pointer to the demos: u32 count, u32 offsets, data
MONSTER_ON = 0x5742  # four of each: enabled, x (on the screen), y
MONSTER_X = 0x574A
MONSTER_Y = 0x5752
SHOTS = 0x56F6       # five slots of 14 bytes: active, x (on the screen), y
# Where the code is hooked.
TITLE_LOOP = 0x092A  # the title's wait loop, si counting to 200
DEMO_PICK = 0x0993   # right after it picked a demo at random
MAIN_LOOP = 0x0283   # the top of the main loop
NEXT_LIFE = 0x3235   # blinks Dave and waits for a key before a life goes on


def main():
    args = sys.argv[1:]
    dav = None
    if '--dav' in args:
        i = args.index('--dav')
        dav = open(args[i + 1], 'rb').read()
        del args[i:i + 2]
    if len(args) != 2:
        sys.exit(__doc__)
    number = int(args[0])
    out = open(args[1], 'w')

    cpu = DOS()
    cpu.verbose = False
    cpu.load()
    steps = [0]

    def ds(offset):
        return cpu.rw(DSEG, offset)

    def signed(offset):
        return cpu.sx(ds(offset), 16)

    def title_timeout(c):
        # Ends the title's wait after this pass, as if 200 had gone by with no key.
        c.r[SI] = 0xC7

    def pick_demo(c):
        seg, off = ds(DEMO_PTR + 2), ds(DEMO_PTR)
        start = c.rw(seg, off + 4 + 4 * (number - 1))
        if dav is not None:
            # The file goes where demo 1 starts; what follows it is the CGA
            # artwork's packed source, unused once a VGA game has started.
            start = c.rw(seg, off + 4)
            base = seg * 16 + off + start
            c.mem[base:base + len(dav)] = dav
        c.ww(DSEG, DEMO_POS, start)

    def main_loop(c):
        mode = ds(MODE)
        if mode != 1:
            if steps[0]:
                raise Halt('the demo ended')
            return
        steps[0] += 1
        scroll = ds(SCROLL) * 16
        monsters = ['%d,%d' % (signed(MONSTER_X + 2 * i) + scroll, signed(MONSTER_Y + 2 * i))
                    for i in range(4) if ds(MONSTER_ON + 2 * i)]
        shots = ['%d,%d' % (signed(SHOTS + 14 * i + 2) + scroll, signed(SHOTS + 14 * i + 4))
                 for i in range(5) if ds(SHOTS + 14 * i) == 1]
        out.write('%d %d %d %02x %d %d %d m:%s s:%s\n' % (
            ds(LEVEL) + 1, signed(DAVE_X) + scroll, signed(DAVE_Y), ds(DAVE_FLAGS), ds(DAVE_SPRITE),
            ds(SCORE) | ds(SCORE + 2) << 16, signed(LIVES),
            ';'.join(sorted(monsters, key=lambda p: tuple(map(int, p.split(','))))) or '-',
            ';'.join(sorted(shots, key=lambda p: tuple(map(int, p.split(','))))) or '-'))

    def next_life(c):
        # The wait reads the keyboard, not the demo: a demo goes no further.
        if steps[0]:
            out.write('# Dave died: the original waits for a key here\n')
            raise Halt('Dave died, the original waits for a key')

    cpu.hooks[(CSEG, NEXT_LIFE)] = next_life
    cpu.hooks[(CSEG, TITLE_LOOP)] = title_timeout
    cpu.hooks[(CSEG, DEMO_PICK)] = pick_demo
    cpu.hooks[(CSEG, MAIN_LOOP)] = main_loop
    out.write('# demo %s, traced from UNPACKED_DAVE.EXE by scripts/trace-original/trace_demo.py\n' % (
        os.path.basename(dav_name(sys.argv)) if dav is not None else number))
    started = time.time()
    try:
        while True:
            cpu.step()
    except Halt as e:
        sys.stderr.write('%s: %d steps, %.0f s\n' % (e, steps[0], time.time() - started))
    out.close()


def dav_name(argv):
    return argv[argv.index('--dav') + 1]


if __name__ == '__main__':
    main()

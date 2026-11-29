#!/usr/bin/env python3
"""mkscript.py SEED FRAMES [--players 2] [--sweep] -- a played game's input
script for the compares (mame_compare.h's "frame name hex" lines): a coin,
start 1 (or two coins and start 2), then the stick held one way for a while
at a time and the hammer now and then, from a seeded random walk. With
--sweep (the seed unused): left and right by turns, 150 frames each, and
the hammer every 8 frames of each, a busier game."""
import random
import sys

def main():
    seed, frames = int(sys.argv[1]), int(sys.argv[2])
    players = 2 if "--players" in sys.argv and sys.argv[sys.argv.index("--players") + 1] == "2" else 1
    r = random.Random(seed)
    ev = []
    t = 90
    for _ in range(players):
        ev += [(t, "coins", 0x20), (t + 6, "coins", 0)]
        t += 30
    t += 60
    start = 0x08 if players == 1 else 0x80
    ev += [(t, "buttons", start), (t + 6, "buttons", 0)]
    t += 120
    dirs = [0x01, 0x02, 0x04, 0x08]
    if "--sweep" in sys.argv:
        for i, b in enumerate(range(t, frames - 150, 150)):
            ev.append((b, "p1", 0x01 if i % 2 else 0x04))
            for f in range(b, b + 150, 8):
                ev += [(f, "buttons", 0x01), (f + 3, "buttons", 0)]
        t = frames
    while t < frames:
        hold = r.randint(20, 120)
        ev.append((t, "p1", r.choice(dirs) if r.random() < 0.9 else 0))
        if r.random() < 0.5:
            f = t + r.randint(0, hold - 8)
            ev += [(f, "buttons", 0x01), (f + 4, "buttons", 0)]
        t += hold
    ev.sort(key=lambda e: e[0])
    for f, name, v in ev:
        if f < frames:
            print(f, name, "%02x" % v)

main()

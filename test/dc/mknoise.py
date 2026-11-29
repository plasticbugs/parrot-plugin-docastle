#!/usr/bin/env python3
# mknoise.py -- writes src/dcnoise.h: the SN76489A's noise register (17
# bits, MAME's feedback 0x10000, taps 0x04 and 0x08) shifted 2^k times at
# once, white and periodic. A shift is linear in the bits, so 2^k of them
# are a 17x17 matrix: entry [k][j] is what bit j alone becomes. After 2
# shifts the register repeats every 32,767 more (white: x^15 + x + 1) or
# every 15 (periodic), which this checks, so k goes to 15 and to 4.
# dcsound.c uses it for a silent noise channel's shifts.
import sys

def step(rng, white):
    t1 = (rng & 0x04) != 0
    t2 = (rng & 0x08) != 0
    rng >>= 1
    if t1 != (t2 and white):
        rng |= 0x10000
    return rng

def apply(m, x):
    y = 0
    for j in range(17):
        if x >> j & 1:
            y ^= m[j]
    return y

PERIOD = (15, 32767)                    # [white]
KS = (5, 16)                            # the matrices each needs: n up to the period + 1

def tables(white):
    m = [step(1 << j, white) for j in range(17)]
    out = []
    for _ in range(KS[white]):
        out.append(m)
        m = [apply(m, m[j]) for j in range(17)]     # (m applied twice)
    return out

def check(white):
    import random
    t = tables(white)
    for _ in range(200):
        x = random.randrange(1 << 17)
        n = random.randrange(1, 2 + PERIOD[white])
        y = x
        for _ in range(n):
            y = step(y, white)
        z = x
        for k in range(KS[white]):
            if n >> k & 1:
                z = apply(t[k], z)
        assert y == z, (x, n)
    for _ in range(8 if white else 200):    # the period, from any register
        x = random.randrange(1 << 17)
        for _ in range(2):
            x = step(x, white)
        y = x
        for _ in range(PERIOD[white]):
            y = step(y, white)
        assert y == x, (x, white)

for w in (0, 1):
    check(w)
lines = ["// src/dcnoise.h -- made by test/dc/mknoise.py (see it). Don't edit.",
         "#define DC_NOISE_PERIOD_WHITE %d" % PERIOD[1],
         "#define DC_NOISE_PERIOD_PERIODIC %d" % PERIOD[0]]
for w, name in ((1, "white"), (0, "periodic")):
    lines.append("static const uint32_t dc_noise_%s[%d][17] = {" % (name, KS[w]))
    for m in tables(w):
        lines.append("    {" + ", ".join("0x%05x" % v for v in m) + "},")
    lines.append("};")
open(sys.argv[1] if len(sys.argv) > 1 else "src/dcnoise.h", "w").write("\n".join(lines) + "\n")

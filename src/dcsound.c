// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// dcsound.c -- see dcsound.h. The chip is MAME 0.288's sn76496.cpp
// (Nicola Salmoria and others) as the SN76489A: write(), the volume table
// and sound_stream_update(), in C. MAME's license (BSD-3-Clause) applies:
// see THIRD-PARTY.md.
//
// MAME runs each chip a stream sample at a time, 2 million a second, and
// changes its outputs at every 8th (s = 7, 15, 23, ...: an "update"). Here
// each channel's next edge is worked out from its count, and a sample
// adds up how long each output was high in it, times its volume. The
// edges, the noise's shifts and the writes' samples are MAME's.
#include "dcsound.h"

#include <string.h>

#include "dcboard.h"

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define DCS_HOT __attribute__((section(".time_critical.dcs")))
#else
#define DCS_HOT
#endif

#define FEEDBACK 0x10000
#define TAP1 0x04
#define TAP2 0x08

typedef struct {
    uint16_t reg[8];
    uint8_t last;
    int32_t volume[4];
    int32_t period[4];
    uint32_t rng;
    uint8_t output[4];
    uint64_t edge[4];                   // the stream sample of each channel's next edge (an update)
    uint64_t at;                        // the sample the chip has been run to
    int64_t acc;                        // sum of volume x samples high, since the last take
} chip_t;

static chip_t s_chip[4];
static int32_t s_vol[16];
float dcs_gain = 1.0f;

// the writes not made yet, in time order
#define QN 1024
static struct { uint64_t tick; uint8_t chip, data; } s_q[QN];
static unsigned s_qr, s_qw;

static int64_t s_base;                  // the samples' start, in stream samples (before 0: silence)
static uint64_t s_num = (uint64_t)DC_SN_RATE * ARC_PCM_PERIOD_T, s_den = (uint64_t)ARC_CONSOLE_HZ * ARC_PCM_N;
static float s_hp_a = 0.98436f;         // the high-pass's pole at 15 Hz: 1 / (1 + 2 pi 15 / 5930.6)
static uint64_t s_j;                    // samples made
static float s_hp_x, s_hp_y;

void dcs_init(void) {
    memset(s_chip, 0, sizeof s_chip);
    double out = 0x7fff / 4;            // (MAX_OUTPUT / 4 as an int, then a double)
    for (int i = 0; i < 15; i++) {
        s_vol[i] = (int32_t)(out > 0x7fff / 4 ? 0x7fff / 4 : out);
        out /= 1.258925412;
    }
    s_vol[15] = 0;
    for (int c = 0; c < 4; c++) {
        chip_t *k = &s_chip[c];
        for (int i = 0; i < 4; i++) {
            k->period[i] = i == 3 ? 0 : 0x400;
            k->volume[i] = s_vol[k->reg[i * 2 + 1]];
            // count 0: each channel's first edge is the first update
            k->edge[i] = 7;
        }
        k->rng = FEEDBACK;
        k->output[3] = k->rng & 1;
    }
    s_qr = s_qw = 0;
    s_base = 0;
    s_j = 0;
    s_hp_x = s_hp_y = 0;
}

// run the chip to sample `to` (not inclusive), adding up its outputs
static DCS_HOT void run(chip_t *k, uint64_t to) {
    uint64_t at = k->at;
    if (to <= at) return;
    int64_t acc = k->acc;
    for (int i = 0; i < 4; i++) {
        uint64_t t = at, e = k->edge[i];
        const int32_t vol = k->volume[i];
        uint8_t o = k->output[i];
        // the output holds from the edge's sample on (an update changes the
        // sample it's at)
        while (e < to) {
            if (o) acc += (int64_t)vol * (int64_t)(e - t);
            t = e;
            if (i < 3) {
                o ^= 1;
                e += 8 * (uint64_t)(k->period[i] > 0 ? k->period[i] : 1);
            } else {
                if (((k->rng & TAP1) != 0) != (((k->rng & TAP2) != 0) && (k->reg[6] & 4))) {
                    k->rng >>= 1;
                    k->rng |= FEEDBACK;
                } else
                    k->rng >>= 1;
                o = k->rng & 1;
                e += 8 * (uint64_t)(k->period[3] > 0 ? k->period[3] : 1);
            }
        }
        if (o) acc += (int64_t)vol * (int64_t)(to - t);
        k->output[i] = o;
        k->edge[i] = e;
    }
    k->acc = acc;
    k->at = to;
}

// a write at the chip's present sample (the chip run to it first)
static void write(chip_t *k, uint8_t data) {
    int r;
    if (data & 0x80) {
        r = (data & 0x70) >> 4;
        k->last = (uint8_t)r;
        k->reg[r] = (uint16_t)((k->reg[r] & 0x3f0) | (data & 0x0f));
    } else
        r = k->last;
    const int c = r >> 1;
    switch (r) {
    case 0:
    case 2:
    case 4:
        if ((data & 0x80) == 0) k->reg[r] = (uint16_t)((k->reg[r] & 0x0f) | ((data & 0x3f) << 4));
        k->period[c] = k->reg[r] != 0 ? k->reg[r] : 0x400;
        if (r == 4 && (k->reg[6] & 3) == 3) k->period[3] = k->period[2] << 1;
        break;
    case 1:
    case 3:
    case 5:
    case 7:
        k->volume[c] = s_vol[data & 0x0f];
        if ((data & 0x80) == 0) k->reg[r] = (uint16_t)((k->reg[r] & 0x3f0) | (data & 0x0f));
        break;
    case 6: {
        if ((data & 0x80) == 0) k->reg[r] = (uint16_t)((k->reg[r] & 0x3f0) | (data & 0x0f));
        const int n = k->reg[6];
        k->period[3] = ((n & 3) == 3) ? (k->period[2] << 1) : (1 << (5 + (n & 3)));
        k->rng = FEEDBACK;
        break;
    }
    }
}

void dcs_write(int chip, uint8_t data, uint64_t tick) {
    if (s_qw - s_qr == QN) {            // full: the oldest made now
        chip_t *k = &s_chip[s_q[s_qr % QN].chip];
        run(k, s_q[s_qr % QN].tick);
        write(k, s_q[s_qr % QN].data);
        s_qr++;
    }
    s_q[s_qw % QN].tick = tick;
    s_q[s_qw % QN].chip = (uint8_t)chip;
    s_q[s_qw % QN].data = data;
    s_qw++;
}

void dcs_shift(int64_t ticks) { s_base -= ticks; }

void dcs_rate(uint32_t hz) {
    s_num = DC_SN_RATE;
    s_den = hz;
    s_hp_a = 1.0f / (1.0f + 2 * 3.14159265f * 15.0f / (float)hz);
}

void dcs_start(uint64_t board_cycle) {
    s_base = (int64_t)(board_cycle * DC_SN_RATE / DC_HZ);
    s_j = 0;
}

// sample j's end, in stream samples: the cart's rate, ARC_PCM_N in ARC_PCM_PERIOD_T
static inline int64_t sample_end(uint64_t j) {
    return s_base + (int64_t)((j + 1) * s_num / s_den);
}

void DCS_HOT dcs_samples(int16_t *out, int n, uint64_t board_cycle) {
    (void)board_cycle;
    const float a = s_hp_a;
    for (int i = 0; i < n; i++, s_j++) {
        const int64_t start0 = s_j ? sample_end(s_j - 1) : s_base, end0 = sample_end(s_j);
        if (end0 <= 0) {                // (a sample before power on: silence)
            out[i] = 0;
            continue;
        }
        const uint64_t start = start0 > 0 ? (uint64_t)start0 : 0, end = (uint64_t)end0;
        // the writes up to the sample's end, each at its own sample
        while (s_qr != s_qw && s_q[s_qr % QN].tick < end) {
            chip_t *k = &s_chip[s_q[s_qr % QN].chip];
            run(k, s_q[s_qr % QN].tick);
            write(k, s_q[s_qr % QN].data);
            s_qr++;
        }
        int64_t sum = 0;
        for (int c = 0; c < 4; c++) {
            chip_t *k = &s_chip[c];
            if (k->at < start) {        // (before the samples started: just run)
                run(k, start);
                k->acc = 0;
            }
            run(k, end);
            sum += k->acc;
            k->acc = 0;
        }
        // the mean, each chip at 0.25 (MAME's route), in int16 units
        const float x = (float)sum * 0.25f / (float)(end0 - start0) * dcs_gain;
        s_hp_y = a * (s_hp_y + x - s_hp_x);
        s_hp_x = x;
        float y = s_hp_y;
        if (y > 32767.f) y = 32767.f;
        if (y < -32768.f) y = -32768.f;
        out[i] = (int16_t)y;
    }
}

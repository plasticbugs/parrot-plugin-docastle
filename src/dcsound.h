// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// dcsound.h -- the board's four SN76489As (4 MHz, MAME's routes 0.25 each
// into one speaker) as the cart's samples: each sample the mean of the
// chips' output over its time, worked out from the chips' edges instead of
// MAME's 2 MHz stream. The chips are MAME 0.288's sn76496.cpp, tick for
// tick: a write takes effect at the stream sample MAME's update gives it.
#pragma once
#include <stdint.h>

#include "arcade/arclist.h"

void dcs_init(void);
// a write to chip 0-3, from stream sample `tick` (2 MHz from power on) on
void dcs_write(int chip, uint8_t data, uint64_t tick);
// the next n samples (the cart's rate: ARC_PCM_N in ARC_PCM_PERIOD_T of
// the console's cycles), the resting level taken off. Until the game's
// first write they're silence: MAME's chips start at full volume, a
// buzz of a third of a second, left out here. Sample j covers the
// stream from dcs_start + j * DCS_TICKS_PER_SAMPLE.
void dcs_samples(int16_t *out, int n, uint64_t board_cycle);
// where the samples start: the board's time (its CPUs' cycles) when the
// lists start; before that, dcs_samples' timeline starts at 0
void dcs_start(uint64_t board_cycle);
// another rate, for the Mac tests (before the first samples)
void dcs_rate(uint32_t hz);
// the samples' timeline moved later by `ticks` stream samples (the Mac tests)
void dcs_shift(int64_t ticks);
// the gain (1.0: MAME's level)
extern float dcs_gain;

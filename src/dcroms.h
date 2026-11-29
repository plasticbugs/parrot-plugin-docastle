// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// dcroms.h -- the docastle set's ROMs, from MAME 0.288's ROM_START( docastle ):
// each by its size and CRC-32 (lib/arcade/arcroms.h finds them by those,
// loose or zipped), and where it goes. The sprite CPU's 01d.bin isn't read.
#pragma once
#include <stdint.h>

#include "arcade/arcroms.h"

typedef struct {
    uint8_t sprites[0x8000];            // gfx2 (first: the start's scratch, with main)
    uint8_t main[0x8000];               // maincpu 0000-7fff
    uint8_t sub[0x4000];                // subcpu 0000-3fff
    uint8_t prom[0x200];                // proms (the first 256 bytes are the palette)
} dc_rom_t;

#define DC_NROMS 11
// The list, its `to`s pointing into r, and the tiles' ROM (gfx1, 16 KB,
// which only the start needs) to `tiles`.
void dc_rom_list(dc_rom_t *r, uint8_t *tiles, arc_rom_t roms[DC_NROMS]);

// The ROMs in four passes, so the start needs no buffer of its own: each
// pass's zip pieces go where a later pass puts its ROMs, and the last's in
// `spare` (20 KB or more: an 8 KB ROM twice and 4 KB). The tiles go into r->sub
// first, and tiles(ctx, r->sub, r->prom) turns them into the picture's
// table before the sub CPU's ROM goes there. load(ctx, roms, n, buf, max)
// is arc_roms_load (or arc_roms_take_mem) with its file bound in, and
// returns the found bits. Returns the found bits of dc_rom_list's order
// (for arc_roms_missing with `all`).
typedef uint32_t (*dc_load_fn)(void *ctx, const arc_rom_t *roms, int n, uint8_t *buf, uint32_t max);
uint32_t dc_roms_load(dc_rom_t *r, uint8_t *spare, uint32_t spare_size, dc_load_fn load,
                      void (*tiles)(void *ctx, const uint8_t *tiles, const uint8_t *prom), void *ctx,
                      arc_rom_t all[DC_NROMS]);

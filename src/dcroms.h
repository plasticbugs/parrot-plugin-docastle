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
    uint8_t main[0x8000];               // maincpu 0000-7fff
    uint8_t sub[0x4000];                // subcpu 0000-3fff
    uint8_t tiles[0x4000];              // gfx1
    uint8_t sprites[0x8000];            // gfx2
    uint8_t prom[0x200];                // proms (the first 256 bytes are the palette)
} dc_rom_t;

#define DC_NROMS 11
// the list, its `to`s pointing into r
void dc_rom_list(dc_rom_t *r, arc_rom_t roms[DC_NROMS]);

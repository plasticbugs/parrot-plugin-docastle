// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// dcroms.c -- see dcroms.h. The names, sizes and CRC-32s are MAME 0.288's
// (src/mame/universal/docastle.cpp, ROM_START( docastle )).
#include "dcroms.h"

void dc_rom_list(dc_rom_t *r, uint8_t *tiles, arc_rom_t roms[DC_NROMS]) {
    const arc_rom_t list[DC_NROMS] = {
        {"01p_a1.bin", 0x2000, 0x17c6fc24, r->main + 0x0000},
        {"01n_a2.bin", 0x2000, 0x1d2fc7f4, r->main + 0x2000},
        {"01l_a3.bin", 0x2000, 0x71a70ba9, r->main + 0x4000},
        {"01k_a4.bin", 0x2000, 0x479a745e, r->main + 0x6000},
        {"07n_a0.bin", 0x4000, 0xf23b5cdb, r->sub},
        {"03a_a5.bin", 0x4000, 0x0636b8f4, tiles},
        {"04m_a6.bin", 0x2000, 0x3bbc9b26, r->sprites + 0x0000},
        {"04l_a7.bin", 0x2000, 0x3dfaa9d1, r->sprites + 0x2000},
        {"04j_a8.bin", 0x2000, 0x9afb16e9, r->sprites + 0x4000},
        {"04h_a9.bin", 0x2000, 0xaf24bce0, r->sprites + 0x6000},
        {"09c.bin", 0x0200, 0x066f52bc, r->prom},
    };
    for (int i = 0; i < DC_NROMS; i++) roms[i] = list[i];
}

// the passes: which ROMs (dc_rom_list's order), and where the pieces go
enum { BUF_SPRITES_MAIN, BUF_SPRITES, BUF_SPARE };
static const struct { uint8_t first, n, buf; } s_pass[] = {
    {5, 1, BUF_SPRITES_MAIN},           // the tiles (into r->sub), then turned
    {10, 1, BUF_SPRITES_MAIN},          // the PROM
    {4, 1, BUF_SPRITES_MAIN},           // the sub CPU's (over the tiles)
    {0, 4, BUF_SPRITES},                // the main CPU's
    {6, 4, BUF_SPARE},                  // the sprites
};

uint32_t dc_roms_load(dc_rom_t *r, uint8_t *spare, uint32_t spare_size, dc_load_fn load,
                      void (*tiles)(void *ctx, const uint8_t *tiles, const uint8_t *prom), void *ctx,
                      arc_rom_t all[DC_NROMS]) {
    dc_rom_list(r, r->sub, all);
    uint32_t found = 0;
    for (unsigned p = 0; p < sizeof s_pass / sizeof s_pass[0]; p++) {
        uint8_t *buf = s_pass[p].buf == BUF_SPARE ? spare : r->sprites;
        const uint32_t max = s_pass[p].buf == BUF_SPARE ? spare_size
                             : s_pass[p].buf == BUF_SPRITES ? sizeof r->sprites
                                                            : sizeof r->sprites + sizeof r->main;
        const uint32_t got = load(ctx, all + s_pass[p].first, s_pass[p].n, buf, max);
        found |= got << s_pass[p].first;
        if (p == 1 && (found & (1u << 5 | 1u << 10)) == (1u << 5 | 1u << 10)) tiles(ctx, r->sub, r->prom);
    }
    return found;
}

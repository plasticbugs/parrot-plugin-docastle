// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// dcroms.c -- see dcroms.h. The names, sizes and CRC-32s are MAME 0.288's
// (src/mame/universal/docastle.cpp, ROM_START( docastle )).
#include "dcroms.h"

void dc_rom_list(dc_rom_t *r, arc_rom_t roms[DC_NROMS]) {
    const arc_rom_t list[DC_NROMS] = {
        {"01p_a1.bin", 0x2000, 0x17c6fc24, r->main + 0x0000},
        {"01n_a2.bin", 0x2000, 0x1d2fc7f4, r->main + 0x2000},
        {"01l_a3.bin", 0x2000, 0x71a70ba9, r->main + 0x4000},
        {"01k_a4.bin", 0x2000, 0x479a745e, r->main + 0x6000},
        {"07n_a0.bin", 0x4000, 0xf23b5cdb, r->sub},
        {"03a_a5.bin", 0x4000, 0x0636b8f4, r->tiles},
        {"04m_a6.bin", 0x2000, 0x3bbc9b26, r->sprites + 0x0000},
        {"04l_a7.bin", 0x2000, 0x3dfaa9d1, r->sprites + 0x2000},
        {"04j_a8.bin", 0x2000, 0x9afb16e9, r->sprites + 0x4000},
        {"04h_a9.bin", 0x2000, 0xaf24bce0, r->sprites + 0x6000},
        {"09c.bin", 0x0200, 0x066f52bc, r->prom},
    };
    for (int i = 0; i < DC_NROMS; i++) roms[i] = list[i];
}

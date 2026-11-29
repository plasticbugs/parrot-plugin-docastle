// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// dcpic.h -- Mr. Do's Castle's picture on the console. The arcade's screen
// is portrait (MAME's ROT270): 192 x 240 once turned. Its play field, the
// lines above the bottom row from DCP_FIELD_Y0 on (16: the top of the sky
// not shown), is scaled to 160 x 192 (lib/scalen: columns by 5/6, lines
// 216 to 192) in the middle of the TV, at x 48. Built with DCP_FIELD_Y0 0
// and DCP_SKY 20 instead, all of the sky shows (the monsters come in there,
// and the one with the EXTRA letter waits there), made half as tall, two
// lines into one, and the rest is scaled evenly to the lines left
// (CMakeLists.txt's DC_TOP and DC_SKY). The scores, 1ST and 2ND,
// the lives and SCENE go in the margins at the arcade's own size, and the
// play field shows the castle's wall where they were.
//
// Only what changed is made again: the TV's bands that read a tile
// written or a sprite that moved (its old place and its new one), and in
// them the spans of 8 pixels those columns reach. The picture is the same
// as dcvideo.c's turned and scaled (test/dc checks it).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "arcade/arcscreen.h"
#include "dcvideo.h"

#define DCP_W 192                       // the turned picture
#define DCP_H 240
#ifndef DCP_FIELD_Y0
#define DCP_FIELD_Y0 16                 // the play field's first line (above it: not shown)
#endif
#ifndef DCP_SKY
#define DCP_SKY 0                       // its first lines made half as tall (even; 0: none)
#endif
#define DCP_FIELD_H (232 - DCP_FIELD_Y0) // its lines: down to the bottom row
#define DCP_TV_X 48                     // the play field on the TV: x 48-207, all 192 lines
#define DCP_TV_W 160

// The tiles' ROM (16 KB; turned into a table of 16 KB, and not read
// again) and the palette PROM: the PROM's colours to the console's
// (dcp_tms). Then the sprites' ROM (32 KB), read where it is from then on.
void dcp_init(const uint8_t *tiles, const uint8_t *prom);
void dcp_sprites(const uint8_t *sprites);
// pen (the PROM's index) to a TMS9918 colour, 1-15
extern uint8_t dcp_tms[256];
// v's picture into s: the bands that changed since the last call (all of
// them the first time, or after dcp_all())
void dcp_picture(arc_screen_t *s, const dcv_state_t *v);
void dcp_all(void);
// counts for the bench: lines of the turned picture drawn, bands scaled
extern uint32_t dcp_lines_drawn, dcp_bands_made;

#ifdef DCP_TEST
// The Mac tests: each band dcp_picture makes, in pens; v with the HUD's
// tiles made wall, as the play field shows them; dcvideo.c's picture
// turned (DCP_W x DCP_H; native: DCV_W x DCV_H of room); and a turned
// picture's play field scaled whole (DCP_TV_W x ARC_H), as scalen() does.
extern void (*dcp_band_hook)(int band, int k0, int k1, const uint8_t pens[8][DCP_TV_W]);   // (TV columns k0 to k1 - 1 made)
void dcp_hud_walled(const dcv_state_t *v, dcv_state_t *out);
void dcp_portrait_full(const dcv_state_t *v, uint8_t *out, uint8_t *native);
void dcp_scaled_full(const uint8_t *turned, uint8_t *out);
#endif

// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// dcpic.h -- Mr. Do's Castle's picture on the console. The arcade's screen
// is portrait (MAME's ROT270): 192 x 240 once turned. Its play field, the
// lines above the bottom row from DCP_FIELD_Y0 on (24: the top of the sky
// not shown), is all 192 of its columns as they are, and its 208 lines
// scaled to the TV's 192 (lib/scalen: of each 13, two made one), at TV
// x 0 to 191. Built with DCP_FIELD_Y0 0 and DCP_SKY 20 instead, all of the
// sky shows (the monsters come in there, and the one with the EXTRA letter
// waits there), made half as tall, two lines into one, and the rest is
// scaled evenly to the lines left (CMakeLists.txt's DC_TOP and DC_SKY).
// The scores, 1ST and 2ND, the lives and SCENE go in one column on the
// right, TV x 200 to 247, at the arcade's own size, and the play field
// shows the castle's wall where they were (in any scene's colours: the
// game has its HUD up while 1ST and 2ND are there, dcpic.c). EXTRA goes
// there too, under the scores, from the board's RAM (dcv_state_t's extra):
// the arcade's EXTRA flags are in the sky that isn't shown.
//
// The characters (the board's sprite entries from DCP_CHAR0 on: Mr. Do,
// his hammer, the unicorns and the EXTRA letter monsters) are the
// console's own 16x16 sprites where a line has room for them (4), Mr. Do
// first, and then a second sprite each for a second colour of another
// kind (Mr. Do's white, a letter monster's yellow) where the lines still
// allow. Each is scaled by itself, its 16 x 16 to DCP_CW x DCP_CH (16 x 15
// here: the play field's own scaling of 16 columns and lines from a place
// in step with it), the same columns and lines of it kept wherever it is,
// so it keeps its shape as it moves. The sprite has its
// most common colour; its other colours (eyes, a horn) go into the bitmap
// under it. A pixel of it the arcade shows something else in front of (a
// tile's pens 8-15, a later entry's pens 8-15) is left out of both. They
// are left out of the bitmap's strips, so one that moves costs only the
// bitmap places of its other colours. A character with no room on its
// lines is drawn into the bitmap, as all were up to 0.1.2.
//
// Only what changed is made again: the TV's bands that read a tile
// written or a sprite of the bitmap's that moved (its old place and its
// new one), the places of the characters' other colours, and in them the
// spans of 8 pixels those columns reach. The bitmap is dcvideo.c's picture
// without the characters made sprites, turned and scaled, with those
// characters' other colours over it (test/dc checks it).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "arcade/arcscreen.h"
#include "dcvideo.h"

#define DCP_W 192                       // the turned picture
#define DCP_H 240
#ifndef DCP_FIELD_Y0
#define DCP_FIELD_Y0 24                 // the play field's first line (above it: not shown)
#endif
#ifndef DCP_SKY
#define DCP_SKY 0                       // its first lines made half as tall (even; 0: none)
#endif
#define DCP_FIELD_H (232 - DCP_FIELD_Y0) // its lines: down to the bottom row
#define DCP_TV_X 0                      // the play field on the TV: x 0-191 (a multiple of 8), all 192 lines
#define DCP_TV_W 192                    // (its columns: DCP_W to this, lib/scalen's way)
#define DCP_HUD_X 192                   // the HUD's column: x 200-247 (dcpic.c's s_hud), after a gap of 8

// lib/scalen's rule (scalen_map) for n columns or lines to m: pair j (of
// n - m) is output (2j + 1) m / 2(n - m), and its second source line is
// that plus j + 1. Of 16 from a place in step with the scaling (column 0,
// the first line after the sky), 16 less the pairs that end in them are
// kept: a character's size on the TV.
#define DCP_PAIR_IN16_(n, m, j) \
    ((j) < (n) - (m) && (2 * (j) + 1) * (m) / (2 * ((n) - (m)) + ((n) == (m))) + (j) + 1 <= 15)
#define DCP_KEEP16_(n, m)                                                                                    \
    (16 - DCP_PAIR_IN16_(n, m, 0) - DCP_PAIR_IN16_(n, m, 1) - DCP_PAIR_IN16_(n, m, 2) - DCP_PAIR_IN16_(n, m, 3) - \
     DCP_PAIR_IN16_(n, m, 4) - DCP_PAIR_IN16_(n, m, 5) - DCP_PAIR_IN16_(n, m, 6) - DCP_PAIR_IN16_(n, m, 7))

// ---- the characters ----------------------------------------------------------------
#define DCP_CHAR0 100                   // the board's entries from here on are its characters
#define DCP_NCHAR (128 - DCP_CHAR0)
#define DCP_MRDO 103                    // Mr. Do's entry
#define DCP_CW DCP_KEEP16_(DCP_W, DCP_TV_W)  // a character on the TV: DCP_CW x DCP_CH of its 16 x 16
#define DCP_CH DCP_KEEP16_(DCP_FIELD_H - DCP_SKY, ARC_H - DCP_SKY / 2)

// what the picture keeps of a character (dcpic.c)
typedef struct {
    int16_t X0, Y0;                     // its place in the turned picture (the flip's applied)
    int16_t tvx, tvy;                   // the TV's place of its DCP_CW x DCP_CH (its sprites' top left)
    uint8_t code, base, flip;           // its ROM code, its colour's first pen, flips (1 x, 2 y)
    uint8_t nhw, col[2];                // the console's sprites it has (0: it's in the bitmap), their colours
    uint8_t mode, was_mode;             // in the bitmap's strips: 0 left out, 1 drawn, 2 its mask pens only
    uint8_t was_hw;                     // the sprites it had last picture
    uint8_t want;                       // sprites it would take (0: shows nothing)
    uint8_t two;                        // its colours have room for two (a second of another kind)
    uint32_t ckey;                      // the code and colour its colours are for (0: none yet)
    uint16_t m[DCP_CH], ov[DCP_CH];     // its pixels on the TV (bit u: column u), and those the bitmap shows
    uint8_t pen[DCP_CH][DCP_CW];        // their pens
    uint32_t hash, was_hash;            // the bitmap's pixels of it (place and pens): 0 none
    uint8_t b0, was_b0;                 // the bands they're in (b0 to b0 + 2), 8-pixel places a bit each
    uint32_t cells[3], was_cells[3];
} dcp_char_t;

// The room the characters as sprites take: the screen's sprite tables
// (lib/arcade) and the characters'. The plugin puts it where the card's
// file system was, which only the ROMs' loading needs.
typedef struct {
    arc_sprites_t spr;
    dcp_char_t chr[DCP_NCHAR];
    arc_sprite_t list[ARC_SPR_MAX];     // the sprites for this picture
} dcp_room_t;

// The tiles' ROM (16 KB; turned into a table of 16 KB, and not read
// again) and the palette PROM: the PROM's colours to the console's
// (dcp_tms). Then the sprites' ROM (32 KB), read where it is from then on.
void dcp_init(const uint8_t *tiles, const uint8_t *prom);
void dcp_sprites(const uint8_t *sprites);
// The characters as the console's sprites, in room (after arc_screen_init
// of s, before the first picture). Without it, all go into the bitmap.
void dcp_room(arc_screen_t *s, dcp_room_t *room);
// pen (the PROM's index) to a TMS9918 colour, 1-15
extern uint8_t dcp_tms[256];
// v's picture into s: the bands that changed since the last call (all of
// them the first time, or after dcp_all()), and the sprites
void dcp_picture(arc_screen_t *s, const dcv_state_t *v);
void dcp_all(void);
// counts for the bench: lines of the turned picture drawn, bands scaled,
// 8-pixel places scaled; the characters on the TV, those made sprites,
// those with no room (and the pictures with one), and those without the
// second sprite they wanted
extern uint32_t dcp_lines_drawn, dcp_bands_made, dcp_cells_made;
extern uint32_t dcp_chars_seen, dcp_chars_hw, dcp_chars_refused, dcp_pics_refused, dcp_second_refused;

#ifdef DCP_TEST
// The Mac tests: each band dcp_picture makes, in pens (its bitmap: the
// characters' other colours in); the HUD's column as drawn (TV x
// DCP_HUD_X on, TMS9918 colours, 0 where it never drew); dcvideo.c's
// picture turned (DCP_W x DCP_H; native: DCV_W x DCV_H of room); and a
// turned picture's play field scaled whole (DCP_TV_W x ARC_H), as scalen()
// does.
extern void (*dcp_band_hook)(int band, int k0, int k1, const uint8_t pens[8][DCP_TV_W]);   // (TV columns k0 to k1 - 1 made)
extern uint8_t dcp_hud_px[ARC_H][ARC_W - DCP_HUD_X];
void dcp_portrait_full(const dcv_state_t *v, uint8_t *out, uint8_t *native);
void dcp_scaled_full(const uint8_t *turned, uint8_t *out);
// the characters as the last picture left them (NULL without dcp_room)
const dcp_char_t *dcp_chars(void);
// a character's 16 x 16 to its DCP_CW x DCP_CH: the columns and lines of
// it kept (dcp_init's, from the play field's scaling)
extern uint8_t dcp_cpick[DCP_CW], dcp_rpick[DCP_CH];
// the TV's place of a turned picture's column X and play field line r
// (r = Y - DCP_FIELD_Y0), past the edges too
int dcp_tv_col(int X);
int dcp_tv_line(int r);
#endif

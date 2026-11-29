// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// dcpic.c -- see dcpic.h. The drawing rules are dcvideo.c's (MAME 0.288's
// docastle driver), turned as MAME's ROT270 turns the screen: the turned
// picture's (X, Y) is the bitmap's (Y, 247 - X).
//
// A tile at the tilemap's column c (8-15 of the bitmap's x is column 1)
// and row r (screen y 0 is row 4) is the turned picture's 8 x 8 at
// X = 8 (r - 4), Y = 240 - 8 c. A sprite at the bitmap's (sx, sy) is the
// turned picture's 16 x 16 at X = sy, Y = 232 - sx; its flip in x is a
// flip in Y, its flip in y a flip in X.
//
// The turned picture is never kept whole. It is drawn in strips of 8
// lines (strip s is the tilemap's column 30 - s) into a ring of SLOTS
// strips, only for the TV's bands that read a strip that changed, and
// scaled from there a band of 8 TV lines at a time, as lib/scalen's
// scalen() would scale the whole turned picture.
//
// The characters (dcpic.h) made the console's sprites are left out of the
// strips (but for a pen 15 of theirs, which still hides the entries behind
// it). Each is worked out by itself instead: the pixels of its 16 x 16 the
// arcade shows (its pens 8-14, with no tile's pen 8-15 and no later
// entry's pen 8-15 there), its DCP_CW x DCP_CH of those (dcp_cpick, dcp_rpick),
// its sprites' colours, and the rest, which the bitmap shows: those are
// put over the bands' scaled lines wherever a band is made.
#include "dcpic.h"

#include <string.h>

#include "scalen/scalen.h"

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define DCP_HOT __attribute__((section(".time_critical.dcp")))
#else
#define DCP_HOT
#endif
// the characters' work, once a character a picture: small rather than
// unrolled (all of the plugin's code is in RAM)
#if defined(__GNUC__) && !defined(__clang__)
#define DCP_SMALL __attribute__((noinline, optimize("Os")))
#else
#define DCP_SMALL __attribute__((noinline))
#endif

#define STRIPS (DCP_H / 8)              // 8-line strips of the turned picture
#define BANDS (ARC_H / 8)
#define SLOTS 4                         // the ring: strip s in slot s % SLOTS

uint8_t dcp_tms[256];
uint32_t dcp_lines_drawn, dcp_bands_made, dcp_cells_made;
uint32_t dcp_chars_seen, dcp_chars_hw, dcp_chars_refused, dcp_pics_refused, dcp_second_refused;

// the tiles turned, a line of 8 pens in a word: pens 0-3 in the low
// nibbles of its bytes, 4-7 in the high ones
static uint32_t s_tile[512][8];
static const uint8_t *s_sprites;        // the sprites' ROM, read turned as they're drawn
static uint8_t s_spr_used[256];         // the sprite has a pen of 8 or more (1), and a pen 15, a mask (2)

// the ring's lines: pens, and two bits a pixel (a byte for 8): fg, the
// tile's pen is 8-15; done, a sprite has drawn it, or masked it with pen
// 15 (a tile drawn clears it)
static uint8_t s_pens[SLOTS * 8][DCP_W] __attribute__((aligned(4)));
static uint8_t s_fg[SLOTS * 8][DCP_W / 8], s_done[SLOTS * 8][DCP_W / 8];
static int16_t s_slot[SLOTS];           // the strip each slot holds for this picture (-1: none)
#define LINE(Y) (((Y) >> 3) % SLOTS * 8 + ((Y) & 7))

static dcv_state_t s_last;              // what the last picture was made from
static bool s_all = true;
static scalen_map_t s_cols, s_rows;
static uint8_t s_band_lo[BANDS], s_band_hi[BANDS];     // the strips each TV band reads
static uint8_t s_kof[DCP_W];            // the TV column each column of the picture goes into
static uint8_t s_lof[DCP_FIELD_H];      // the TV line each line of the play field goes into
static int s_cper[2], s_rper[2];        // the scaling's steps: columns n to m, the lines after the sky n to m
uint8_t dcp_cpick[DCP_CW], dcp_rpick[DCP_CH];  // a character's columns and lines kept (below, "the characters")
static dcp_char_t *s_chr;               // the characters (dcp_room; NULL: all in the bitmap)
static arc_sprite_t *s_list;            // their sprites

void dcp_all(void) { s_all = true; }

// a tile line's pens of 8 or more (drawn over the sprites), bit x: each
// nibble's bit 3, gathered by a multiply (the four bits 8 apart to the top
// byte, nothing carried into it)
static inline uint8_t tile_fg(uint32_t w) {
    const uint32_t lo = (((w >> 3) & 0x01010101u) * 0x01020408u) >> 24, hi = (((w >> 7) & 0x01010101u) * 0x01020408u) >> 24;
    return (uint8_t)(lo | hi << 4);
}

static inline int tile_pen(int code, int y, int x) {
    return (int)(s_tile[code][y] >> (x < 4 ? 8 * x : 8 * (x - 4) + 4)) & 0x0f;
}

static int gcd(int a, int b) {
    while (b) {
        const int t = a % b;
        a = b;
        b = t;
    }
    return a;
}

void dcp_init(const uint8_t *tiles, const uint8_t *prom) {
    // the tiles turned: the turned (u, v) is the tile's x = 7 - v, y = u
    for (int code = 0; code < 512; code++)
        for (int v = 0; v < 8; v++) {
            uint32_t w = 0;
            for (int u = 0; u < 8; u++) {
                const int x = 7 - v, y = u;
                const uint8_t b = tiles[code * 32 + y * 4 + (x >> 1)];
                const uint32_t p = (x & 1) ? (b & 0x0f) : (b >> 4);
                w |= p << (u < 4 ? 8 * u : 8 * (u - 4) + 4);
            }
            s_tile[code][v] = w;
        }
    // the colours: dcvideo.c's, to the nearest of the console's
    for (int i = 0; i < 256; i++) dcp_tms[i] = arc_nearest(dcv_colour(prom[i]), 0);
    scalen_map(&s_cols, DCP_W, DCP_TV_W);
    // the lines: the sky two into one, then the rest spread evenly
    scalen_map(&s_rows, DCP_FIELD_H - DCP_SKY, ARC_H - DCP_SKY / 2);
    for (int k = ARC_H - DCP_SKY / 2 - 1; k >= 0; k--) {
        s_rows.pos[k + DCP_SKY / 2] = (uint16_t)(s_rows.pos[k] + DCP_SKY);
        s_rows.pair[k + DCP_SKY / 2] = s_rows.pair[k];
    }
    for (int k = 0; k < DCP_SKY / 2; k++) s_rows.pos[k] = (uint16_t)(2 * k), s_rows.pair[k] = 1;
    s_rows.n = DCP_FIELD_H;
    s_rows.m = ARC_H;
    for (int k = 0; k < DCP_TV_W; k++) {
        s_kof[s_cols.pos[k]] = (uint8_t)k;
        if (s_cols.pair[k]) s_kof[s_cols.pos[k] + 1] = (uint8_t)k;
    }
    for (int k = 0; k < ARC_H; k++) {
        s_lof[s_rows.pos[k]] = (uint8_t)k;
        if (s_rows.pair[k]) s_lof[s_rows.pos[k] + 1] = (uint8_t)k;
    }
    // the steps the scaling repeats in (192 to 192: 1 to 1; 208 to 192: 13
    // to 12), for places past the edges
    const int gc = gcd(DCP_W, DCP_TV_W), nr = DCP_FIELD_H - DCP_SKY, mr = ARC_H - DCP_SKY / 2, gr = gcd(nr, mr);
    s_cper[0] = DCP_W / gc, s_cper[1] = DCP_TV_W / gc;
    s_rper[0] = nr / gr, s_rper[1] = mr / gr;
    // a character's columns and lines kept: the scaling's of 16 from column
    // 0 and from the first line after the sky
    for (int u = 0; u < DCP_CW; u++) dcp_cpick[u] = (uint8_t)s_cols.pos[u];
    for (int v = 0; v < DCP_CH; v++) dcp_rpick[v] = (uint8_t)(s_rows.pos[DCP_SKY / 2 + v] - DCP_SKY);
    // the strips each band of 8 TV lines reads: its source lines, and for
    // two lines made one, the lines either side (scalen_row's)
    for (int b = 0; b < BANDS; b++) {
        int lo = DCP_FIELD_H, hi = 0;
        for (int k = b * 8; k < b * 8 + 8; k++) {
            const int y = s_rows.pos[k];
            const int a = s_rows.pair[k] && y > 0 ? y - 1 : y;
            const int z = s_rows.pair[k] ? (y + 2 < DCP_FIELD_H ? y + 2 : y + 1) : y;
            if (a < lo) lo = a;
            if (z > hi) hi = z;
        }
        s_band_lo[b] = (uint8_t)((lo + DCP_FIELD_Y0) / 8);
        s_band_hi[b] = (uint8_t)((hi + DCP_FIELD_Y0) / 8);
        // (a band reads 18 lines at most, the sky's: 4 strips, so a ring of
        // 4 never loses one a band still needs)
    }
    s_all = true;
}

void dcp_sprites(const uint8_t *sprites) {
    // the sprites stay as they are (the turned (u, v) is the sprite's x =
    // 15 - v, y = u); which have a pen that draws
    s_sprites = sprites;
    for (int code = 0; code < 256; code++) {
        bool used = false, mask = false;
        for (int i = 0; i < 128; i++) {
            const uint8_t b = sprites[code * 128 + i];
            used |= (b & 0x88) != 0;
            mask |= (b & 0xF0) == 0xF0 || (b & 0x0F) == 0x0F;
        }
        s_spr_used[code] = (uint8_t)(used | mask << 1);
    }
    s_all = true;
}

void dcp_room(arc_screen_t *s, dcp_room_t *room) {
    arc_screen_sprites(s, &room->spr);
    memset(room->chr, 0, sizeof room->chr);
    for (int i = 0; i < DCP_NCHAR; i++) room->chr[i].mode = room->chr[i].was_mode = 1;
    s_chr = room->chr;
    s_list = room->list;
    s_all = true;
}

// ---- the HUD --------------------------------------------------------------------------
// The scores, 1ST and 2ND, the lives and SCENE are tiles in the HUD's
// places (hud_place), in the castle's colour (0x11, 0x02, 0x10 and 0x12
// by turns, scene by scene, and 0x0f in the attract mode's game), the
// scores' digits in their own (0x1c, 0x1f). The game has them up while
// 1ST's tiles (or 2ND's) are in their place, whatever their colour. Then
// every HUD place is the HUD's: drawn in the column, and the play field
// shows the castle's wall there, in the castle's colour. Other screens
// (the high scores) use these places for their own text, and that stays in
// the play field. Turned round (the board's flip), the HUD stays where the
// game puts it, in the play field. EXTRA (s_extra_code) is drawn with the
// HUD, whenever it is drawn, and while it's up.
static inline bool hud_place(int col, int row) {
    if (col == 26) return (row >= 7 && row <= 9) || (row >= 22 && row <= 24);
    if (col == 25) return (row >= 5 && row <= 10) || (row >= 20 && row <= 25);
    return col == 1 && row >= 5 && row <= 27;
}
#define WALL 0x08a                      // the castle wall's tile
static bool s_hud_on;                   // this picture's HUD is up (hud_up)
static uint8_t s_castle;                // and its colour

static inline int tile_code(const dcv_state_t *v, int t) { return v->video_ram[t] + ((v->colour_ram[t] & 0x20) << 3); }

// is the HUD up in v: 1ST's three tiles at column 26, rows 7-9, or 2ND's at
// rows 22-24 (not turned round); and the castle's colour, theirs
static bool hud_up(const dcv_state_t *v, uint8_t *castle) {
    static const uint16_t word[2][3] = {{0x08c, 0x098, 0x0a1}, {0x08d, 0x09d, 0x09e}};   // 1ST, 2ND
    static const uint8_t row0[2] = {7, 22};
    if (v->flip) return false;
    for (int k = 0; k < 2; k++) {
        bool there = true;
        for (int i = 0; i < 3; i++) there &= tile_code(v, (row0[k] + i) * 32 + 26) == word[k][i];
        if (there) {
            *castle = v->colour_ram[row0[k] * 32 + 26] & 0x1f;
            return true;
        }
    }
    return false;
}

// where each piece goes in the column on the right: the tilemap's column,
// its first row, how many tiles, and the TV's place (in 8-pixel cells).
// The column is 6 cells, x 200 to 247 (the play field ends at 191, and
// nothing goes in the screen's last 8 columns): the scores at the top, six
// digits each, with 1ST and 2ND over them where the arcade has them (two
// cells in); the lives below, two to a line; and SCENE, then its dots and
// number, at the bottom.
static const struct { uint8_t col, row, n, tx, ty; } s_hud[] = {
    {26, 7, 3, 27, 2},   {25, 5, 6, 25, 3},   // 1ST, and player 1's score
    {26, 22, 3, 27, 5},  {25, 20, 6, 25, 6},  // 2ND, and player 2's
    {1, 5, 4, 26, 17},   {1, 9, 4, 26, 18},   {1, 13, 4, 26, 19},  // the lives, two to a line
    {1, 18, 5, 25, 21},  {1, 23, 5, 25, 22},  // SCENE, then its dots and number
};
// EXTRA, under the scores: the letters the player up has (v->extra, the
// board's DC_EXTRA) bright, the rest dim, in the arcade's own letters (its
// high score table's: pen 15 on nothing). The arcade has them as flags on
// the poles above the castle, which the play field doesn't show.
static const uint16_t s_extra_code[5] = {0x045, 0x058, 0x054, 0x052, 0x041};   // E X T R A
#define EXTRA_TX 25
#define EXTRA_TY 9
#define EXTRA_LIT 15                    // white
#define EXTRA_DIM 4                     // dark blue (the TMS9918 has no dark grey)

#ifdef DCP_TEST
uint8_t dcp_hud_px[ARC_H][ARC_W - DCP_HUD_X];
#endif

static void draw_hud(arc_screen_t *s, const dcv_state_t *v) {
    uint32_t bands = 0;
    for (unsigned h = 0; h < sizeof s_hud / sizeof s_hud[0]; h++)
        for (int i = 0; i < s_hud[h].n; i++) {
            const int col = s_hud[h].col, row = s_hud[h].row + i, t = row * 32 + col;
            const uint8_t colour = v->colour_ram[t] & 0x1f;
            const int code = tile_code(v, t);
            const bool glyph = s_hud_on && code != WALL;
            const unsigned tx = s_hud[h].tx + (unsigned)i, ty = s_hud[h].ty;
            for (int y = 0; y < 8; y++) {
                uint8_t c[8];
                for (int x = 0; x < 8; x++) {
                    const int p = tile_pen(code, y, x) & 7;
                    // the wall's pens behind the letters and lives (4 and 7 of the castle's colour) black
                    c[x] = !glyph || (colour == s_castle && (p == 4 || p == 7)) ? ARC_BLACK : dcp_tms[colour << 3 | p];
                }
                arc_screen_span(s, ty * 256 + tx * 8 + (unsigned)y, c);
#ifdef DCP_TEST
                memcpy(&dcp_hud_px[ty * 8 + (unsigned)y][tx * 8 - DCP_HUD_X], c, 8);
#endif
            }
            bands |= 1u << ty;
        }
    for (int i = 0; i < 5; i++) {
        const uint8_t ink = !s_hud_on ? ARC_BLACK : v->extra & (0x80 >> i) ? EXTRA_LIT : EXTRA_DIM;
        const unsigned tx = EXTRA_TX + (unsigned)i;
        for (int y = 0; y < 8; y++) {
            uint8_t c[8];
            for (int x = 0; x < 8; x++) c[x] = tile_pen(s_extra_code[i], y, x) == 15 ? ink : ARC_BLACK;
            arc_screen_span(s, EXTRA_TY * 256 + tx * 8 + (unsigned)y, c);
#ifdef DCP_TEST
            memcpy(&dcp_hud_px[EXTRA_TY * 8 + y][tx * 8 - DCP_HUD_X], c, 8);
#endif
        }
    }
    bands |= 1u << EXTRA_TY;
    for (unsigned b = 0; b < BANDS; b++)
        if (bands & 1u << b) arc_screen_band(s, b);
}

// ---- the turned picture, a strip at a time ---------------------------------------------
// Strip s's tiles: column 30 - s, rows 4-27. Turned upside down (the
// board's flip, which turns its whole picture round) strip s is column
// s + 1, each tile turned round too.
static DCP_HOT void draw_tiles(const dcv_state_t *v, int strip) {
    const bool flip = v->flip;
    const int col = flip ? strip + 1 : 30 - strip, l0 = LINE(strip * 8);
    for (int row = 4; row < 28; row++) {
        const int t = row * 32 + col;
        uint8_t colour = v->colour_ram[t] & 0x1f;
        int code = v->video_ram[t] + ((v->colour_ram[t] & 0x20) << 3);
        if (s_hud_on && hud_place(col, row)) {  // the HUD goes in the column: the wall in its place
            code = WALL;
            colour = s_castle;
        }
        const uint32_t base = (uint32_t)(colour << 3) * 0x01010101u;
        if (!flip) {
            const int c8 = row - 4;
            for (int y = 0; y < 8; y++) {
                const uint32_t w = s_tile[code][y];
                uint32_t *dst = (uint32_t *)&s_pens[l0 + y][c8 * 8];
                dst[0] = base | (w & 0x07070707u);
                dst[1] = base | ((w >> 4) & 0x07070707u);
                s_fg[l0 + y][c8] = tile_fg(w);
                s_done[l0 + y][c8] = 0;
            }
        } else {
            const int x0 = DCP_W - 8 - (row - 4) * 8;
            for (int y = 0; y < 8; y++) {
                uint8_t fg = 0;
                for (int x = 0; x < 8; x++) {
                    const int p = tile_pen(code, 7 - y, 7 - x);
                    s_pens[l0 + y][x0 + x] = (uint8_t)(colour << 3 | (p & 7));
                    fg |= (uint8_t)((p >> 3) << x);
                }
                s_fg[l0 + y][x0 >> 3] = fg;
                s_done[l0 + y][x0 >> 3] = 0;
            }
        }
    }
}

// an entry's place in the turned picture and its flips, the board's flip applied
static inline void place(const dcv_state_t *v, const uint8_t *e, int *X0, int *Y0, bool *fx, bool *fy) {
    const int sx = ((e[1] + 8) & 0xff) - 8, sy = e[0] - 32;
    *X0 = sy;
    *Y0 = 232 - sx;
    *fx = (e[2] & 0x40) != 0;
    *fy = (e[2] & 0x80) != 0;
    if (v->flip) {                      // the picture turned round
        *X0 = DCP_W - 16 - *X0;
        *Y0 = DCP_H - 16 - *Y0;
        *fx = !*fx;
        *fy = !*fy;
    }
}

// The sprites over strip st, the last entry first: a pixel a sprite has
// drawn (or masked with pen 15) stays, and the tiles' pens 8-15 stay over
// them all (dcvideo.c). A character made sprites is left out, but for its
// pens 15 (its mode, dcpic.h).
static DCP_HOT void draw_sprites(const dcv_state_t *v, int st) {
    const int top = st * 8;
    for (int offs = 0x200 - 4; offs >= 0; offs -= 4) {
        const uint8_t *e = v->sprite_ram + offs;
        const int code = e[3];
        if (!s_spr_used[code]) continue;
        const int mode = s_chr && offs >= DCP_CHAR0 * 4 ? s_chr[offs / 4 - DCP_CHAR0].mode : 1;
        if (!mode) continue;
        int X0, Y0;
        bool fx, fy;
        place(v, e, &X0, &Y0, &fx, &fy);
        if (Y0 > top + 7 || Y0 + 15 < top || X0 <= -16 || X0 >= DCP_W) continue;
        const uint8_t base = (uint8_t)((e[2] & 0x1f) << 3);
        const uint8_t *g = s_sprites + code * 128;
        const int r0 = top > Y0 ? top - Y0 : 0, r1 = top + 7 < Y0 + 15 ? top + 7 - Y0 : 15;
        for (int r = r0; r <= r1; r++) {
            const int L = LINE(Y0 + r);
            // the turned row r: the sprite's column x = 15 - r (flipped: r),
            // a nibble in each of its 16 rows
            const int x = fx ? r : 15 - r, shift = (x & 1) ? 0 : 4;
            const uint8_t *col = g + (x >> 1);
            uint8_t *pen = s_pens[L], *fg = s_fg[L], *done = s_done[L];
            for (int k = 0; k < 16; k++) {
                const int X = X0 + k;
                if ((unsigned)X >= DCP_W) continue;
                const uint8_t p = (uint8_t)((col[(fy ? 15 - k : k) * 8] >> shift) & 0x0f);
                const uint8_t bit = (uint8_t)(1u << (X & 7));
                if (p < 8 || (done[X >> 3] & bit) || (mode == 2 && p != 15)) continue;
                if (p != 15 && !(fg[X >> 3] & bit)) pen[X] = base | (p & 7);
                done[X >> 3] |= bit;
            }
        }
    }
}

static void draw_strip(const dcv_state_t *v, int st) {
    draw_tiles(v, st);                  // (which clears the strip's done bits)
    draw_sprites(v, st);
    s_slot[st % SLOTS] = (int16_t)st;
    dcp_lines_drawn += 8;
}

// the strips a sprite entry covers, and its columns in them
static inline void mark(uint8_t *strips, uint8_t (*xr)[2], int st, int x0, int x1) {
    if (x0 < 0) x0 = 0;
    if (x1 > DCP_W - 1) x1 = DCP_W - 1;
    if (!strips[st]) strips[st] = 1, xr[st][0] = (uint8_t)x0, xr[st][1] = (uint8_t)x1;
    else {
        if (x0 < xr[st][0]) xr[st][0] = (uint8_t)x0;
        if (x1 > xr[st][1]) xr[st][1] = (uint8_t)x1;
    }
}
static inline void mark_sprite(uint8_t *strips, uint8_t (*xr)[2], const uint8_t *e) {
    if (!s_spr_used[e[3]]) return;
    const int sx = ((e[1] + 8) & 0xff) - 8, sy = e[0] - 32;
    const int X0 = sy, Y0 = 232 - sx;
    if (X0 <= -16 || X0 >= DCP_W || Y0 <= -16 || Y0 >= DCP_H) return;
    const int a = Y0 < 0 ? 0 : Y0 >> 3, z = (Y0 + 15 >= DCP_H ? DCP_H - 1 : Y0 + 15) >> 3;
    for (int k = a; k <= z; k++) mark(strips, xr, k, X0, X0 + 15);
}

// ---- the characters ---------------------------------------------------------------------
// A character's 16 x 16 to DCP_CW x DCP_CH: of each pair the field's
// scaling makes one, the first, as scalen's does when neither stands out
// (dcp_init's, from s_cols and s_rows: with all 192 columns and 208 lines
// to 192, 16 x 15, lines 6-7 of each 13 made one). At a place in step with
// the scaling (any column here, and a play field line that's a multiple of
// 13) its pixels land where the bitmap's scaling puts them. (dcp_cpick,
// dcp_rpick: at the top, as dcp_init makes them.)

// the TV column of the picture's column X, and the TV line of the play
// field's line r, as the bitmap's scaling has them (past the edges: its
// steps carried on, those after the sky's above it too)
int dcp_tv_col(int X) {
    int k = 0;
    for (; X < 0; X += s_cper[0]) k -= s_cper[1];
    for (; X >= DCP_W; X -= s_cper[0]) k += s_cper[1];
    return k + s_kof[X];
}
int dcp_tv_line(int r) {
    int k = 0;
    for (; r < 0; r += s_rper[0]) k -= s_rper[1];
    for (; r >= DCP_FIELD_H; r -= s_rper[0]) k += s_rper[1];
    return k + s_lof[r];
}

static inline uint8_t rev8(uint8_t b) {
    static const uint8_t r4[16] = {0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15};
    return (uint8_t)(r4[b & 15] << 4 | r4[b >> 4]);
}

// the tiles' pens 8-15 on the turned picture's line Y, columns 8 X8 to
// 8 X8 + 7 (bit i: column 8 X8 + i), as draw_tiles draws them
static inline uint8_t tiles_fg(const dcv_state_t *v, int X8, int Y) {
    if (!v->flip) {
        const int col = 30 - (Y >> 3), row = 4 + X8, t = row * 32 + col;
        const int code = s_hud_on && hud_place(col, row) ? WALL : tile_code(v, t);
        return tile_fg(s_tile[code][Y & 7]);
    }
    const int col = (Y >> 3) + 1, row = 27 - X8, t = row * 32 + col;
    const int code = v->video_ram[t] + ((v->colour_ram[t] & 0x20) << 3);
    return rev8(tile_fg(s_tile[code][7 - (Y & 7)]));   // (turned round: its pixel 7 - i of its line 7 - y)
}

// a sprite's pens at its turned row r (bit k: column k): those of 8-15,
// and those of 8-14 (p8_14)
static DCP_SMALL uint16_t spr_row(const uint8_t *g, bool fx, bool fy, int r, uint16_t *p8_14) {
    const int x = fx ? r : 15 - r, shift = (x & 1) ? 0 : 4;
    const uint8_t *col = g + (x >> 1);
    uint16_t all = 0, shown = 0;
    for (int k = 0; k < 16; k++) {
        const int p = (col[(fy ? 15 - k : k) * 8] >> shift) & 0x0f;
        if (p < 8) continue;
        all |= (uint16_t)(1u << k);
        if (p != 15) shown |= (uint16_t)(1u << k);
    }
    *p8_14 = shown;
    return all;
}

static inline bool on_field(int X0, int Y0) {
    return X0 > -16 && X0 < DCP_W && Y0 + 15 >= DCP_FIELD_Y0 && Y0 < DCP_FIELD_Y0 + DCP_FIELD_H;
}

// Character i: its place, the pixels of its DCP_CW x DCP_CH the arcade shows (its
// pens 8-14 with no tile's pen 8-15 and no later entry's pen 8-15 in
// front, in the play field) and their pens, its colours (kept while its
// code and colour are the same), and the sprites it would take (c->want).
static DCP_SMALL void char_make(const dcv_state_t *v, int i) {
    dcp_char_t *c = &s_chr[i];
    c->want = 0;
    c->nhw = 0;
    c->hash = 0;
    c->cells[0] = c->cells[1] = c->cells[2] = 0;
    memset(c->m, 0, sizeof c->m);
    memset(c->ov, 0, sizeof c->ov);
    const uint8_t *e = v->sprite_ram + 4 * (DCP_CHAR0 + i);
    if (!s_spr_used[e[3]]) return;
    int X0, Y0;
    bool fx, fy;
    place(v, e, &X0, &Y0, &fx, &fy);
    if (!on_field(X0, Y0)) return;
    c->X0 = (int16_t)X0, c->Y0 = (int16_t)Y0;
    c->code = e[3];
    c->base = (uint8_t)((e[2] & 0x1f) << 3);
    c->flip = (uint8_t)(fx | fy << 1);
    const uint8_t *g = s_sprites + c->code * 128;
    // its colours: the most of its pens 8-14 (its sprite's), and the next;
    // a second sprite only for a second colour of another kind (the
    // unicorns' light red is near enough their red to stay in the bitmap)
    const uint32_t key = 0x10000u | (uint32_t)c->code << 8 | c->base;
    if (c->ckey != key) {
        uint8_t cnt[16] = {0};
        for (int k = 0; k < 256; k++) {
            const int p = (g[k >> 1] >> ((k & 1) ? 0 : 4)) & 15;
            if (p >= 8 && p != 15) cnt[dcp_tms[c->base | (p & 7)]]++;
        }
        uint8_t a = 0, b = 0;
        for (int t = 1; t < 16; t++)
            if (cnt[t] > cnt[a]) a = (uint8_t)t;
        for (int t = 1; t < 16; t++)
            if (t != a && cnt[t] > cnt[b]) b = (uint8_t)t;
        static const uint8_t kind[16] = {0, 1, 2, 2, 3, 3, 4, 3, 4, 4, 5, 5, 2, 4, 6, 7};
        c->col[0] = a;
        c->col[1] = b;
        c->two = b && cnt[b] >= 4 && kind[a] != kind[b];
        c->ckey = key;
    }
    // the later entries over it (in front)
    struct { const uint8_t *g; int16_t dx, Y2; bool fx, fy; } later[DCP_NCHAR];
    int nl = 0;
    for (int j = i + 1; j < DCP_NCHAR; j++) {
        const uint8_t *e2 = v->sprite_ram + 4 * (DCP_CHAR0 + j);
        if (!s_spr_used[e2[3]]) continue;
        int X2, Y2;
        bool fx2, fy2;
        place(v, e2, &X2, &Y2, &fx2, &fy2);
        const int dx = X2 - X0;
        if (dx <= -16 || dx >= 16 || Y2 > Y0 + 15 || Y2 + 15 < Y0) continue;
        later[nl].g = s_sprites + e2[3] * 128;
        later[nl].dx = (int16_t)dx, later[nl].Y2 = (int16_t)Y2, later[nl].fx = fx2, later[nl].fy = fy2;
        nl++;
    }
    // its DCP_CW x DCP_CH on the TV, in the play field
    c->tvx = (int16_t)(DCP_TV_X + dcp_tv_col(X0));
    c->tvy = (int16_t)dcp_tv_line(Y0 - DCP_FIELD_Y0);
    uint16_t cols = (uint16_t)((1u << DCP_CW) - 1);
    if (c->tvx < DCP_TV_X) cols &= (uint16_t)(cols << (DCP_TV_X - c->tvx));
    if (c->tvx + DCP_CW > DCP_TV_X + DCP_TV_W) cols &= (uint16_t)(cols >> (c->tvx + DCP_CW - DCP_TV_X - DCP_TV_W));
    const int b8 = (X0 + 16) / 8 - 2, sh = X0 - 8 * b8;
    bool any = false;
    for (int vv = 0; vv < DCP_CH; vv++) {
        const int r = dcp_rpick[vv], Y = Y0 + r, line = c->tvy + vv;
        if (Y < DCP_FIELD_Y0 || Y >= DCP_FIELD_Y0 + DCP_FIELD_H || line < 0 || line >= ARC_H) continue;
        // what's in front on this line, a bit a column of its 16: the
        // tiles' pens 8-15, the later entries' pens 8-15, and past the edges
        uint32_t f = 0;
        for (int t = 0; t < 3; t++)
            if ((unsigned)(b8 + t) < DCP_W / 8) f |= (uint32_t)tiles_fg(v, b8 + t, Y) << (8 * t);
        uint32_t front = f >> sh;
        if (X0 < 0) front |= (1u << -X0) - 1;
        if (X0 > DCP_W - 16) front |= ~((1u << (DCP_W - X0)) - 1);
        for (int j = 0; j < nl; j++) {
            const int r2 = Y - later[j].Y2;
            if (r2 < 0 || r2 > 15) continue;
            uint16_t unused;
            const uint32_t m2 = spr_row(later[j].g, later[j].fx, later[j].fy, r2, &unused);
            front |= later[j].dx >= 0 ? m2 << later[j].dx : m2 >> -later[j].dx;
        }
        // its turned row r: the sprite's column 15 - r (flipped: r), a nibble in each of its rows
        const int x = fx ? r : 15 - r, shift = (x & 1) ? 0 : 4;
        const uint8_t *col = g + (x >> 1);
        uint16_t m = 0;
        for (int u = 0; u < DCP_CW; u++) {
            const int k = dcp_cpick[u];
            if (!(cols >> u & 1) || (front >> k & 1)) continue;
            const int p = (col[(fy ? 15 - k : k) * 8] >> shift) & 15;
            if (p < 8 || p == 15) continue;
            m |= (uint16_t)(1u << u);
            c->pen[vv][u] = (uint8_t)(c->base | (p & 7));
        }
        c->m[vv] = m;
        any |= m != 0;
    }
    if (any) c->want = c->two ? 2 : 1;
}

// one more of the console's sprites for c, if each of its lines has room
// (4) and there's one left (32)
static DCP_SMALL bool give(dcp_char_t *c, uint8_t *line_n, int *nspr) {
    const int l0 = c->tvy < 0 ? 0 : c->tvy, l1 = c->tvy + 16 > ARC_H ? ARC_H : c->tvy + 16;
    if (*nspr >= ARC_SPR_MAX) return false;
    for (int l = l0; l < l1; l++)
        if (line_n[l] >= 4) return false;
    for (int l = l0; l < l1; l++) line_n[l]++;
    c->nhw++;
    (*nspr)++;
    return true;
}

// What the bitmap shows of a character made sprites (its other colours),
// its hash and the 8-pixel places it's in
static DCP_SMALL void char_bitmap(dcp_char_t *c) {
    uint32_t h = 2166136261u;
    bool any = false;
    const int b0 = c->tvy < 0 ? 0 : c->tvy >> 3;
    c->b0 = (uint8_t)b0;
    for (int vv = 0; vv < DCP_CH; vv++) {
        uint16_t ov = 0;
        for (uint32_t m = c->m[vv]; m; m &= m - 1) {
            const int u = __builtin_ctz(m);
            const uint8_t t = dcp_tms[c->pen[vv][u]];
            if (t == c->col[0] || (c->nhw == 2 && t == c->col[1])) continue;
            ov |= (uint16_t)(1u << u);
            h = (h ^ (uint32_t)(vv << 12 | u << 8 | c->pen[vv][u])) * 16777619u;
            const int line = c->tvy + vv, x = c->tvx - DCP_TV_X + u;
            c->cells[(line >> 3) - b0] |= 1u << (x >> 3);
        }
        c->ov[vv] = ov;
        any |= ov != 0;
    }
    c->hash = any ? ((h ^ (uint32_t)(uint16_t)c->tvx << 16 ^ (uint16_t)c->tvy) * 16777619u) | 1 : 0;
}

// a character's sprite j (0: its colour, 1: its second)
static DCP_SMALL void char_sprite(const dcp_char_t *c, int j, arc_sprite_t *s) {
    s->x = c->tvx;
    s->y = c->tvy;
    s->colour = c->col[j];
    memset(s->rows, 0, sizeof s->rows);
    for (int vv = 0; vv < DCP_CH; vv++)
        for (uint32_t m = c->m[vv] & ~c->ov[vv]; m; m &= m - 1) {
            const int u = __builtin_ctz(m);
            if (dcp_tms[c->pen[vv][u]] == c->col[j]) s->rows[vv] |= (uint16_t)(0x8000u >> u);
        }
}

// The characters for v: who gets the console's sprites (no more than 4 on
// a TV line): one each for Mr. Do first, then those that had them last
// picture, then the rest, each in the board's order; then a second (its
// second colour) for each with two colours, where its lines still have
// room, in the same order (those that had two first). And the mode each
// has in the bitmap's strips.
static DCP_SMALL void chars_make(const dcv_state_t *v) {
    for (int i = 0; i < DCP_NCHAR; i++) char_make(v, i);
    uint8_t line_n[ARC_H];
    memset(line_n, 0, sizeof line_n);
    int nspr = 0;
    bool refused = false;
    for (int second = 0; second < 2; second++) {
        uint32_t tried = 0;
        for (int pass = 0; pass < 3; pass++)
            for (int i = 0; i < DCP_NCHAR; i++) {
                dcp_char_t *c = &s_chr[i];
                if (c->want <= second || c->nhw != second || (tried >> i & 1)) continue;
                if (pass == 0 ? i != DCP_MRDO - DCP_CHAR0 : pass == 1 && c->was_hw <= second) continue;
                tried |= 1u << i;
                if (give(c, line_n, &nspr)) {
                    if (!second) dcp_chars_hw++;
                } else if (second) dcp_second_refused++;
                else {
                    dcp_chars_refused++;
                    refused = true;
                }
                if (!second) dcp_chars_seen++;
            }
    }
    dcp_pics_refused += refused;
    for (int i = 0; i < DCP_NCHAR; i++) {
        dcp_char_t *c = &s_chr[i];
        c->mode = c->nhw ? (s_spr_used[c->code] & 2 ? 2 : 0) : 1;
        if (c->nhw) char_bitmap(c);
    }
}

// the characters' other colours over TV line L's columns k0 to k1 - 1
// (the later entries in front)
static DCP_SMALL void put_chars(int L, int k0, int k1, uint8_t *out) {
    for (int i = 0; i < DCP_NCHAR; i++) {
        const dcp_char_t *c = &s_chr[i];
        const int vv = L - c->tvy, x0 = c->tvx - DCP_TV_X;
        if (!c->nhw || !c->hash || vv < 0 || vv >= DCP_CH || x0 >= k1 || x0 + DCP_CW <= k0) continue;
        for (uint32_t m = c->ov[vv]; m; m &= m - 1) {
            const int u = __builtin_ctz(m), x = x0 + u;
            if (x >= k0 && x < k1) out[x] = c->pen[vv][u];
        }
    }
}

// The strips and places the characters changed: a character's strips where
// it was in the bitmap's strips and where it is (moved, or in or out of
// them), and its other colours' places where they were and where they are
static DCP_SMALL void chars_marks(const dcv_state_t *v, uint8_t *strips, uint8_t (*xr)[2], uint32_t *need) {
    const uint32_t *ns = (const uint32_t *)v->sprite_ram, *os = (const uint32_t *)s_last.sprite_ram;
    for (int i = 0; i < DCP_NCHAR; i++) {
        const dcp_char_t *c = &s_chr[i];
        const int k = DCP_CHAR0 + i;
        if (ns[k] != os[k] || c->mode != c->was_mode) {
            if (c->was_mode) mark_sprite(strips, xr, s_last.sprite_ram + k * 4);
            if (c->mode) mark_sprite(strips, xr, v->sprite_ram + k * 4);
        }
        if (c->hash == c->was_hash) continue;
        for (int t = 0; t < 3; t++) {
            if (c->was_hash && c->was_b0 + t < BANDS) need[c->was_b0 + t] |= c->was_cells[t];
            if (c->hash && c->b0 + t < BANDS) need[c->b0 + t] |= c->cells[t];
        }
    }
}

// the characters' sprites to the screen, the front first (the later
// entries), and what the next picture compares with
static DCP_SMALL void chars_send(arc_screen_t *s) {
    int n = 0;
    for (int i = DCP_NCHAR - 1; i >= 0; i--)
        for (int j = 0; j < s_chr[i].nhw; j++) char_sprite(&s_chr[i], j, &s_list[n++]);
    arc_sprites_set(s, s_list, n);
    for (int i = 0; i < DCP_NCHAR; i++) {
        dcp_char_t *c = &s_chr[i];
        c->was_hw = c->nhw;
        c->was_mode = c->mode;
        c->was_hash = c->hash;
        c->was_b0 = c->b0;
        memcpy(c->was_cells, c->cells, sizeof c->cells);
    }
}

#ifdef DCP_TEST
void (*dcp_band_hook)(int band, int k0, int k1, const uint8_t pens[8][DCP_TV_W]);
const dcp_char_t *dcp_chars(void) { return s_chr; }
#endif

// TV columns k0 to k1 - 1 of band b, made: scaled from the ring (its
// strips drawn), the characters' other colours over them, into s, a line
// at a time
static DCP_HOT __attribute__((noinline)) void make_run(arc_screen_t *s, int b, int k0, int k1) {
    static uint8_t out[DCP_TV_W], line[DCP_W];
#ifdef DCP_TEST
    static uint8_t band[8][DCP_TV_W];
#endif
    // the columns of the picture they read, and either side of those
    // for two lines made one
    int sx0 = s_cols.pos[k0] - 1, sx1 = s_cols.pos[k1 - 1] + 2;
    if (--sx0 < 0) sx0 = 0;
    if (++sx1 > DCP_W - 1) sx1 = DCP_W - 1;
    for (int y = 0; y < 8; y++) {
        // scalen_row's line, from the ring
        // (r: the play field's line; the turned picture's is r + DCP_FIELD_Y0)
        const int k = b * 8 + y, r = s_rows.pos[k], Y = r + DCP_FIELD_Y0;
        const uint8_t *u = s_pens[LINE(Y)];
        if (s_rows.pair[k]) {
            const uint8_t *above = r > 0 ? s_pens[LINE(Y - 1)] : NULL;
            const uint8_t *below = r + 2 < DCP_FIELD_H ? s_pens[LINE(Y + 2)] : NULL;
            const uint8_t *v2 = s_pens[LINE(Y + 1)];
            scalen_pair_row(above ? above + sx0 : NULL, u + sx0, v2 + sx0, below ? below + sx0 : NULL,
                            sx1 - sx0 + 1, line + sx0);
            u = line;
        }
        scalen_line(u, &s_cols, k0, k1, out);
        if (s_chr) put_chars(k, k0, k1, out);
        for (int j = k0 / 8; j < k1 / 8; j++) {
            uint8_t c[8];
            for (int x = 0; x < 8; x++) c[x] = dcp_tms[out[j * 8 + x]];
            arc_screen_span(s, (unsigned)(b * 256 + DCP_TV_X + j * 8 + y), c);
        }
#ifdef DCP_TEST
        memcpy(&band[y][k0], &out[k0], (size_t)(k1 - k0));
#endif
    }
    dcp_cells_made += (uint32_t)(k1 - k0) / 8;
#ifdef DCP_TEST
    if (dcp_band_hook) dcp_band_hook(b, k0, k1, (const uint8_t(*)[DCP_TV_W])band);
#endif
}

DCP_HOT void dcp_picture(arc_screen_t *s, const dcv_state_t *v) {
    uint8_t strips[STRIPS], xr[STRIPS][2];     // the strips changed, and their columns changed
    uint32_t need[BANDS];                       // each band's 8-pixel places to make (bit j: TV x DCP_TV_X + 8 j)
    // the HUD up or down, or in another colour: the play field's walls in its
    // places change too, so all of it is drawn again, as at a new scene
    uint8_t castle = 0;
    const bool hud_on = hud_up(v, &castle), hud_new = hud_on != s_hud_on || (hud_on && castle != s_castle);
    s_hud_on = hud_on;
    s_castle = castle;
    const bool all = s_all || v->flip || s_last.flip || hud_new;  // (the flip turns it all round: drawn whole)
    bool hud = all;
    memset(need, 0, sizeof need);
    if (s_chr) chars_make(v);
    if (all) {
        memset(strips, 1, sizeof strips);
        for (int st = 0; st < STRIPS; st++) xr[st][0] = 0, xr[st][1] = DCP_W - 1;
    } else {
        memset(strips, 0, sizeof strips);
        // the tiles written: their strips (a word of 4 tiles at a time)
        const uint32_t *nv = (const uint32_t *)v->video_ram, *ov = (const uint32_t *)s_last.video_ram;
        const uint32_t *nc = (const uint32_t *)v->colour_ram, *oc = (const uint32_t *)s_last.colour_ram;
        for (int w = 0; w < 0x100; w++)
            if (nv[w] != ov[w] || nc[w] != oc[w])
                for (int k = 0; k < 4; k++) {
                    const int t = w * 4 + k, col = t & 31, row = t >> 5;
                    if (v->video_ram[t] == s_last.video_ram[t] && v->colour_ram[t] == s_last.colour_ram[t]) continue;
                    if (row < 4 || row > 27 || col < 1 || col > 30) continue;
                    mark(strips, xr, 30 - col, (row - 4) * 8, (row - 4) * 8 + 7);
                    if (col == 1 || col == 25 || col == 26) hud = true;
                }
        // the bitmap's sprites that changed: where they were, and where they are
        const uint32_t *ns = (const uint32_t *)v->sprite_ram, *os = (const uint32_t *)s_last.sprite_ram;
        const int n = s_chr ? DCP_CHAR0 : 0x80;
        for (int k = 0; k < n; k++)
            if (ns[k] != os[k]) {
                mark_sprite(strips, xr, v->sprite_ram + k * 4);
                mark_sprite(strips, xr, s_last.sprite_ram + k * 4);
            }
        if (s_chr) chars_marks(v, strips, xr, need);
        if (v->extra != s_last.extra) hud = true;
    }
    // the TV's bands that read a strip that changed, and the places of the
    // characters' colours: their strips drawn (each once a picture), then
    // the spans those columns reach scaled: a column changed changes the
    // two lines made one either side of it, and they the TV's columns
    // either side
    for (int i = 0; i < SLOTS; i++) s_slot[i] = -1;
    for (int b = 0; b < BANDS; b++) {
        int x0 = DCP_W, x1 = -1;
        for (int st = s_band_lo[b]; st <= s_band_hi[b]; st++)
            if (strips[st]) {
                if (xr[st][0] < x0) x0 = xr[st][0];
                if (xr[st][1] > x1) x1 = xr[st][1];
            }
        if (x1 >= 0) {
            const int k0 = s_kof[x0 > 0 ? x0 - 1 : 0] - 1, k1 = s_kof[x1 < DCP_W - 1 ? x1 + 1 : x1] + 1;
            const int j0 = (k0 < 0 ? 0 : k0) / 8, j1 = (k1 > DCP_TV_W - 1 ? DCP_TV_W - 1 : k1) / 8;
            need[b] |= (uint32_t)((2u << j1) - (1u << j0));
        }
        if (!need[b]) continue;
        for (int st = s_band_lo[b]; st <= s_band_hi[b]; st++)
            if (s_slot[st % SLOTS] != st) draw_strip(v, st);
        // each run of places, as a piece
        for (uint32_t m = need[b]; m;) {
            const int j0 = __builtin_ctz(m);
            int j1 = j0;
            while (m >> (j1 + 1) & 1) j1++;
            make_run(s, b, j0 * 8, j1 * 8 + 8);
            m &= ~((2u << j1) - (1u << j0));
        }
        arc_screen_band(s, (unsigned)b);
        dcp_bands_made++;
    }
    if (hud) draw_hud(s, v);
    if (s_chr) chars_send(s);
    arc_screen_done(s);
    s_last = *v;
    s_all = false;
}

// ---- the Mac tests ----------------------------------------------------------------------
#ifdef DCP_TEST
void dcp_portrait_full(const dcv_state_t *v, uint8_t *out, uint8_t *pens) {
    // dcvideo.c's picture, turned
    dcv_draw(v, pens);
    for (int Y = 0; Y < DCP_H; Y++)
        for (int X = 0; X < DCP_W; X++) out[Y * DCP_W + X] = pens[X * DCV_W + 247 - Y];
}

void dcp_scaled_full(const uint8_t *turned, uint8_t *out) {
    scalen(turned + DCP_FIELD_Y0 * DCP_W, DCP_W, DCP_W, DCP_FIELD_H, &s_cols, &s_rows, 0, ARC_H, out, DCP_TV_W);
}
#endif

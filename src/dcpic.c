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
#include "dcpic.h"

#include <string.h>

#include "scalen/scalen.h"

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define DCP_HOT __attribute__((section(".time_critical.dcp")))
#else
#define DCP_HOT
#endif

#define STRIPS (DCP_H / 8)              // 8-line strips of the turned picture
#define BANDS (ARC_H / 8)
#define SLOTS 4                         // the ring: strip s in slot s % SLOTS

uint8_t dcp_tms[256];
uint32_t dcp_lines_drawn, dcp_bands_made;

// the tiles turned, a line of 8 pens in a word: pens 0-3 in the low
// nibbles of its bytes, 4-7 in the high ones
static uint32_t s_tile[512][8];
static const uint8_t *s_sprites;        // the sprites' ROM, read turned as they're drawn
static bool s_spr_used[256];            // the sprite has a pen of 8 or more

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
    dcv_palette(prom);
    for (int i = 0; i < 256; i++) dcp_tms[i] = arc_nearest(dcv_rgb[i], 0);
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
        bool used = false;
        for (int i = 0; i < 128; i++) used |= (sprites[code * 128 + i] & 0x88) != 0;
        s_spr_used[code] = used;
    }
    s_all = true;
}

// ---- the HUD --------------------------------------------------------------------------
// The tiles of the scores, 1ST and 2ND, the lives and SCENE, while the game
// shows them (their colours; other screens use these places for their own
// text, and those stay in the play field).
static inline bool hud_cell(int col, int row, uint8_t colour) {
    if (col == 26) return ((row >= 7 && row <= 9) || (row >= 22 && row <= 24)) && colour == 0x11;
    if (col == 25)
        return ((row >= 5 && row <= 10) || (row >= 20 && row <= 25)) && (colour == 0x11 || colour == 0x1c || colour == 0x1f);
    if (col == 1) return row >= 5 && row <= 27 && colour == 0x11;
    return false;
}
#define WALL 0x08a                      // the castle wall's tile, colour 0x11

// where each piece goes in the margins: the tilemap's column, its first
// row, how many tiles, and the TV's place (in 8-pixel cells). The margins
// are 6 cells: both scores go on the left, six digits each from x 0 to 47
// (on the right, the last digit would be at the TV's edge).
static const struct { uint8_t col, row, n, tx, ty; } s_hud[] = {
    {26, 7, 3, 3, 2},    {25, 5, 6, 0, 3},    // 1ST, and player 1's score
    {26, 22, 3, 3, 5},   {25, 20, 6, 0, 6},   // 2ND, and player 2's
    {1, 5, 4, 2, 20},    {1, 9, 4, 2, 21},    {1, 13, 4, 2, 22},   // the lives, two to a line
    {1, 18, 5, 26, 21},  {1, 23, 5, 26, 22},  // SCENE, then its dots and number
};

static void draw_hud(arc_screen_t *s, const dcv_state_t *v) {
    uint32_t bands = 0;
    for (unsigned h = 0; h < sizeof s_hud / sizeof s_hud[0]; h++)
        for (int i = 0; i < s_hud[h].n; i++) {
            const int col = s_hud[h].col, row = s_hud[h].row + i, t = row * 32 + col;
            const uint8_t colour = v->colour_ram[t] & 0x1f;
            const int code = v->video_ram[t] + ((v->colour_ram[t] & 0x20) << 3);
            const bool glyph = !v->flip && hud_cell(col, row, colour) && !(code == WALL && colour == 0x11);
            const unsigned tx = s_hud[h].tx + (unsigned)i, ty = s_hud[h].ty;
            for (int y = 0; y < 8; y++) {
                uint8_t c[8];
                for (int x = 0; x < 8; x++) {
                    const int p = tile_pen(code, y, x) & 7;
                    // the wall's pens behind the letters and lives (4 and 7 of colour 0x11) black
                    c[x] = !glyph || (colour == 0x11 && (p == 4 || p == 7)) ? ARC_BLACK : dcp_tms[colour << 3 | p];
                }
                arc_screen_span(s, ty * 256 + tx * 8 + (unsigned)y, c);
            }
            bands |= 1u << ty;
        }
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
        if (!flip && hud_cell(col, row, colour)) {  // the HUD goes in the margins: wall in its place
            code = WALL;
            colour = 0x11;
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

// The sprites over strip st, the last entry first: a pixel a sprite has
// drawn (or masked with pen 15) stays, and the tiles' pens 8-15 stay over
// them all (dcvideo.c).
static DCP_HOT void draw_sprites(const dcv_state_t *v, int st) {
    const int top = st * 8;
    for (int offs = 0x200 - 4; offs >= 0; offs -= 4) {
        const uint8_t *e = v->sprite_ram + offs;
        const int code = e[3];
        if (!s_spr_used[code]) continue;
        const int sx = ((e[1] + 8) & 0xff) - 8, sy = e[0] - 32;
        int X0 = sy, Y0 = 232 - sx;
        bool fx = (e[2] & 0x40) != 0, fy = (e[2] & 0x80) != 0;
        if (v->flip) {                  // the picture turned round
            X0 = DCP_W - 16 - X0;
            Y0 = DCP_H - 16 - Y0;
            fx = !fx;
            fy = !fy;
        }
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
                if (p < 8 || (done[X >> 3] & bit)) continue;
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

#ifdef DCP_TEST
void (*dcp_band_hook)(int band, int k0, int k1, const uint8_t pens[8][DCP_TV_W]);
#endif

DCP_HOT void dcp_picture(arc_screen_t *s, const dcv_state_t *v) {
    uint8_t strips[STRIPS], xr[STRIPS][2];     // the strips changed, and their columns changed
    bool hud = s_all;
    if (s_all || v->flip || s_last.flip) {     // (the flip turns it all round: drawn whole)
        memset(strips, 1, sizeof strips);
        for (int st = 0; st < STRIPS; st++) xr[st][0] = 0, xr[st][1] = DCP_W - 1;
        hud = true;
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
        // the sprites that changed: where they were, and where they are
        const uint32_t *ns = (const uint32_t *)v->sprite_ram, *os = (const uint32_t *)s_last.sprite_ram;
        for (int k = 0; k < 0x80; k++)
            if (ns[k] != os[k]) {
                mark_sprite(strips, xr, v->sprite_ram + k * 4);
                mark_sprite(strips, xr, s_last.sprite_ram + k * 4);
            }
    }
    // the TV's bands that read a strip that changed: their strips drawn
    // (each once a picture), then the spans those columns reach scaled:
    // a column changed changes the two lines made one either side of it,
    // and they the TV's columns either side
    for (int i = 0; i < SLOTS; i++) s_slot[i] = -1;
    for (int b = 0; b < BANDS; b++) {
        int x0 = DCP_W, x1 = -1;
        for (int st = s_band_lo[b]; st <= s_band_hi[b]; st++)
            if (strips[st]) {
                if (xr[st][0] < x0) x0 = xr[st][0];
                if (xr[st][1] > x1) x1 = xr[st][1];
            }
        if (x1 < 0) continue;
        for (int st = s_band_lo[b]; st <= s_band_hi[b]; st++)
            if (s_slot[st % SLOTS] != st) draw_strip(v, st);
        int k0 = s_kof[x0 > 0 ? x0 - 1 : 0] - 1, k1 = s_kof[x1 < DCP_W - 1 ? x1 + 1 : x1] + 1;
        const int j0 = (k0 < 0 ? 0 : k0) / 8, j1 = (k1 > DCP_TV_W - 1 ? DCP_TV_W - 1 : k1) / 8;
        k0 = j0 * 8, k1 = j1 * 8 + 8;   // (the TV columns k0 to k1 - 1)
        // the columns of the picture they read, and either side of those
        // for two lines made one
        int sx0 = s_cols.pos[k0] - 1, sx1 = s_cols.pos[k1 - 1] + 2;
        if (--sx0 < 0) sx0 = 0;
        if (++sx1 > DCP_W - 1) sx1 = DCP_W - 1;
        static uint8_t band[8][DCP_TV_W], line[DCP_W];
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
            scalen_line(u, &s_cols, k0, k1, band[y]);
            for (int j = j0; j <= j1; j++) {
                uint8_t c[8];
                for (int x = 0; x < 8; x++) c[x] = dcp_tms[band[y][j * 8 + x]];
                arc_screen_span(s, (unsigned)(b * 256 + DCP_TV_X + j * 8 + y), c);
            }
        }
#ifdef DCP_TEST
        if (dcp_band_hook) dcp_band_hook(b, k0, k1, (const uint8_t(*)[DCP_TV_W])band);
#endif
        arc_screen_band(s, (unsigned)b);
        dcp_bands_made++;
    }
    if (hud) draw_hud(s, v);
    arc_screen_done(s);
    s_last = *v;
    s_all = false;
}

// ---- the Mac tests ----------------------------------------------------------------------
#ifdef DCP_TEST
void dcp_hud_walled(const dcv_state_t *v, dcv_state_t *out) {
    *out = *v;
    if (v->flip) return;
    for (int t = 0; t < 0x400; t++)
        if (hud_cell(t & 31, t >> 5, v->colour_ram[t] & 0x1f) && (t >> 5) >= 4 && (t >> 5) <= 27) {
            out->video_ram[t] = WALL & 0xff;
            out->colour_ram[t] = (uint8_t)((v->colour_ram[t] & 0xc0) | 0x11 | ((WALL >> 8) << 5));
        }
}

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

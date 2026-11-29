// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// dcvideo.c -- see dcvideo.h. From MAME 0.288's docastle.cpp (Brad Oliver
// and others): get_tile_info, the palette, draw_sprites and screen_update,
// with drawgfx's prio_transmask (src/emu/drawgfx.cpp, Nicola Salmoria and
// Aaron Giles). MAME's license (BSD-3-Clause) applies: see THIRD-PARTY.md.
//
// The tilemap is 32 x 32 tiles of 8 x 8, scrolled up 32 lines (screen y 0
// is tile row 4). Pens 0-7 of a tile are its background, 8-15 its
// foreground, drawn again over the sprites. A sprite's pens 0-7 are
// clear, 8-14 drawn, and 15 a mask that is never drawn. The sprites go
// from the last entry to the first, and a pixel drawn or masked stays:
// drawgfx's priority mask always has bit 31 (prio_transmask), so the
// first sprite at a pixel wins. Pen p of colour c is the PROM's entry
// c * 8 + (p & 7).
#include "dcvideo.h"

#include <string.h>

uint32_t dcv_rgb[256];
static const uint8_t *s_tiles, *s_sprites;

void dcv_init(const uint8_t *tiles, const uint8_t *sprites, const uint8_t *prom) {
    s_tiles = tiles;
    s_sprites = sprites;
    dcv_palette(prom);
}

uint32_t dcv_colour(uint8_t p) {
    const int r = 0x23 * ((p >> 5) & 1) + 0x4b * ((p >> 6) & 1) + 0x91 * ((p >> 7) & 1);
    const int g = 0x23 * ((p >> 2) & 1) + 0x4b * ((p >> 3) & 1) + 0x91 * ((p >> 4) & 1);
    const int b = 0x52 * (p & 1) + 0xad * ((p >> 1) & 1);
    return (uint32_t)(r << 16 | g << 8 | b);
}

void dcv_palette(const uint8_t *prom) {
    for (int i = 0; i < 256; i++) dcv_rgb[i] = dcv_colour(prom[i]);
}

// the tile layer's pen at screen (x, y), 0-15, and its colour's base
static inline uint8_t tile_pen(const dcv_state_t *v, int x, int y, uint8_t *base) {
    int tx, ty;
    if (v->flip) {
        tx = 255 - x;
        ty = 223 - y;
    } else {
        tx = x;
        ty = y + 32;
    }
    const int i = (ty >> 3) * 32 + (tx >> 3);
    const uint8_t c = v->colour_ram[i];
    const int code = v->video_ram[i] + ((c & 0x20) << 3);
    *base = (uint8_t)((c & 0x1f) << 3);
    const uint8_t b = s_tiles[code * 32 + (ty & 7) * 4 + ((tx & 7) >> 1)];
    return (tx & 1) ? (b & 0x0f) : (b >> 4);
}

void dcv_draw(const dcv_state_t *v, uint8_t *pens) {
    static uint8_t prio[DCV_W * DCV_H], fg[DCV_W * DCV_H];
    // the tiles, opaque; their foreground pens kept for the last pass
    for (int y = 0; y < DCV_H; y++)
        for (int x = DCV_X0; x < DCV_X0 + DCV_VIS_W; x++) {
            uint8_t base;
            const uint8_t p = tile_pen(v, x, y, &base);
            pens[y * DCV_W + x] = (uint8_t)(base | (p & 7));
            fg[y * DCV_W + x] = p >= 8;
        }
    memset(prio, 1, sizeof prio);
    // the sprites, the last entry first
    for (int offs = 0x200 - 4; offs >= 0; offs -= 4) {
        const uint8_t *s = v->sprite_ram + offs;
        const int code = s[3], colour = s[2] & 0x1f;
        int sx = ((s[1] + 8) & 0xff) - 8, sy = s[0] - 32;
        bool flipx = (s[2] & 0x40) != 0, flipy = (s[2] & 0x80) != 0;
        if (v->flip) {
            sx = 240 - sx;
            sy = 176 - sy;
            flipx = !flipx;
            flipy = !flipy;
        }
        const uint8_t *g = s_sprites + code * 128;
        const uint8_t base = (uint8_t)(colour << 3);
        for (int r = 0; r < 16; r++) {
            const int y = sy + r;
            if (y < 0 || y >= DCV_H) continue;
            const uint8_t *row = g + (flipy ? 15 - r : r) * 8;
            for (int c = 0; c < 16; c++) {
                const int x = sx + c;
                if (x < DCV_X0 || x >= DCV_X0 + DCV_VIS_W) continue;
                const int k = flipx ? 15 - c : c;
                const uint8_t b = row[k >> 1];
                const uint8_t p = (k & 1) ? (b & 0x0f) : (b >> 4);
                if (p < 8) continue;
                const int at = y * DCV_W + x;
                if (p < 15 && prio[at] != 31) pens[at] = (uint8_t)(base | (p & 7));
                prio[at] = 31;
            }
        }
    }
    // the tiles' foreground pens over the sprites
    for (int y = 0; y < DCV_H; y++)
        for (int x = DCV_X0; x < DCV_X0 + DCV_VIS_W; x++)
            if (fg[y * DCV_W + x]) {
                uint8_t base;
                const uint8_t p = tile_pen(v, x, y, &base);
                pens[y * DCV_W + x] = (uint8_t)(base | (p & 7));
            }
}

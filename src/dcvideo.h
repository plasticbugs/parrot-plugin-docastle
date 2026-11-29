// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// dcvideo.h -- Mr. Do's Castle's picture as MAME 0.288's docastle driver
// draws it (screen_update, draw_sprites, the palette): the tile layer, the
// sprites with their mask pen, and the tiles' foreground pens over them.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DCV_W 256                       // the bitmap: MAME shows x 8..247
#define DCV_H 192
#define DCV_X0 8
#define DCV_VIS_W 240

// what the picture is made from, kept at a VBLANK
typedef struct {
    _Alignas(4) uint8_t video_ram[0x400];   // (words: dcpic.c compares them a word at a time)
    uint8_t colour_ram[0x400], sprite_ram[0x200];
    bool flip;
    uint8_t extra;                      // the EXTRA letters the player up has (main RAM $811A; dcpic.c's HUD)
} dcv_state_t;

// the graphics ROMs as they are: tiles 16 KB (512 of 8x8, 4 bits a pixel),
// sprites 32 KB (256 of 16x16), the palette PROM (its first 256 bytes)
void dcv_init(const uint8_t *tiles, const uint8_t *sprites, const uint8_t *prom);
// only the palette (dcv_rgb), from the PROM
void dcv_palette(const uint8_t *prom);
// a pen's colour: 0xRRGGBB, for pen p (0-255: the PROM's index)
extern uint32_t dcv_rgb[256];
// a PROM byte's colour, 0xRRGGBB (dcv_palette's, without its table)
uint32_t dcv_colour(uint8_t p);
// the whole picture: DCV_W x DCV_H pens (the PROM's index), MAME's bitmap
void dcv_draw(const dcv_state_t *v, uint8_t *pens);

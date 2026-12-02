// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// dcgame.c -- see dcgame.h.
#include "dcgame.h"

#include <string.h>

#include "dcboard.h"
#include "dcpic.h"
#include "dcsound.h"
#include "dcvideo.h"

// The sound's distance behind the board, in its cycles: the samples are
// made for the list's time, and the board has run a little past it, so
// every write in that time is in.
#define LEAD 256
// The sound: MAME's mix is quiet (-34 dBFS in play), and an ordinary
// ColecoVision cartridge is about -22 (porting.md, "How loud"). At 14
// times MAME's mix, tools/loudness.sh measures -24.3 dBFS in play, and the
// DAC's knee rounds off 5% of the samples (1.4 dB off the rms).
#ifndef DC_GAIN
#define DC_GAIN 14.0f
#endif

arc_run_t dcg_run;
arc_heal_t dcg_heal;
uint32_t dcg_coins;
uint8_t dcg_dsw1 = DC_DSW1_DEFAULT, dcg_dsw2 = DC_DSW2_DEFAULT;
static dcv_state_t s_keep[2];          // the picture's state at the VBLANKs (arcrun.h's slots)
static arc_coin_t s_coin;
static uint8_t s_dir, s_held;          // the 4-way stick: the way that counts, and the ways held

void dc_on_vblank(void) {
    dcv_state_t *v = &s_keep[arc_run_vblank(&dcg_run, dc_time())];
    memcpy(v->video_ram, dc.video_ram, sizeof v->video_ram);
    memcpy(v->colour_ram, dc.colour_ram, sizeof v->colour_ram);
    memcpy(v->sprite_ram, dc.sprite_ram, sizeof v->sprite_ram);
    v->flip = dc.flip;
    v->extra = dc.main_ram[DC_EXTRA - 0x8000];
}

void dc_on_sn(int chip, uint8_t data, uint64_t tick) { dcs_write(chip, data, tick); }

void dcg_start(const dc_rom_t *rom) {
    dcp_sprites(rom->sprites);          // (dcp_init has had the tiles: dc_roms_load)
    dcg_restart(rom);
}

void dcg_restart(const dc_rom_t *rom) {
    arc_heal_init(&dcg_heal);
    dcs_init();
    dcs_gain = DC_GAIN;
    dc_in = (dc_inputs_t){0xff, 0xff, 0xff, dcg_dsw1, dcg_dsw2};
    dc_power_on(rom->main, rom->sub);
    arc_run_start(&dcg_run, dc_time(), ARC_CYCLES_Q16(DC_HZ), LEAD, 4);
    dcs_start(dc_time());
    s_dir = s_held = 0;
    s_coin = (arc_coin_t){0};
    dcg_coins = 0;
}

// The board's stick has four ways, as MAME's PORT_4WAY reads one: of the
// ways held, the one pressed last (JOYS: right 1, up 2, left 4, down 8).
static uint8_t four_way(const dcg_keys_t *k) {
    const uint8_t held = (uint8_t)((k->right ? 1 : 0) | (k->up ? 2 : 0) | (k->left ? 4 : 0) | (k->down ? 8 : 0));
    const uint8_t fresh = held & ~s_held;
    if (fresh) s_dir = fresh & (uint8_t)-fresh;         // (two at once: the lowest)
    else if (!(held & s_dir)) s_dir = held & (uint8_t)-held;
    s_held = held;
    return s_dir;
}

const int16_t *dcg_list(arc_screen_t *s, const dcg_keys_t *k) {
    static bool was;
    const bool coin = arc_coin(&s_coin, k->coin);
    if (coin && !was) dcg_coins++;
    was = coin;
    // the inputs, active low (MAME's JOYS, BUTTONS and SYSTEM): player 1's
    // stick and button (the game reads them for player 2 too, upright)
    dc_in.joys = (uint8_t)~four_way(k);
    dc_in.buttons = (uint8_t)~((k->fire ? 0x01 : 0) | (k->start1 ? 0x08 : 0) | (k->start2 ? 0x80 : 0));
    dc_in.system = (uint8_t)~(coin ? 0x20 : 0);
    dc_run_to(arc_run_next(&dcg_run), DC_HZ);
    const int slot = arc_run_picture(&dcg_run, arc_heal_busy(&dcg_heal, s));
    if (slot >= 0) dcp_picture(s, &s_keep[slot]);
    static int16_t pcm[ARC_PCM_N];
    dcs_samples(pcm, ARC_PCM_N, 0);
    return pcm;
}

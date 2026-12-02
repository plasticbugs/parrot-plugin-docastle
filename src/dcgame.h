// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// dcgame.h -- the game a list at a time: the keys to the board's inputs,
// the board run for the list's time (lib/arcade's arcrun.h), the picture
// from its last VBLANK (dcpic.h), and the list's samples (dcsound.h). The
// plugin (main.c) and the bench (test/bench.c) both run it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "arcade/arcrun.h"
#include "arcade/arcscreen.h"
#include "dcroms.h"

// what the players hold this list (either controller, or a USB pad)
typedef struct {
    bool up, down, left, right;
    bool fire;
    bool coin;                          // keypad * or #, a pad's minus
    bool start1, start2;                // keypad 1 or a pad's plus, keypad 2
} dcg_keys_t;

// the board's DIP switches, as MAME's ports read them, for dcg_start and
// dcg_restart (MAME's defaults until the plugin sets them: dcboard.h)
extern uint8_t dcg_dsw1, dcg_dsw2;
// the ROMs loaded (and the tiles turned: dc_roms_load, dcp_init): the
// sprites, the sound, the board at power on
void dcg_start(const dc_rom_t *rom);
// the board at power on again, with dcg_dsw1 and dcg_dsw2 (the settings
// page's change): the sound and the lists' count too, the tiles and the
// sprites as dcg_start left them
void dcg_restart(const dc_rom_t *rom);
// one list: returns its ARC_PCM_N samples; the picture, if one is made,
// goes into s
const int16_t *dcg_list(arc_screen_t *s, const dcg_keys_t *k);

extern arc_heal_t dcg_heal;              // the lists put right what the console misread (main.c)
extern arc_run_t dcg_run;               // pictures made, lists that made none
extern uint32_t dcg_coins;              // coins put in

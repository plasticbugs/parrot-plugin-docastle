// docastle_dips.h -- made by tools/mkdips.py from MAME 0.288's docastle (Mr. Do's Castle (set 1)); don't edit.
// Its ports: 0 DSW1, 1 DSW2.
// Command: tools/mkdips.py docastle --title 'MR. DO'\''S CASTLE' -o src/docastle_dips.h
#pragma once
#include "dips/dips.h"

static const dips_switch_t docastle_dips_sw[] = {
    {"DIFFICULTY", 0, 0x03, 0, 4},   // DSW1 Difficulty
    {"EXTRA", 0, 0x10, 4, 2},   // DSW1 Difficulty of EXTRA
    {"LIVES", 0, 0xc0, 6, 4},   // DSW1 Lives
    {"DIAMOND", 0, 0x08, 10, 2},   // DSW1 Bonus Credit for Diamond
    {"COIN A", 1, 0xf0, 12, 11},   // DSW2 Coin A
};

static const dips_option_t docastle_dips_opt[] = {
    {0x03, DIPS_ALWAYS, 0, 0, "EASY"},
    {0x02, DIPS_ALWAYS, 0, 0, "MEDIUM"},
    {0x01, DIPS_ALWAYS, 0, 0, "HARD"},
    {0x00, DIPS_ALWAYS, 0, 0, "HARDEST"},
    {0x10, DIPS_ALWAYS, 0, 0, "EASY"},
    {0x00, DIPS_ALWAYS, 0, 0, "DIFFICULT"},
    {0x00, DIPS_ALWAYS, 0, 0, "2"},
    {0xc0, DIPS_ALWAYS, 0, 0, "3"},
    {0x80, DIPS_ALWAYS, 0, 0, "4"},
    {0x40, DIPS_ALWAYS, 0, 0, "5"},
    {0x00, DIPS_ALWAYS, 0, 0, "NO"},
    {0x08, DIPS_ALWAYS, 0, 0, "YES"},
    {0x60, DIPS_ALWAYS, 0, 0, "4 COINS/1 CREDIT"},
    {0x80, DIPS_ALWAYS, 0, 0, "3 COINS/1 CREDIT"},
    {0xa0, DIPS_ALWAYS, 0, 0, "2 COINS/1 CREDIT"},
    {0x70, DIPS_ALWAYS, 0, 0, "3 COINS/2 CREDITS"},
    {0xf0, DIPS_ALWAYS, 0, 0, "1 COIN/1 CREDIT"},
    {0x90, DIPS_ALWAYS, 0, 0, "2 COINS/3 CREDITS"},
    {0xe0, DIPS_ALWAYS, 0, 0, "1 COIN/2 CREDITS"},
    {0xd0, DIPS_ALWAYS, 0, 0, "1 COIN/3 CREDITS"},
    {0xc0, DIPS_ALWAYS, 0, 0, "1 COIN/4 CREDITS"},
    {0xb0, DIPS_ALWAYS, 0, 0, "1 COIN/5 CREDITS"},
    {0x00, DIPS_ALWAYS, 0, 0, "FREE PLAY"},
};

static const dips_game_t docastle_dips = {
    "MR. DO'S CASTLE", "docastle", 2, 5, 0,
    {0xdf, 0xff},
    {0xdb, 0xf0},
    docastle_dips_sw, docastle_dips_opt,
};

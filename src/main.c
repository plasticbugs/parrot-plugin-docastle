// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// Mr. Do's Castle: Universal's 1983 arcade game, played from the user's
// own MAME ROM set (docastle.zip: NEEDS /ARCADE/docastle.zip, wherever the
// menu found it, or under an older menu /ARCADE, then /DOCASTLE and
// /DOCASTLE.ZIP).
//
// The board (dcboard.c) is MAME 0.288's docastle driver: two Z80s at
// 4 MHz with the latch between them, the CRTC's interrupts, and four
// SN76489As. Each list runs it for the list's time (dcgame.c), makes the
// picture from its last VBLANK (dcpic.c: the portrait screen scaled into
// the middle of the TV, the scores and lives at the sides) and plays its
// sound as samples (dcsound.c, lib/arcade's DAC).
//
//   note "DOCASTLE 60/s 0 late 9.1ms"     pictures a second, lists the
//                                          console ran again, the longest
//                                          list's work in the last second
//   note "DOCASTLE: 2 of 11 ROMs missing"
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"

#include "arcade/arcdac.h"
#include "arcade/arcroms.h"
#include "arcade/arcrun.h"
#include "arcade/arcscreen.h"
#include "cvdiag.h"
#include "cvframes.h"
#include "cvinput.h"
#include "cvsd.h"
#include "cvusb.h"
#include "dcgame.h"
#include "dcpic.h"
#include "dcroms.h"
#include "font8.h"                      // the menu's 8x8 font, ASCII 32-95
#include "gbkernel.h"
#include "handoff.h"

static dc_rom_t rom;
static arc_screen_t screen;
static arc_dac_t dac;
static arc_late_t late;
// A list's commands come to about 60,000 of the console's cycles
// (arclist.h's ARC_PCM_LIST_T, and ARC_LIST_LIMIT for a plain one), and a
// byte of one costs 23 or more, so it's under 3 KB (CVF_LIST_MAX is 16).
static uint8_t list[4096];
// the card's file system, which only the ROMs' loading needs, then the
// room the characters take as the console's sprites (dcpic.h)
static union {
    fs_t fs;
    dcp_room_t pic;
} room;

// ---- the console ---------------------------------------------------------------------
static void serve(void) {
    cvf_task(time_us_32());
    cvusb_task();
}

static void send(size_t n) {
    while (!cvf_publish(list, n)) serve();
    arc_late_published(&late);
    serve();
}

// ---- a message, when the game can't start --------------------------------------------
static void text(uint8_t *px, int col, int row, const char *s, uint8_t colour) {
    for (; *s; s++, col++)
        for (int r = 0; r < 8; r++) {
            const int c = *s >= 32 && *s < 96 ? *s : '?';
            for (int i = 0; i < 8; i++)
                px[(row * 8 + r) * ARC_W + col * 8 + i] = (font8[c - 32][r] >> (7 - i) & 1) ? colour : ARC_BLACK;
        }
}

// l1, l2: what's wrong; h1, h2: what to do
static void __attribute__((noreturn)) stop(const char *l1, const char *l2, const char *h1, const char *h2,
                                           const char *note) {
    uint8_t *px = (uint8_t *)&rom;      // (the ROMs' room: the game never started)
    _Static_assert(sizeof rom >= ARC_W * ARC_H, "the message's canvas");
    memset(px, ARC_BLACK, ARC_W * ARC_H);
    arc_screen_init(&screen);
    // no sprites, and the attributes' end sent again (the game may have had some)
    arc_screen_sprites(&screen, &room.pic.spr);
    room.pic.spr.sat_again[0] = 1;
    room.pic.spr.pending = true;
    text(px, 2, 2, "MR. DO'S CASTLE", 11);
    text(px, 2, 5, l1, 15);
    text(px, 2, 6, l2, 15);
    text(px, 2, 9, h1, 14);
    text(px, 2, 10, h2, 14);
    text(px, 2, 21, "RESET: BACK TO THE MENU", 14);
    arc_screen_canvas(&screen, px);
    cvf_note(note);
    uint8_t psg[10];
    const int np = arc_dac_silence(&dac, psg);
    for (;;) send(arc_screen_plain_list(&screen, list, psg, np));
}

// ---- the ROMs --------------------------------------------------------------------------
// each pass from the set the menu found and the rest of its folder, or
// under an older menu /ARCADE, then /DOCASTLE and /DOCASTLE.ZIP (ctx: the
// bool that says the set was the menu's)
static uint32_t load(void *ctx, const arc_rom_t *roms, int n, uint8_t *buf, uint32_t max) {
    return arc_roms_need(&room.fs, 0, CVPLUGIN_NEED0, "/DOCASTLE", "/DOCASTLE.ZIP", roms, n, buf, max, serve,
                         (bool *)ctx);
}
static void tiles(void *ctx, const uint8_t *t, const uint8_t *prom) {
    (void)ctx;
    dcp_init(t, prom);
}

static void load_roms(void) {
    if (!cvsd_card_in() || !cvsd_init() || fs_mount(&room.fs, cvsd_read) != FS_OK)
        stop("NO CARD", "", "PUT MAME'S DOCASTLE.ZIP", "IN /ARCADE ON THE CARD", "DOCASTLE: no card");
    // in passes through the ROMs' own room, the last through the screen's
    // copies (arc_screen_init after)
    arc_rom_t roms[DC_NROMS];
    bool menu = false;
    const uint32_t found = dc_roms_load(&rom, (uint8_t *)&screen, sizeof screen, load, tiles, &menu, roms);
    if (found != ARC_ROMS_ALL(DC_NROMS)) {
        const char *first;
        const int missing = arc_roms_missing(roms, DC_NROMS, found, &first);
        static char line[40], note[48];
        snprintf(line, sizeof line, "%d OF %d MISSING: %s", missing, DC_NROMS, first);
        for (char *c = line; *c; c++)
            if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32);
        snprintf(note, sizeof note, "DOCASTLE: %d of %d ROMs missing", missing, DC_NROMS);
        if (menu) {                     // the set the menu gave: it asks for another next time
            cvsd_need_bad(0);
            stop("THAT ISN'T THE DOCASTLE SET", line, "PICK IT AGAIN NEXT TIME", "", note);
        }
        stop("THE ROMS AREN'T ON THE CARD", line, "PUT MAME'S DOCASTLE.ZIP", "IN /ARCADE ON THE CARD", note);
    }
    arc_screen_init(&screen);
    dcp_room(&screen, &room.pic);
}

// ---- the players ------------------------------------------------------------------------
// Either controller, or USB pad 1: the stick or d-pad moves, either fire
// button (any face button) is the hammer, keypad * or # (a pad's minus) a
// coin, keypad 1 (a pad's plus) starts one player and keypad 2 two. The
// players take turns on the same controls, as on the upright cabinet.
static void read_keys(dcg_keys_t *k) {
    uint8_t joy, fire, lines, joy2, fire2, lines2;
    cvf_input(&joy, &fire, &lines);                     // low = pressed: up 1, right 2, down 4, left 8
    cvf_input2(&joy2, &fire2, &lines2);
    const int key = cvin_decode_key(lines), key2 = cvin_decode_key(lines2);
    uint32_t dirs = 0, buttons = 0;
    gamepad_t p;
    if (cvusb_pad(0, &p)) {
        dirs = cvusb_pad_dirs(&p);
        buttons = p.buttons;
    }
    const uint8_t held = (uint8_t)(~joy | ~joy2);
    k->up = (held & 1) || (dirs & GP_UP);
    k->right = (held & 2) || (dirs & GP_RIGHT);
    k->down = (held & 4) || (dirs & GP_DOWN);
    k->left = (held & 8) || (dirs & GP_LEFT);
    k->fire = (fire & 3) != 3 || (fire2 & 3) != 3 || (buttons & (GP_SOUTH | GP_EAST | GP_WEST | GP_NORTH));
    k->coin = key == CVIN_STAR || key == CVIN_HASH || key2 == CVIN_STAR || key2 == CVIN_HASH || (buttons & GP_MINUS);
    k->start1 = key == 1 || key2 == 1 || (buttons & GP_PLUS);
    k->start2 = key == 2 || key2 == 2;
}

int main(void) {
    static const cvf_config_t cfg = {gbkernel_bin, GBKERNEL_BIN_LEN, handoff_bin, HANDOFF_BIN_LEN};
    cvf_start(&cfg);
    cvd_start();
    cvf_note("DOCASTLE");
    cvusb_start();
    arc_dac_init(&dac);
    load_roms();
    dcg_start(&rom);

    uint32_t pics = 0, t_note = time_us_32(), worst = 0;
    arc_late_start(&late, cvf_frames(), cvf_waiting());
    for (;;) {
        dcg_keys_t k;
        read_keys(&k);
        const uint32_t t0 = time_us_32();
        const int16_t *pcm = dcg_list(&screen, &k);
        // a byte the console misread is put right (lib/arcade's arc_heal_t):
        // 32 table places sent again, and a register and names in each list
        arc_heal_tables(&dcg_heal, &screen, 32);
        const size_t n = arc_heal_list(&dcg_heal, &screen, list, arc_screen_pcm_list(&screen, list, arc_dac_samples(&dac, pcm, ARC_PCM_N)));
        if (n > sizeof list) stop("A LIST WAS TOO LONG", "", "", "", "DOCASTLE: list too long");
        const uint32_t work = time_us_32() - t0;
        if (work > worst) worst = work;
        send(n);
        if (time_us_32() - t_note >= 1000000) {
            static char note[48];
            // (the menu shows 32 characters of it. GCC sees that huge numbers would cut it
            // short: they don't come here)
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif
            snprintf(note, sizeof note, "DOCASTLE %lu/s %lu late %lu.%lums", (unsigned long)(dcg_run.pictures - pics),
                     (unsigned long)arc_late(&late, cvf_frames(), cvf_waiting()), (unsigned long)(worst / 1000),
                     (unsigned long)(worst % 1000 / 100));
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
            cvf_note(note);
            pics = dcg_run.pictures;
            worst = 0;
            t_note += 1000000;
        }
    }
}

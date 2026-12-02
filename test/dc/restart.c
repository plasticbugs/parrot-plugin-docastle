// restart.c -- dc_power_on() again is the board at power on: the settings
// page (keypad 3) starts the board again with its DIP switches changed
// (dcgame.c's dcg_restart), and a restart must leave nothing of the run
// before it. Not for the cart.
//
//   restart docastle.zip fresh|again OUT
//
// "fresh" powers the board on with DSW1 5e (medium, 5 lives) and plays a
// coin, a start and a walk about with the hammer; "again" powers it on
// with MAME's df ff, plays a game for a while, then powers it on again
// with 5e ff and plays the same. Each writes a line a 60th of a second
// (the board's RAM's hash, both CPUs' registers, the time, the sound
// chips' writes' hash) to OUT: the two files must be the same.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arcade/arcroms.h"
#include "dcboard.h"
#include "dcroms.h"

static dc_rom_t rom;

static uint32_t fnv(uint32_t h, const void *v, size_t n) {
    const uint8_t *p = v;
    while (n--) h = (h ^ *p++) * 16777619u;
    return h;
}

// the board's calls: the SN76489As' writes, hashed a 60th at a time
static uint32_t snd = 2166136261u;
void dc_on_vblank(void) {}
void dc_on_sn(int chip, uint8_t data, uint64_t tick) {
    snd = fnv(snd, &chip, sizeof chip);
    snd = fnv(snd, &data, 1);
    snd = fnv(snd, &tick, sizeof tick);
}

// a coin at 100, a start at 200, then the stick round the four ways, the
// hammer now and then (active low: JOYS right 1, up 2, left 4, down 8;
// BUTTONS 0x01 the hammer, 0x08 start 1; SYSTEM 0x20 coin 1)
static void inputs(int n) {
    uint8_t joys = 0, buttons = 0, system = 0;
    if (n >= 100 && n < 106) system |= 0x20;
    if (n >= 200 && n < 206) buttons |= 0x08;
    if (n >= 300) {
        joys = (uint8_t)(1u << ((n / 90) & 3));
        if (n % 70 < 5) buttons |= 0x01;
    }
    dc_in.joys = (uint8_t)~joys;
    dc_in.buttons = (uint8_t)~buttons;
    dc_in.system = (uint8_t)~system;
}

static void play(FILE *out, int n0, int frames) {
    for (int n = 1; n <= frames; n++) {
        inputs(n);
        snd = 2166136261u;
        dc_run_to((uint64_t)n0 + (uint64_t)n, 60);
        uint32_t h = fnv(2166136261u, &dc, sizeof dc);
        for (int c = 0; c < 2; c++) {
            uint16_t r[8];
            dc_regs(c, r);
            h = fnv(h, r, sizeof r);
        }
        if (out)
            fprintf(out, "%d %08x %08x %llu %u\n", n, h, snd, (unsigned long long)dc_time(), dc_frames);
    }
}

int main(int argc, char **argv) {
    if (argc != 4 || (strcmp(argv[2], "fresh") && strcmp(argv[2], "again"))) {
        fprintf(stderr, "usage: restart docastle.zip fresh|again OUT\n");
        return 2;
    }
    FILE *z = fopen(argv[1], "rb");
    if (!z) { perror(argv[1]); return 2; }
    static uint8_t zip[0x40000];
    const uint32_t zn = (uint32_t)fread(zip, 1, sizeof zip, z);
    fclose(z);
    arc_rom_t roms[DC_NROMS];
    static uint8_t tiles[0x4000], buf[0x10000];
    dc_rom_list(&rom, tiles, roms);
    if (arc_roms_take_mem(zip, zn, roms, DC_NROMS, 0, buf, sizeof buf) != ARC_ROMS_ALL(DC_NROMS)) {
        fprintf(stderr, "restart: ROMs missing from %s\n", argv[1]);
        return 2;
    }
    FILE *out = fopen(argv[3], "w");
    if (!out) { perror(argv[3]); return 2; }
    inputs(0);
    if (!strcmp(argv[2], "fresh")) {
        dc_in.dsw1 = 0x5e;
        dc_in.dsw2 = 0xff;
        dc_power_on(rom.main, rom.sub);
    } else {
        dc_in.dsw1 = DC_DSW1_DEFAULT;
        dc_in.dsw2 = DC_DSW2_DEFAULT;
        dc_power_on(rom.main, rom.sub);
        play(NULL, 0, 3000);                // a game, under way
        dc_in.dsw1 = 0x5e;
        dc_in.dsw2 = 0xff;
        inputs(0);
        dc_power_on(rom.main, rom.sub);     // (the plugin's page_back: dcg_restart)
    }
    play(out, 0, 3600);
    fclose(out);
    printf("restart %s: 3600 60ths, the board at %llu cycles\n", argv[2], (unsigned long long)dc_time());
    return 0;
}

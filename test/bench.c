// test/bench.c -- the plugin's lists on tools/armcount's model of the
// cart's M33: the board, the picture, the samples, the DAC and the list,
// as main.c runs them, with a made-up player (a coin, start, then the
// stick held one way for a while at a time and the hammer now and then).
// The ROMs come from the user's zip (--load bench_data=docastle.zip).
//
//   tools/armcount/build.sh /tmp/dc.elf test/bench.c src/dcgame.c src/dcroms.c \
//       lib/arcade/arclist.c lib/arcade/arcdac.c lib/arcade/arcscreen.c \
//       lib/arcade/arcroms.c lib/scalen/scalen.c sdk/firmware/revc/sdk/swzip.c \
//       src/dcvideo.c --hot src/dcboard.c src/dcsound.c src/dcpic.c \
//       -- -Isrc -Isrc/dcz80 -Ilib -DZ80_NO_TRACE -DZ80_COMPACT=1 -DCVF_CTRL2
//   ~/armcount-venv/bin/python3 tools/armcount/armcount.py /tmp/dc.elf \
//       --load bench_data=docastle.zip --lists 600 --from 300 --mhz 150,200
//
// (one command each, on several lines here). The same file builds for the
// computer with tools/armcount/host.sh (the same files and flags, and
// BENCH_DATA=docastle.zip to run it), to see the lists' own numbers; with
// -DDC_COUNT it counts the board's slices, the sound's edges and the
// picture's bands too.
#include <stdint.h>
#include <string.h>

#include "arcade/arcdac.h"
#include "arcade/arcroms.h"
#include "arcade/arcscreen.h"
#include "benchclock.h"
#include "dcgame.h"
#include "dcpic.h"
#include "dcroms.h"

uint8_t bench_data[36 * 1024];          // the user's docastle.zip (35,597 bytes)

static dc_rom_t rom;
static arc_screen_t screen;
static arc_dac_t dac;
static uint8_t list[4096];              // (main.c's)
static uint32_t lists, seed = 1;
static dcg_keys_t keys;
static int hold;

static uint32_t rnd(void) {
    seed = seed * 1103515245u + 12345u;
    return seed >> 16;
}

// the made-up player: a coin at list 90, start at 180, then a way held for
// 20-120 lists at a time, the hammer for 4 lists now and then
static void player(void) {
    lists++;
    keys.coin = lists >= 90 && lists < 96;
    keys.start1 = lists >= 180 && lists < 186;
    if (lists < 300) return;
    if (--hold <= 0) {
        hold = 20 + (int)(rnd() % 100);
        const int way = (int)(rnd() % 5);
        keys.up = way == 0, keys.right = way == 1, keys.down = way == 2, keys.left = way == 3;
    }
    keys.fire = (lists % 37) < 4 && (rnd() & 1);
}

static size_t longest;                  // the longest list's bytes

static void bench_list(void) {
    player();
    const int16_t *pcm = dcg_list(&screen, &keys);
    arc_heal_tables(&dcg_heal, &screen, 32);
    const size_t n = arc_heal_list(&dcg_heal, &screen, list, arc_screen_pcm_list(&screen, list, arc_dac_samples(&dac, pcm, ARC_PCM_N)));
    if (n > longest) longest = n;
}

#ifdef BENCH_HOST
#include <stdio.h>
#include <stdlib.h>
void bench_mark(void) {
    static uint32_t limit, t0;
    if (!limit) {
        const char *n = getenv("BENCH_LISTS");
        limit = n && atoi(n) > 0 ? (uint32_t)atoi(n) : 600;
        t0 = bench_us();
    }
    if (lists >= limit) {
#ifdef DC_COUNT
        extern uint32_t dc_count_runs, dc_count_cycles;
        printf("%.1f runs a list, %.1f cycles a run\n", (double)dc_count_runs / lists,
               (double)dc_count_cycles / (dc_count_runs ? dc_count_runs : 1));
        extern uint32_t dc_count_cb[16];
        for (int i = 0; i < 14; i++) printf(" cb%d %.1f", i, (double)dc_count_cb[i] / lists);
        printf("  (a list)\n");
        extern uint32_t dcs_count[8];
        printf("sound: tone edges %.1f (silent %.1f), noise %.1f (silent %.1f), channel runs %.1f a list\n",
               (double)dcs_count[0] / lists, (double)dcs_count[1] / lists, (double)dcs_count[2] / lists,
               (double)dcs_count[3] / lists, (double)dcs_count[4] / lists);
        printf("picture: %.1f bands made, %.1f lines drawn a picture\n", (double)dcp_bands_made / dcg_run.pictures,
               (double)dcp_lines_drawn / dcg_run.pictures);
#endif
        printf("%u lists in %u ms on this computer, %u pictures, %u coins, the longest list %u bytes\n",
               (unsigned)lists, (unsigned)((bench_us() - t0) / 1000), (unsigned)dcg_run.pictures, (unsigned)dcg_coins,
               (unsigned)longest);
        exit(0);
    }
}
#else
void __attribute__((noinline)) bench_mark(void) { __asm volatile("" ::: "memory"); }
#endif

static uint32_t load(void *ctx, const arc_rom_t *r, int n, uint8_t *buf, uint32_t max) {
    (void)ctx;
    return arc_roms_take_mem(bench_data, arc_zip_size(bench_data, sizeof bench_data), r, n, 0, buf, max);
}
static void tiles(void *ctx, const uint8_t *t, const uint8_t *prom) {
    (void)ctx;
    dcp_init(t, prom);
}

int main(void) {
#ifdef BENCH_HOST
    // (host.sh has no --load: the zip from BENCH_DATA)
    const char *path = getenv("BENCH_DATA");
    FILE *f = path ? fopen(path, "rb") : NULL;
    if (!f || !fread(bench_data, 1, sizeof bench_data, f)) {
        fprintf(stderr, "bench: BENCH_DATA=docastle.zip\n");
        return 2;
    }
    fclose(f);
#endif
    // as main.c: the ROMs in passes through their own room and the screen's
    arc_rom_t roms[DC_NROMS];
    const uint32_t found = dc_roms_load(&rom, (uint8_t *)&screen, sizeof screen, load, tiles, NULL, roms);
#ifdef BENCH_HOST
    printf("ROMs found %x\n", (unsigned)found);
#endif
    if (found != ARC_ROMS_ALL(DC_NROMS)) {
        for (;;) {                      // (no ROMs: nothing to count)
            lists++;
            bench_mark();
        }
    }
    arc_screen_init(&screen);
    arc_dac_init(&dac);
    dcg_start(&rom);
    for (;;) {
        bench_list();
        bench_mark();
    }
}

#ifndef BENCH_HOST
extern uint32_t __stack_top;
void __attribute__((naked, noreturn)) _start(void) {
    __asm volatile("ldr sp, =__stack_top\n bl main\n b .");
}
void *_sbrk(int n) { (void)n; return (void *)-1; }
#endif

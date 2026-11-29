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
static dcp_room_t room;                 // (main.c's, where its file system was)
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

#ifdef BENCH_HOST
// On the computer, each list is also run on a model of the console's VDP
// (a run's bytes, a register), which must then hold what the screen thinks
// it holds: its tables where it thinks they're right, the names, the
// sprites' attributes, the patterns they show, and the registers. (The
// model starts as test/host's console: all 0 but $1B00, $D0. The names
// from list 300 on: a run of them the heal replaced in the first lists
// waits for the heal's own turn round them.)
#include <stdio.h>
static uint8_t m_vram[0x4000] = {[0x1B00] = 0xD0}, m_reg[8] = {0x02, 0xE0, 0x06, 0xFF, 0x03, 0x36, 0x07, 0x01};
static uint32_t m_bad, m_checked;
static void m_fail(const char *what, unsigned a, unsigned got, unsigned want) {
    if (m_bad++ < 12) printf("bench: list %u: %s at $%04x: $%02x, the screen thinks $%02x\n", (unsigned)lists, what, a, got, want);
}
static void m_run(const uint8_t *s, size_t n) {
    size_t i = 0;
    bool blank = true;
    for (;;) {
        if (i >= n) { m_fail("a list without its end", 0, 0, 0); return; }
        const uint8_t op = s[i];
        if (op == 1 && i + 4 <= n && s[i + 3] && (s[i + 2] & 0x40) && i + 4 + s[i + 3] <= n) {
            const unsigned a = (unsigned)(s[i + 1] | s[i + 2] << 8) & 0x3FFF;
            for (unsigned k = 0; k < s[i + 3]; k++) m_vram[(a + k) & 0x3FFF] = s[i + 4 + k];
            i += 4u + s[i + 3];
        } else if (op == 2 && s[i + 1] && i + 2 + s[i + 1] <= n) i += 2u + s[i + 1];
        else if (op == 3 && blank && i + 3 <= n && (s[i + 2] & 0x80)) {
            m_reg[s[i + 2] & 7] = s[i + 1];
            i += 3;
        } else if (op == 0 && blank) {
            blank = false;
            i++;
        } else if (op == 0) {
            if (i + 1 != n) m_fail("bytes after a list's end", 0, 0, 0);
            return;
        } else {
            m_fail("a malformed list", (unsigned)i, op, 0);
            return;
        }
    }
}
static void m_check(const arc_screen_t *s) {
    m_checked++;
    for (unsigned a = 0; a < ARC_BYTES; a++) {
        if (s->vram_pat[a] == s->want_pat[a] && m_vram[ARC_PATTERNS + a] != s->want_pat[a])
            m_fail("a pattern byte", ARC_PATTERNS + a, m_vram[ARC_PATTERNS + a], s->want_pat[a]);
        if (s->vram_col[a] == s->want_col[a] && m_vram[ARC_COLOURS + a] != s->want_col[a])
            m_fail("a colour byte", ARC_COLOURS + a, m_vram[ARC_COLOURS + a], s->want_col[a]);
    }
    if (s->names_done && lists >= 300)
        for (unsigned a = 0; a < 768; a++)
            if (m_vram[ARC_NAMES + a] != (uint8_t)a) m_fail("a name", ARC_NAMES + a, m_vram[ARC_NAMES + a], a & 255);
    const arc_sprites_t *p = s->spr;
    if (!p) return;
    for (unsigned a = 0; a < 4 * ARC_SPR_MAX; a++)
        if (m_vram[ARC_SAT + a] != p->vram_sat[a]) m_fail("an attribute", ARC_SAT + a, m_vram[ARC_SAT + a], p->vram_sat[a]);
    for (int k = 0; k < ARC_SPR_MAX && m_vram[ARC_SAT + 4 * k] != 0xD0; k++) {
        const unsigned slot = (m_vram[ARC_SAT + 4 * k + 2] >> 2) & (ARC_SPR_SLOTS - 1);
        for (unsigned j = 0; j < 32; j++)
            if (m_vram[ARC_SPATTERNS + 32 * slot + j] != p->want_pat[slot][j]) {
                m_fail("a pattern a sprite shows", ARC_SPATTERNS + 32 * slot + j, m_vram[ARC_SPATTERNS + 32 * slot + j],
                       p->want_pat[slot][j]);
                break;
            }
    }
    if (p->r1 && m_reg[1] != 0xE2) m_fail("register 1", 1, m_reg[1], 0xE2);
}
#endif

static void bench_list(void) {
    player();
    const int16_t *pcm = dcg_list(&screen, &keys);
    arc_heal_tables(&dcg_heal, &screen, 32);
    const size_t n = arc_heal_list(&dcg_heal, &screen, list, arc_screen_pcm_list(&screen, list, arc_dac_samples(&dac, pcm, ARC_PCM_N)));
    if (n > longest) longest = n;
#ifdef BENCH_HOST
    m_run(list, n);
    m_check(&screen);
#endif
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
        printf("picture: %.1f bands made, %.1f lines drawn, %.1f places made a picture\n",
               (double)dcp_bands_made / dcg_run.pictures, (double)dcp_lines_drawn / dcg_run.pictures,
               (double)dcp_cells_made / dcg_run.pictures);
        printf("bytes a picture: %.1f patterns, %.1f colours, %.1f sent again, %.1f sprites\n",
               (double)screen.stats.pat_bytes / dcg_run.pictures, (double)screen.stats.col_bytes / dcg_run.pictures,
               (double)screen.stats.refreshed / dcg_run.pictures,
               screen.spr ? (double)screen.spr->bytes / dcg_run.pictures : 0.0);
        printf("characters: %u seen, %u sprites, %u in the bitmap (%u pictures), %u without their second\n",
               (unsigned)dcp_chars_seen, (unsigned)dcp_chars_hw, (unsigned)dcp_chars_refused, (unsigned)dcp_pics_refused,
               (unsigned)dcp_second_refused);
#endif
        printf("the VDP's model: %u lists checked, %u wrong\n", (unsigned)m_checked, (unsigned)m_bad);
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
    dcp_room(&screen, &room);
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

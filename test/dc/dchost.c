// test/dc/dchost.c -- the board model on the Mac, writing what MAME's
// tools/mame-compare/dump.lua writes for test/dc/docastle.desc: a record a
// VBLANK, pictures, the write log, traces, and the sound's samples.
//
//   dchost -zip docastle.zip -frames 3600 -dump out/model.dump -pix out/model.pix
//          -pixevery 60 -taps out/model.taps -script game.script
//          -trace out/trace -from F -to T          (trace-maincpu.txt, trace-subcpu.txt)
//          -s16 out/cart.s16                        (the cart's samples, ARC_PCM rate)
//          -png out/frame                           (frame_N.png of the model's picture)
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../tools/mame-compare/mame_compare.h"
#include "arcade/arcscreen.h"
#include "dcboard.h"
#include "dcpic.h"
#include "dcroms.h"
#include "dcsound.h"
#include "dcvideo.h"

static dc_rom_t rom;
static FILE *f_dump, *f_pix, *f_taps, *f_tr[2], *f_s16;
static uint32_t pixevery = 60, trace_from = 0xffffffff, trace_to = 0;
static uint8_t pens[DCV_W * DCV_H];
static uint32_t rgb[DCV_VIS_W * DCV_H];
static dcv_state_t last;                // the state at the VBLANK before
static dcv_state_t hist[4];             // (experiments: the states at the last VBLANKs)
static int spr_back = 1;
static int have_last;
static int pix_now;
static uint32_t max_frames;                     // pictures of this VBLANK's state, not the one before
// the cart's picture (dcpic.c), made at every VBLANK from that VBLANK's state
static FILE *f_tv;
static int tv_check;
static uint32_t tv_bad, tv_made;
static arc_screen_t tv_screen;
static void keep(dcv_state_t *v);
// the play field as the bands dcp_picture made leave it, a band at a time
static uint8_t tv_pens[ARC_H][DCP_TV_W];
static void tv_band(int band, int k0, int k1, const uint8_t pens[8][DCP_TV_W]) {
    for (int y = 0; y < 8; y++) memcpy(&tv_pens[band * 8 + y][k0], &pens[y][k0], (size_t)(k1 - k0));
}
static void tv_picture(uint32_t n) {
    static dcv_state_t v, w;
    static uint8_t full[DCP_H * DCP_W], want[ARC_H][DCP_TV_W], px[ARC_W * ARC_H];
    static uint32_t rgb[ARC_W * ARC_H];
    keep(&v);
    dcp_picture(&tv_screen, &v);
    tv_made++;
    if (tv_check) {
        // dcvideo.c's picture of the same state, the HUD walled, turned and
        // scaled whole: the bands made so far must come to it
        dcp_hud_walled(&v, &w);
        static uint8_t native[DCV_W * DCV_H];
        dcp_portrait_full(&w, full, native);
        dcp_scaled_full(full, &want[0][0]);
        if (memcmp(want, tv_pens, sizeof want)) {
            if (tv_bad++ < 8) {
                int cnt = 0, fx = -1, fy = -1;
                for (int i = 0; i < ARC_H * DCP_TV_W; i++)
                    if ((&want[0][0])[i] != (&tv_pens[0][0])[i]) {
                        if (!cnt) { fx = i % DCP_TV_W; fy = i / DCP_TV_W; }
                        cnt++;
                    }
                fprintf(stderr, "dchost: frame %u: the TV's play field differs: %d pixels, first %d,%d\n", (unsigned)n,
                        cnt, fx, fy);
            }
        }
    }
    if (f_tv && pixevery && n % pixevery == 0) {
        arc_screen_wanted(&tv_screen, px);
        for (int i = 0; i < ARC_W * ARC_H; i++) rgb[i] = arc_tms_rgb[px[i]];
        mc_pix(f_tv, n, ARC_W, ARC_H, rgb);
    }
}

static void inputs_after(uint32_t n);
static const char *tap_names[3] = {"sn", "mlatch", "slatch"};
void dc_on_tap(int tap, uint16_t addr, uint8_t data) {
    if (!f_taps || dc_frames >= max_frames) return;
    uint32_t s;
    const int64_t a = dc_now_as(&s);
    mc_tap(f_taps, tap_names[tap], dc_frames, addr, data, s, a);
}

void dc_on_sn(int chip, uint8_t data, uint64_t tick) { dcs_write(chip, data, tick); }

static void picture(const dcv_state_t *v, uint32_t n) {
    dcv_draw(v, pens);
    for (int y = 0; y < DCV_H; y++)
        for (int x = 0; x < DCV_VIS_W; x++) rgb[y * DCV_VIS_W + x] = dcv_rgb[pens[y * DCV_W + DCV_X0 + x]];
    mc_pix(f_pix, n, DCV_VIS_W, DCV_H, rgb);
}

static void keep(dcv_state_t *v);
static void keep(dcv_state_t *v) {
    memcpy(v->video_ram, dc.video_ram, sizeof v->video_ram);
    memcpy(v->colour_ram, dc.colour_ram, sizeof v->colour_ram);
    memcpy(v->sprite_ram, dc.sprite_ram, sizeof v->sprite_ram);
    v->flip = dc.flip;
}

void dc_on_vblank(void) {
    const uint32_t n = dc_frames;
    if (n > max_frames) return;
    for (int c = 0; c < 2; c++)
        if (f_tr[c] && n >= trace_from && n <= trace_to) fprintf(f_tr[c], "-- frame %u\n", (unsigned)n);
    if (f_pix && pixevery && n % pixevery == 0) {
        if (pix_now) {
            dcv_state_t v;
            keep(&v);
            picture(&v, n);
        } else if (have_last) {
            dcv_state_t v = last;
            memcpy(v.sprite_ram, hist[(n - spr_back) & 3].sprite_ram, sizeof v.sprite_ram);
            picture(&v, n);
        }
    }
    if (f_tv || tv_check) tv_picture(n);
    keep(&last);
    keep(&hist[n & 3]);
    have_last = 1;
    if (f_dump) {
    mc_begin(f_dump, "DCFR", n);
    mc_bytes(f_dump, dc.main_ram, sizeof dc.main_ram);
    mc_bytes(f_dump, dc.sprite_ram, sizeof dc.sprite_ram);
    mc_bytes(f_dump, dc.video_ram, sizeof dc.video_ram);
    mc_bytes(f_dump, dc.colour_ram, sizeof dc.colour_ram);
    mc_bytes(f_dump, dc.sub_ram, sizeof dc.sub_ram);
    for (int c = 0; c < 2; c++) {
        uint16_t r[8];
        dc_regs(c, r);
        for (int i = 0; i < 8; i++) mc_u16(f_dump, r[i]);
    }
    }
    inputs_after(n);
}

static mc_script_t s_script;
static int s_ev;
static unsigned held_coins, held_p1, held_buttons;
static void inputs_after(uint32_t n) {
    for (; s_ev < s_script.n && s_script.ev[s_ev].frame <= n; s_ev++) {
        const mc_event_t *e = &s_script.ev[s_ev];
        if (!strcmp(e->name, "coins")) held_coins = mc_apply(held_coins, 0x30, e->value);
        else if (!strcmp(e->name, "p1")) held_p1 = mc_apply(held_p1, 0x0f, e->value);
        else if (!strcmp(e->name, "buttons")) held_buttons = mc_apply(held_buttons, 0x8b, e->value);
    }
    dc_in.system = (uint8_t)(0xff & ~held_coins);
    dc_in.joys = (uint8_t)(0xff & ~held_p1);
    dc_in.buttons = (uint8_t)(0xff & ~held_buttons);
}

static void trace(int cpu) {
    if (!f_tr[cpu] || dc_frames < trace_from || dc_frames > trace_to) return;
    uint16_t r[8];
    dc_regs(cpu, r);
    static int with_time = -1;
    if (with_time < 0) with_time = getenv("DCHOST_TRACE_TIME") != NULL;
    if (with_time) {                    // (the machine time too: DCHOST_TRACE_TIME=1)
        uint32_t sec;
        const int64_t as = dc_now_as(&sec);
        fprintf(f_tr[cpu], "%u.%06lld ", (unsigned)sec, (long long)(as / 1000000000000LL));
    }
    fprintf(f_tr[cpu], "SP=%04X AF=%04X BC=%04X DE=%04X HL=%04X IX=%04X IY=%04X %04X:\n", r[1], r[2], r[3], r[4], r[5],
            r[6], r[7], r[0]);
}
static void trace_main(void) { trace(0); }
static void trace_sub(void) { trace(1); }

static uint8_t *read_file(const char *path, uint32_t *size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = malloc((size_t)n);
    if (!p || fread(p, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(p); return NULL; }
    fclose(f);
    *size = (uint32_t)n;
    return p;
}

int main(int argc, char **argv) {
    const char *zip = NULL, *script = NULL, *trace_dir = NULL;
    uint32_t frames = 600, rate = 0;
    int shift = 0;
    for (int i = 1; i + 1 < argc; i += 2) {
        const char *k = argv[i], *v = argv[i + 1];
        if (!strcmp(k, "-zip")) zip = v;
        else if (!strcmp(k, "-frames")) frames = (uint32_t)atoi(v);
        else if (!strcmp(k, "-dump")) f_dump = fopen(v, "wb");
        else if (!strcmp(k, "-pix")) { f_pix = fopen(v, "wb"); mc_pix_rot(v, 270, 0, 0); }
        else if (!strcmp(k, "-pixevery")) pixevery = (uint32_t)atoi(v);
        else if (!strcmp(k, "-pixnow")) pix_now = atoi(v);
        else if (!strcmp(k, "-sprback")) spr_back = atoi(v);
        else if (!strcmp(k, "-taps")) f_taps = fopen(v, "w");
        else if (!strcmp(k, "-script")) script = v;
        else if (!strcmp(k, "-trace")) trace_dir = v;
        else if (!strcmp(k, "-from")) trace_from = (uint32_t)atoi(v);
        else if (!strcmp(k, "-to")) trace_to = (uint32_t)atoi(v);
        else if (!strcmp(k, "-s16")) f_s16 = fopen(v, "wb");
        else if (!strcmp(k, "-rate")) rate = (uint32_t)atoi(v);
        else if (!strcmp(k, "-shift")) shift = atoi(v);
        else if (!strcmp(k, "-tv")) { f_tv = fopen(v, "wb"); mc_pix_rot(v, 0, 0, 0); }
        else if (!strcmp(k, "-tvcheck")) tv_check = atoi(v);
        else { fprintf(stderr, "dchost: %s?\n", k); return 2; }
    }
    if (!zip) { fprintf(stderr, "dchost: -zip docastle.zip\n"); return 2; }
    uint32_t zsize;
    uint8_t *z = read_file(zip, &zsize);
    if (!z) { perror(zip); return 1; }
    arc_rom_t roms[DC_NROMS];
    static uint8_t tiles[0x4000];
    dc_rom_list(&rom, tiles, roms);
    static uint8_t buf[0x10000];
    const uint32_t found = arc_roms_take_mem(z, zsize, roms, DC_NROMS, 0, buf, sizeof buf);
    if (found != ARC_ROMS_ALL(DC_NROMS)) {
        const char *first;
        fprintf(stderr, "dchost: %d ROMs missing, first %s\n", arc_roms_missing(roms, DC_NROMS, found, &first), first);
        return 1;
    }
    if (mc_script_load(script, &s_script) != 0) { perror(script); return 1; }
    if (trace_dir) {
        char p[512];
        snprintf(p, sizeof p, "%s/trace-maincpu.txt", trace_dir);
        f_tr[0] = fopen(p, "w");
        snprintf(p, sizeof p, "%s/trace-subcpu.txt", trace_dir);
        f_tr[1] = fopen(p, "w");
        dc_trace[0] = trace_main;
        dc_trace[1] = trace_sub;
    }

    max_frames = frames;
    dcv_init(tiles, rom.sprites, rom.prom);
    if (f_tv || tv_check) {
        arc_screen_init(&tv_screen);
        dcp_init(tiles, rom.prom);
        dcp_sprites(rom.sprites);
        dcp_band_hook = tv_band;
    }
    dcs_init();
    if (rate) dcs_rate(rate);
    dcs_shift(shift);
    dc_power_on(rom.main, rom.sub);
    uint64_t list = 0;
    for (uint32_t n = 1; n <= frames; n++) {
        while (dc_frames < n) {
            // a list at a time, as the cart runs it: the board, then the list's samples
            list++;
            const uint64_t to = list * (uint64_t)DC_HZ * ARC_PCM_PERIOD_T / ARC_CONSOLE_HZ;
            dc_run_to(to, DC_HZ);
            static int16_t pcm[8192];
            static uint64_t made;
            // the samples up to the list's end (the cart's: ARC_PCM_N a list)
            const uint64_t want = rate ? to * rate / DC_HZ : list * ARC_PCM_N;
            const int n = (int)(want - made);
            dcs_samples(pcm, n, to);
            made = want;
            if (f_s16) fwrite(pcm, 2, (size_t)n, f_s16);
        }
    }
    if (f_dump) fclose(f_dump);
    if (f_pix) fclose(f_pix);
    if (f_taps) fclose(f_taps);
    if (f_s16) fclose(f_s16);
    if (f_tv) fclose(f_tv);
    if (f_tv || tv_check)
        fprintf(stderr, "dchost: %u pictures for the TV, %u lines drawn, %u bands made%s%u differ\n", (unsigned)tv_made,
                (unsigned)dcp_lines_drawn, (unsigned)dcp_bands_made, tv_check ? ", " : "", (unsigned)tv_bad);
    for (int c = 0; c < 2; c++) if (f_tr[c]) fclose(f_tr[c]);
    return 0;
}

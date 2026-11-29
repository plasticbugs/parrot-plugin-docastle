// test/dc/dchost.c -- the board model on the Mac, writing what MAME's
// tools/mame-compare/dump.lua writes for test/dc/docastle.desc: a record a
// VBLANK, pictures, the write log, traces, and the sound's samples.
//
//   dchost -zip docastle.zip -frames 3600 -dump out/model.dump -pix out/model.pix
//          -pixevery 60 -taps out/model.taps -script game.script
//          -trace out/trace -from F -to T          (trace-maincpu.txt, trace-subcpu.txt)
//          -s16 out/cart.s16                        (the cart's samples, ARC_PCM rate)
//          -png out/frame                           (frame_N.png of the model's picture)
//          -tv out/tv.pix -tvcheck 1 -sprites 1      (the cart's picture, dcpic.c, and its checks)
//
// -tvcheck: at every VBLANK, the cart's picture (dcpic.c) of that state is
// checked against dcvideo.c's, found another way:
//   - the bitmap: dcvideo.c's picture without the characters made sprites
//     (but for their pen 15, which still hides what's behind), turned and
//     scaled whole, with those characters' other colours over it
//   - each character made sprites: the pixels of it dcvideo.c shows (found
//     by drawing the picture again with its colour changed), its 13 x 14 of
//     them at its place, its sprites' colours, patterns and places
//   - no TV line with more than 4 sprites, and no character left in the
//     bitmap that its lines had room for
// -sprites 0: all the characters in the bitmap, as up to 0.1.2. -tvflip 1:
// the cart's picture of each state turned round, as a cocktail cabinet
// shows player 2's turn (upright, the game never does).
// DCHOST_DUMP=N prints the characters at picture N: each one's place,
// sprites and colours, and its 13 x 14 twice: # for a pixel of its
// sprites, a colour for one in the bitmap; then every pixel's colour.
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
static int tv_check, tv_sprites = 1, tv_flip;
static uint32_t tv_bad, tv_made, tv_spr_bad, tv_skipped, tv_room_bad, tv_line_bad;
static uint32_t tv_refused_pics, tv_hw_pics, tv_chars_hw, tv_chars_bitmap, tv_refused_of[DCP_NCHAR], tv_two, tv_twos, tv_sprites_n;
static arc_screen_t tv_screen;
static dcp_room_t tv_room;
static const uint8_t *tv_tiles;
static void keep(dcv_state_t *v);
// the play field as the bands dcp_picture made leave it, a band at a time
static uint8_t tv_pens[ARC_H][DCP_TV_W];
static void tv_band(int band, int k0, int k1, const uint8_t pens[8][DCP_TV_W]) {
    for (int y = 0; y < 8; y++) memcpy(&tv_pens[band * 8 + y][k0], &pens[y][k0], (size_t)(k1 - k0));
}
// ---- the checks (-tvcheck) ------------------------------------------------------------
static int fdiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
// the play field's scaling, from its rule (lib/scalen: of each 6 columns
// 2-3 made one, of each 9 lines 4-5)
static int tv_col(int X) { static const int o[6] = {0, 1, 2, 2, 3, 4}; return 5 * fdiv(X, 6) + o[X - 6 * fdiv(X, 6)]; }
static int tv_line(int r) { static const int o[9] = {0, 1, 2, 3, 4, 4, 5, 6, 7}; return 8 * fdiv(r, 9) + o[r - 9 * fdiv(r, 9)]; }

// an entry's 16 x 16 in the turned picture (dcpic.h: X = sy, Y = 232 - sx)
static void box_of(const dcv_state_t *v, int e, int *X0, int *Y0) {
    const uint8_t *s = v->sprite_ram + 4 * e;
    int sx = ((s[1] + 8) & 0xff) - 8, sy = s[0] - 32;
    if (v->flip) sx = 240 - sx, sy = 176 - sy;
    *X0 = sy;
    *Y0 = 247 - (sx + 15);
}

static uint8_t g_mod[0x8000];           // the sprites' ROM, with codes made blank or masks only
static void tv_fail(uint32_t n, const char *what, int i, int a, int b) {
    if (tv_spr_bad++ < 12) fprintf(stderr, "dchost: frame %u: %s (character %d: %d, %d)\n", (unsigned)n, what, i, a, b);
}

// the checks of picture n (v: its state, w: v with the HUD walled)
static void tv_check_picture(uint32_t n, const dcv_state_t *w) {
    static uint8_t A[DCP_H * DCP_W], B[DCP_H * DCP_W], R[DCP_H * DCP_W], native[DCV_W * DCV_H];
    static uint8_t want[ARC_H][DCP_TV_W];
    const dcp_char_t *ch = dcp_chars();
    // the picture as it is (A), and with each character made sprites in a
    // colour of its own nothing else has (B): its pixels are those in it
    dcv_init(tv_tiles, rom.sprites, rom.prom);
    dcp_portrait_full(w, A, native);
    bool group_used[32] = {false};
    for (int y = 0; y < DCV_H; y++)
        for (int x = DCV_X0; x < DCV_X0 + DCV_VIS_W; x++) group_used[native[y * DCV_W + x] >> 3] = true;
    dcv_state_t alt = *w, ref = *w;
    int alt_of[DCP_NCHAR], hw = 0, g = 0;
    for (int i = 0; i < DCP_NCHAR; i++) {
        alt_of[i] = -1;
        if (!ch || !ch[i].nhw) continue;
        hw++;
        while (g < 32 && group_used[g]) g++;
        if (g == 32) { tv_skipped++; return; }
        alt_of[i] = g;
        uint8_t *e = alt.sprite_ram + 4 * (DCP_CHAR0 + i);
        e[2] = (uint8_t)((e[2] & ~0x1f) | g);
        g++;
    }
    dcp_portrait_full(&alt, B, native);
    // the bitmap: the characters made sprites blank, or their masks only, as
    // codes no entry has (R)
    bool code_used[256] = {false};
    for (int e = 0; e < 128; e++) code_used[w->sprite_ram[4 * e + 3]] = true;
    memcpy(g_mod, rom.sprites, sizeof g_mod);
    int free_code = 0;
    for (int i = 0; ch && i < DCP_NCHAR; i++) {
        if (!ch[i].nhw) continue;
        while (free_code < 256 && code_used[free_code]) free_code++;
        if (free_code == 256) { tv_skipped++; return; }
        uint8_t *e = ref.sprite_ram + 4 * (DCP_CHAR0 + i);
        const uint8_t *src = rom.sprites + e[3] * 128;
        uint8_t *dst = g_mod + free_code * 128;
        for (int k = 0; k < 128; k++) {     // pen 15 kept, the rest clear
            const uint8_t b = src[k];
            dst[k] = (uint8_t)(((b & 0xF0) == 0xF0 ? 0xF0 : 0) | ((b & 0x0F) == 0x0F ? 0x0F : 0));
        }
        e[3] = (uint8_t)free_code++;
    }
    dcv_init(tv_tiles, g_mod, rom.prom);
    dcp_portrait_full(&ref, R, native);
    dcv_init(tv_tiles, rom.sprites, rom.prom);
    dcp_scaled_full(R, &want[0][0]);

    // each character made sprites, by itself; the bitmap gets its other colours
    typedef struct { int x, y, colour; uint16_t rows[16]; } spr_t;
    spr_t exp[ARC_SPR_MAX];
    int ne = 0;
    static spr_t per[DCP_NCHAR][2];
    int nper[DCP_NCHAR] = {0};
    for (int i = 0; ch && i < DCP_NCHAR; i++) {
        if (!ch[i].nhw) continue;
        const uint8_t *e = w->sprite_ram + 4 * (DCP_CHAR0 + i);
        int X0, Y0;
        box_of(w, DCP_CHAR0 + i, &X0, &Y0);
        // its colours: the most of its pens 8-14 (all of them, shown or not), then the next
        int cnt[16] = {0};
        const uint8_t *gl = rom.sprites + e[3] * 128, base = (uint8_t)((e[2] & 0x1f) << 3);
        for (int k = 0; k < 256; k++) {
            const int p = (gl[k >> 1] >> ((k & 1) ? 0 : 4)) & 15;
            if (p >= 8 && p != 15) cnt[dcp_tms[base | (p & 7)]]++;
        }
        int c0 = 0, c1 = 0;
        for (int t = 1; t < 16; t++) if (cnt[t] > cnt[c0]) c0 = t;
        for (int t = 1; t < 16; t++) if (t != c0 && cnt[t] > cnt[c1]) c1 = t;
        const int nhw = ch[i].nhw;
        // (a second only for a second colour of another kind: greens 2 3 12,
        // blues 4 5 7, reds 6 8 9 13, yellows 10 11)
        static const uint8_t kind[16] = {0, 1, 2, 2, 3, 3, 4, 3, 4, 4, 5, 5, 2, 4, 6, 7};
        if (nhw == 2 && (!c1 || cnt[c1] < 4 || kind[c0] == kind[c1])) tv_fail(n, "two sprites", i, c0, c1);
        const int tvx = DCP_TV_X + tv_col(X0), tvy = tv_line(Y0 - DCP_FIELD_Y0);
        spr_t *s = per[i];
        memset(s, 0, sizeof per[i]);
        for (int j = 0; j < nhw; j++) s[j].x = tvx, s[j].y = tvy, s[j].colour = j ? c1 : c0;
        nper[i] = nhw;
        bool any = false;
        for (int vv = 0; vv < DCP_CH; vv++)
            for (int u = 0; u < DCP_CW; u++) {
                const int X = X0 + dcp_cpick[u], Y = Y0 + dcp_rpick[vv], tx = tvx + u, ty = tvy + vv;
                if (X < 0 || X >= DCP_W || Y < DCP_FIELD_Y0 || Y >= DCP_FIELD_Y0 + DCP_FIELD_H) continue;
                if (tx < DCP_TV_X || tx >= DCP_TV_X + DCP_TV_W || ty < 0 || ty >= ARC_H) continue;
                const uint8_t b = B[Y * DCP_W + X];
                if (b >> 3 != alt_of[i] || A[Y * DCP_W + X] == b) continue;
                any = true;
                const uint8_t pen = A[Y * DCP_W + X], t = dcp_tms[pen];
                if (t == c0) s[0].rows[vv] |= (uint16_t)(0x8000u >> u);
                else if (nhw == 2 && t == c1) s[1].rows[vv] |= (uint16_t)(0x8000u >> u);
                else want[ty][tx - DCP_TV_X] = pen;      // (the later entry's over it)
            }
        if (!any) tv_fail(n, "a character made sprites that shows nothing", i, X0, Y0);
    }
    for (int i = DCP_NCHAR - 1; i >= 0; i--)
        for (int j = 0; j < nper[i]; j++) exp[ne++] = per[i][j];
    // the bitmap
    if (memcmp(want, tv_pens, sizeof want)) {
        if (tv_bad++ < 8) {
            int cnt = 0, fx = -1, fy = -1;
            for (int i = 0; i < ARC_H * DCP_TV_W; i++)
                if ((&want[0][0])[i] != (&tv_pens[0][0])[i]) {
                    if (!cnt) fx = i % DCP_TV_W, fy = i / DCP_TV_W;
                    cnt++;
                }
            fprintf(stderr, "dchost: frame %u: the TV's play field differs: %d pixels, first %d,%d\n", (unsigned)n, cnt,
                    fx, fy);
        }
    }
    // the sprites the screen has: the same, in that order (the front first)
    const arc_sprites_t *sp = tv_screen.spr;
    int k = 0;
    for (; k < ARC_SPR_MAX && sp->want_sat[4 * k] != 0xD0; k++) {
        const uint8_t *a = sp->want_sat + 4 * k;
        if (k >= ne) { tv_fail(n, "a sprite too many", -1, k, ne); break; }
        int y = a[0] > 0xE0 ? a[0] - 256 : a[0];
        y++;
        const int x = a[1] - (a[3] & 0x80 ? 32 : 0);
        if (x != exp[k].x || y != exp[k].y) tv_fail(n, "a sprite's place", k, x, y);
        if ((a[3] & 15) != exp[k].colour) tv_fail(n, "a sprite's colour", k, a[3] & 15, exp[k].colour);
        const uint8_t *pat = sp->want_pat[(a[2] >> 2) & (ARC_SPR_SLOTS - 1)];
        for (int r = 0; r < 16; r++)
            if ((pat[r] << 8 | pat[16 + r]) != exp[k].rows[r]) {
                tv_fail(n, "a sprite's pattern", k, r, exp[k].rows[r]);
                break;
            }
    }
    if (k != ne) tv_fail(n, "sprites missing", -1, k, ne);
    // no more than 4 on a line (each over its 16 lines), and none left out
    // that would have fit
    int line_n[ARC_H] = {0};
    for (int j = 0; j < ne; j++)
        for (int l = exp[j].y; l < exp[j].y + 16; l++)
            if (l >= 0 && l < ARC_H && ++line_n[l] == 5) {
                tv_line_bad++;
                tv_fail(n, "5 sprites on a line", -1, l, j);
            }
    bool refused = false;
    for (int i = 0; ch && i < DCP_NCHAR; i++) {
        if (ch[i].nhw || !ch[i].want) continue;
        refused = true;
        tv_chars_bitmap++;
        tv_refused_of[i]++;
        if (tv_check >= 2) {
            fprintf(stderr, "dchost: frame %u: %d in the bitmap at %d,%d; the sprites:", (unsigned)n, DCP_CHAR0 + i, ch[i].tvx, ch[i].tvy);
            for (int j = 0; j < DCP_NCHAR; j++)
                if (ch[j].nhw) fprintf(stderr, " %d(%d)@%d", DCP_CHAR0 + j, ch[j].nhw, ch[j].tvy);
            fprintf(stderr, "\n");
        }
        bool room = ne < ARC_SPR_MAX;
        for (int l = ch[i].tvy; l < ch[i].tvy + 16 && room; l++)
            if (l >= 0 && l < ARC_H && line_n[l] >= 4) room = false;
        if (room) {
            tv_room_bad++;
            tv_fail(n, "a character in the bitmap had room", i, ch[i].tvx, ch[i].tvy);
        }
    }
    tv_chars_hw += (uint32_t)hw;
    tv_two += ch && ch[DCP_MRDO - DCP_CHAR0].nhw == 2;
    for (int i = 0; ch && i < DCP_NCHAR; i++) tv_twos += ch[i].nhw == 2;
    tv_sprites_n += (uint32_t)ne;
    tv_hw_pics += hw > 0;
    tv_refused_pics += refused;
}

static void tv_picture(uint32_t n) {
    static dcv_state_t v, w;
    static uint8_t full[DCP_H * DCP_W], want[ARC_H][DCP_TV_W], px[ARC_W * ARC_H];
    static uint32_t rgb[ARC_W * ARC_H];
    keep(&v);
    if (tv_flip) v.flip = !v.flip;
    dcp_picture(&tv_screen, &v);
    tv_made++;
    static long dump = -2;
    if (dump == -2) dump = getenv("DCHOST_DUMP") ? atol(getenv("DCHOST_DUMP")) : -1;
    if ((long)n == dump && dcp_chars()) {
        const dcp_char_t *ch = dcp_chars();
        for (int i = 0; i < DCP_NCHAR; i++) {
            const dcp_char_t *c = &ch[i];
            if (!c->want) continue;
            fprintf(stderr, "entry %d: code %02x base %02x flip %d at %d,%d (TV %d,%d) sprites %d colours %d %d mode %d\n", DCP_CHAR0 + i,
                    c->code, c->base, c->flip, c->X0, c->Y0, c->tvx, c->tvy, c->nhw, c->col[0], c->col[1], c->mode);
            for (int vv = 0; vv < DCP_CH; vv++) {
                fprintf(stderr, "   ");
                for (int u = 0; u < DCP_CW; u++)
                    fprintf(stderr, "%c", !(c->m[vv] >> u & 1) ? '.' : (c->ov[vv] >> u & 1) ? "0123456789abcdef"[dcp_tms[c->pen[vv][u]]] : '#');
                fprintf(stderr, "   ");
                for (int u = 0; u < DCP_CW; u++)
                    fprintf(stderr, "%c", !(c->m[vv] >> u & 1) ? '.' : "0123456789abcdef"[dcp_tms[c->pen[vv][u]]]);
                fprintf(stderr, "\n");
            }
        }
    }
    if (tv_check) {
        dcp_hud_walled(&v, &w);
        if (tv_sprites) tv_check_picture(n, &w);
        else {
            // dcvideo.c's picture of the same state, the HUD walled, turned and
            // scaled whole: the bands made so far must come to it
            static uint8_t native[DCV_W * DCV_H];
            dcp_portrait_full(&w, full, native);
            dcp_scaled_full(full, &want[0][0]);
            if (memcmp(want, tv_pens, sizeof want) && tv_bad++ < 8)
                fprintf(stderr, "dchost: frame %u: the TV's play field differs\\n", (unsigned)n);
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
        else if (!strcmp(k, "-sprites")) tv_sprites = atoi(v);
        else if (!strcmp(k, "-tvflip")) tv_flip = atoi(v);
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
        if (tv_sprites) dcp_room(&tv_screen, &tv_room);
        dcp_band_hook = tv_band;
        tv_tiles = tiles;
        // the play field's scaling as dcpic.c has it, against its rule
        for (int X = -24; X < DCP_W + 24; X++)
            if (dcp_tv_col(X) != tv_col(X)) { fprintf(stderr, "dchost: column %d to %d, not %d\n", X, dcp_tv_col(X), tv_col(X)); return 1; }
        for (int r = -27; r < DCP_FIELD_H + 27; r++)
            if (dcp_tv_line(r) != tv_line(r)) { fprintf(stderr, "dchost: line %d to %d, not %d\n", r, dcp_tv_line(r), tv_line(r)); return 1; }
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
    if (tv_check && tv_sprites)
        fprintf(stderr,
                "dchost: sprites: %u wrong, %u lines with 5, %u left out with room, %u pictures not checked; "
                "%u characters as sprites in %u pictures, %u in the bitmap for want of room in %u pictures\n",
                (unsigned)tv_spr_bad, (unsigned)tv_line_bad, (unsigned)tv_room_bad, (unsigned)tv_skipped,
                (unsigned)tv_chars_hw, (unsigned)tv_hw_pics, (unsigned)tv_chars_bitmap, (unsigned)tv_refused_pics);
    if (tv_check && tv_sprites) {
        fprintf(stderr, "dchost: %u sprites, %u characters with two, Mr. Do with two in %u pictures; in the bitmap, by entry:",
                (unsigned)tv_sprites_n, (unsigned)tv_twos, (unsigned)tv_two);
        for (int i = 0; i < DCP_NCHAR; i++)
            if (tv_refused_of[i]) fprintf(stderr, " %d:%u", DCP_CHAR0 + i, (unsigned)tv_refused_of[i]);
        fprintf(stderr, "\n");
    }
    for (int c = 0; c < 2; c++) if (f_tr[c]) fclose(f_tr[c]);
    return 0;
}

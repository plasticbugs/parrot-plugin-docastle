// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// dcboard.c -- see dcboard.h. MAME 0.288's docastle driver (docastle.cpp,
// copyright-holders Brad Oliver, Nicola Salmoria, and others), its HD6845S
// (src/devices/video/mc6845.cpp, Zsolt Vasvari, Couriersud), the screen's
// VBLANK timing (src/emu/screen.cpp, Aaron Giles), the TMS1025 input chips
// (src/devices/machine/tms1024.cpp, hap), the input merger
// (input_merger.cpp, Dirk Best) and the SN76489A's READY line
// (src/devices/sound/sn76496.cpp, Nicola Salmoria), in C. MAME's license
// (BSD-3-Clause) applies: see THIRD-PARTY.md.
//
// Every timer MAME runs for this board is here: the CRTC's line,
// display-end, cursor and HSYNC timers (counted, and a timer set only where
// a slice's end matters: "the HD6845S" below), the screen's three, the four
// READY timers and the sound manager's 50 Hz update. The main CPU's two
// wait loops and the sub CPU's one are skipped a slice at a time, and the
// main CPU's sprite copy (LDIR) made a slice at a time.
#include "dcboard.h"

#include <string.h>

#include "sched/sched.h"
#include "z80.h"

dc_ram_t dc;
dc_inputs_t dc_in = {0xff, 0xff, 0xff, DC_DSW1_DEFAULT, DC_DSW2_DEFAULT};
uint32_t dc_frames;
#ifndef Z80_NO_TRACE
void (*dc_trace[2])(void);
#endif

enum { MAIN = 0, SUB = 1 };

// the CPUs' input lines (lib/sched's)
enum { L_MAIN_IRQ, L_MAIN_WAIT, L_SUB_IRQ, L_SUB_NMI, L_SUB_WAIT };

static const uint8_t *s_main_rom, *s_sub_rom;
static const uint8_t s_zero_page[256];  // (unmapped reads are 0: MAME's unmap value)

// ---- the handlers ---------------------------------------------------------------------
static uint8_t main_rd(uint16_t a);
static void main_wr(uint16_t a, uint8_t d);
static void main_out(uint16_t port, uint8_t d);
static uint8_t sub_rd(uint16_t a);
static void sub_wr(uint16_t a, uint8_t d);
static uint8_t main_irq(void) { return (uint8_t)sched_irq_ack(L_MAIN_IRQ); }
static uint8_t sub_irq(void) { return (uint8_t)sched_irq_ack(L_SUB_IRQ); }
static void no_out(uint16_t port, uint8_t d) { (void)port; (void)d; }

static const struct {
    uint8_t (*rd)(uint16_t);
    void (*wr)(uint16_t, uint8_t);
    void (*out)(uint16_t, uint8_t);
    uint8_t (*irq)(void);
} hooks[2] = {
    {main_rd, main_wr, main_out, main_irq},
    {sub_rd, sub_wr, no_out, sub_irq},
};

#define Z80_CPUS 2
#define Z80_RD(cpu, a) hooks[cpu].rd(a)
#define Z80_WR(cpu, a, d) hooks[cpu].wr(a, d)
#define Z80_OUT(cpu, port, d) hooks[cpu].out(port, d)
#define Z80_IRQ_VECTOR(cpu) hooks[cpu].irq()
#ifndef Z80_NO_TRACE
#define Z80_TRACE(cpu) do { void (*t_)(void) = dc_trace[cpu]; if (t_) t_(); } while (0)
#endif
// The wait loops (lib/z80's README, "Wait loops") are skipped a slice at a
// time (idle_init says which). DC_NO_IDLE runs every turn (the Mac tests
// check both give the same).
#ifndef DC_NO_IDLE
static void dc_idle(int cpu, uint16_t pc);
#define Z80_IDLE_IF(cpu, pc) ((cpu) ? (pc) == 0x0213 : ((pc) == 0x08d0 || (pc) == 0x09b6 || (pc) == 0x0050))
#define Z80_IDLE(cpu, pc) dc_idle(cpu, pc)
#endif
#include "z80.c"
#ifndef DC_NO_IDLE
static z80_wait_t s_idle[3];            // main's two loops, the sub's
static bool s_ldir;                     // the main CPU's LDIR at 0050 (the sprites' copy) is there

// The main CPU's sprite copy (LDIR at 0050, 512 bytes each frame): the
// turns the slice has room for at once, but its last, as z80_idle_wait
// takes a loop's (the core's next turn makes the flags, WZ and Q as it
// would have), from page to page with no handler in between.
static void dc_ldir(void) {
    zstate_t *z = zs(MAIN);
    if (z_exec != MAIN || z->service_attention) return;
    const unsigned bc = z->bc.w;
    int k = (z->icount - 1) / 21;
    if (k > (int)bc - 1) k = (int)bc - 1;      // (BC 0 is 65536: left to the core)
    if (k <= 0) return;
    u16 hl = z->hl.w, de = z->de.w;
    int i = 0;
    for (; i < k; i++, hl++, de++) {
        const u8 *rp = z80_rd_page[MAIN][hl >> 8];
        u8 *wp = z80_wr_page[MAIN][de >> 8];
        if (!rp || !wp) break;
        wp[de & 0xff] = rp[hl & 0xff];
    }
    z->hl.w = hl;
    z->de.w = de;
    z->bc.w = (u16)(bc - (unsigned)i);
    z->icount -= 21 * i;
    z->r = (u8)(z->r + 2 * i);
#ifdef DC_COUNT
    extern uint32_t dc_count_cb[16];
    dc_count_cb[1] += (uint32_t)i;
#endif
}

static void dc_idle(int cpu, uint16_t pc) {
    if (pc == 0x0050) {
        if (!cpu && s_ldir) dc_ldir();
        return;
    }
    z80_idle_wait(cpu, &s_idle[cpu ? 2 : pc == 0x08d0 ? 0 : 1]);
}

// The loops, if the ROMs have them where docastle set 1 has: the main CPU
// waiting for an interrupt (EI; JR $: 16 cycles, 2 fetches), and for its
// VBLANK handler to clear a flag (EI; LD A,(95F2); AND 4; JR NZ: 36, 4);
// the sub waiting for its interrupts to count to 8 (EI; LD HL,8050;
// LD A,(HL); CP 8; JR C: 40, 5). Only the CPU's own interrupts change
// those bytes, and the core takes no turns while one is waiting.
static void idle_init(void) {
    static const uint8_t main_loop[] = {0xfb, 0x18, 0xfd};
    static const uint8_t main_flag[] = {0xfb, 0x3a, 0xf2, 0x95, 0xe6, 0x04, 0x20, 0xf8};
    static const uint8_t sub_loop[] = {0xfb, 0x21, 0x50, 0x80, 0x7e, 0xfe, 0x08, 0x38, 0xf7};
    memset(s_idle, 0, sizeof s_idle);
    for (int i = 0; i < 3; i++) s_idle[i].at = (uint64_t)1 << 63;
    if (!memcmp(s_main_rom + 0x08d0, main_loop, sizeof main_loop)) s_idle[0].turn = 16, s_idle[0].r = 2;
    if (!memcmp(s_main_rom + 0x09b6, main_flag, sizeof main_flag)) s_idle[1].turn = 36, s_idle[1].r = 4;
    if (!memcmp(s_sub_rom + 0x0213, sub_loop, sizeof sub_loop)) s_idle[2].turn = 40, s_idle[2].r = 5;
    s_ldir = s_main_rom[0x0050] == 0xed && s_main_rom[0x0051] == 0xb0;
}
#else
static void idle_init(void) {}
#endif

#define SCHED_CPUS 2
#ifdef DC_COUNT                         // (the bench's counts: test/bench.c)
uint32_t dc_count_runs, dc_count_cycles, dc_count_cb[16];
#define DC_CB(n) (dc_count_cb[n]++)
#define SCHED_RUN(d, n) (dc_count_runs++, dc_count_cycles += (uint32_t)(n), z80_run(d, n))
#else
#define DC_CB(n) ((void)0)
#define SCHED_RUN(d, n) z80_run(d, n)
#endif
#define SCHED_ABORT(d) z80_abort(d)
#define SCHED_DONE(d) z80_done(d)
#define SCHED_RESET(d) z80_reset(d)
#define SCHED_TIMERS 48
#define SCHED_KEEPS 12                  // (the screen's 2, the CRTC's 9)
#include "sched/sched.c"

// ---- time -------------------------------------------------------------------------------
// attotime::as_attoseconds() of a difference: clamped to a second either way
static inline int64_t as_atto(sched_time_t d) {
    if (d >= SCHED_SEC) return SCHED_SEC;
    if (d < -SCHED_SEC) return -SCHED_SEC;
    return d;
}

// ---- the screen (screen_device's timing) ---------------------------------------------
static struct {
    int width, height, vis_top, vis_bottom;
    int64_t frame_period, scantime, pixeltime, vblank_period;
    sched_time_t vblank_start, vblank_end;
    int t_begin, t_end, t_scan0;
} scr;

static sched_time_t scr_time_until_pos(int vpos) {
    vpos += scr.height - (scr.vis_bottom + 1);
    vpos %= scr.height;
    int64_t target = (int64_t)vpos * scr.scantime;
    const int64_t cur = as_atto(sched_now() - scr.vblank_start);
    if (target <= cur + scr.pixeltime / 2) target += scr.frame_period;
    while (target <= cur) target += scr.frame_period;
    return target - cur;
}

static int scr_vpos(void) {
    int64_t delta = as_atto(sched_now() - scr.vblank_start);
    delta += scr.pixeltime / 2;
    const int vpos = (int)(delta / scr.scantime);
    return (scr.vis_bottom + 1 + vpos) % scr.height;
}

static void scr_reset_partial_updates(void) { sched_timer_adjust(scr.t_scan0, scr_time_until_pos(0), 0, SCHED_NEVER); }

static void scr_vblank_end(int p) { (void)p; }

static void scr_vblank_begin(int p) { DC_CB(9);
    (void)p;
    scr.vblank_start = sched_now();
    scr.vblank_end = scr.vblank_start + scr.vblank_period;
    dc_frames++;
    dc_on_vblank();                     // (frame_update: MAME's frame_done)
    sched_timer_adjust(scr.t_begin, scr_time_until_pos(scr.vis_bottom + 1), 0, SCHED_NEVER);
    if (scr.vblank_period == 0) scr_vblank_end(0);
    else {
        sched_time_t target = scr.vblank_end;
        if (!(sched_now() < scr.vblank_end)) target += scr.frame_period;
        sched_timer_adjust(scr.t_end, target - sched_now(), 0, SCHED_NEVER);
    }
}

static void scr_scan0(int p) { DC_CB(10);
    (void)p;
    scr_reset_partial_updates();
}

static void scr_configure(int width, int height, int vis_top, int vis_bottom, int64_t frame_period) {
    scr.width = width;
    scr.height = height;
    scr.vis_top = vis_top;
    scr.vis_bottom = vis_bottom;
    scr.frame_period = frame_period;
    scr.scantime = frame_period / height;
    scr.pixeltime = frame_period / ((int64_t)height * width);
    scr.vblank_period = scr.scantime * (height - (vis_bottom - vis_top + 1));
    const int64_t delta = as_atto(sched_now() - scr.vblank_start);
    if (delta >= scr.frame_period) scr_vblank_begin(0);
    else sched_timer_adjust(scr.t_begin, scr_time_until_pos(scr.vis_bottom + 1), 0, SCHED_NEVER);
    if (scr_vpos() == 0) scr_reset_partial_updates();
    else sched_timer_adjust(scr.t_scan0, scr_time_until_pos(0), 0, SCHED_NEVER);
}

static void scr_reset_origin(void) {   // reset_origin(0, 0)
    scr.vblank_end = sched_now();
    scr.vblank_start = scr.vblank_end - scr.vblank_period;
    if (0 == (scr.vis_bottom + 1) % scr.height) scr_vblank_begin(0);
    else sched_timer_adjust(scr.t_begin, scr_time_until_pos(scr.vis_bottom + 1), 0, SCHED_NEVER);
    scr_reset_partial_updates();
}

// ---- the HD6845S ------------------------------------------------------------------------
// MAME's mc6845 has a timer at each line's start, and more in the line for
// DE, the cursor and HSYNC's two edges: four a line here, and each one ends
// both CPUs' timeslices (some 1,000 slices a list, most of the board's
// time on the cart). Only a few of them do anything the CPUs see: a line's
// start that changes VSYNC (the main CPU's IRQ) or starts a frame (the
// screen's origin), and an HSYNC whose MA6 rises (the sub CPU's IRQ,
// docastle_tint). DE and the cursor go nowhere.
//
// So the CRTC's events are counted here as MAME's timers count them, and
// one timer is set: for the next event that does something, or, from
// VSYNC until the CPUs have talked (the main CPU's NMI to the sub, some
// 2.8 ms after VSYNC, the latch's bytes each way, and 100 us more), for
// the next event of any kind. Through the talk, then, every slice ends
// where MAME's does, from a slice's end both share, so the CPUs take
// turns as in MAME (who waits for whom, and for how long). The rest of
// the frame, where a slice ends changes nothing either CPU does: neither
// sees the other but through the latch and the NMI.
#define CCLK_AS 1628001628001LL         // HZ_TO_ATTOSECONDS(9.828 MHz / 16)
static inline sched_time_t cclks(uint32_t n) { return (sched_time_t)n * CCLK_AS; }

typedef struct {                        // the counters, and the times of the next events
    uint8_t raster, line, adjust_counter, adjust_active, vsync_ff, vsync_width_counter;
    bool line_enable, vsync, hsync, cursor_state;
    uint8_t prev_ma6, hs_chars, blink_count;
    uint16_t line_address;
    sched_time_t line_at;               // the next line's start (the line timer)
    sched_time_t line_start;            // this line's
    sched_time_t hs_at, hs_off_at;      // HSYNC's next rise and fall (SCHED_NEVER: none)
    sched_time_t de_at, cur_at, cur_off_at;     // DE's fall, the cursor's rise and fall
} crtc_run_t;

static struct {
    uint8_t addr;
    uint8_t htotal, hdisp, hsync_pos, sync_width, vtotal, vadj, vdisp, vsync_pos, mode, max_ras, cur_start, cur_end;
    uint16_t disp_start, cursor_addr;
    uint16_t hpix_total, vpix_total, max_vis_x, max_vis_y, hsync_on, hsync_off, vsync_on, vsync_off;
    bool valid, running;
    crtc_run_t r;
    int t_event;
    sched_time_t armed_at;              // t_event's time (SCHED_NEVER: not set)
    sched_time_t full_until;            // every event a timer until then (the latch in use)
    bool main_waiting;                  // the main CPU's WAIT held (every event a timer)
    bool talk_due;                      // from VSYNC to the main CPU's NMI to the sub (every event a timer)
    bool ahead_ok;                      // t_event is set for the event `ahead` comes from:
    int ahead_ev;                       // what it does,
    crtc_run_t ahead;                   // and the counters after it (as crtc_arm found them),
    uint32_t ahead_epoch;               // in this second's times (sched_keep doesn't move them)
} crtc;

static void crtc_arm(void);
static void crtc_catch_up(void);

static void crtc_recompute(void) {
    const uint16_t char_height = (uint16_t)(crtc.max_ras + 1);     // (non-interlace: noninterlace_adjust 1)
    const uint16_t hpix_total = (uint16_t)((crtc.htotal + 1) * 8);
    const uint16_t vpix_total = (uint16_t)((crtc.vtotal + 1) * char_height + crtc.vadj);
    const uint16_t max_vis_x = (uint16_t)(crtc.hdisp * 8 - 1);
    const uint16_t max_vis_y = (uint16_t)(crtc.vdisp * char_height - 1);
    uint8_t hw = crtc.sync_width & 0x0f, vw = (crtc.sync_width >> 4) & 0x0f;
    if (hw == 0) hw = 0x10;
    if (vw == 0) vw = 0x10;
    const uint16_t hsync_on = (uint16_t)(crtc.hsync_pos * 8);
    uint16_t hsync_off = (uint16_t)(hsync_on + hw * 8);
    uint16_t vsync_on = (uint16_t)(crtc.vsync_pos * char_height);
    uint16_t vsync_off = (uint16_t)(vsync_on + vw);
    if (hsync_off > hpix_total) hsync_off = hpix_total;
    if (vsync_on > vpix_total) vsync_on = vpix_total;
    if (vsync_off > vpix_total) vsync_off = vpix_total;
    if (hpix_total != crtc.hpix_total || vpix_total != crtc.vpix_total || max_vis_x != crtc.max_vis_x ||
        max_vis_y != crtc.max_vis_y || hsync_on != crtc.hsync_on || vsync_on != crtc.vsync_on ||
        hsync_off != crtc.hsync_off || vsync_off != crtc.vsync_off) {
        if (hpix_total > 0 && max_vis_x < hpix_total && vpix_total > 0 && max_vis_y < vpix_total &&
            hsync_on <= hpix_total && vsync_on <= vpix_total && hsync_on != hsync_off) {
            // visarea (8, max_vis_x - 8, 0, max_vis_y): set_visarea_adjust(8, -8, 0, 0)
            scr_configure(hpix_total, vpix_total, 0, max_vis_y, cclks((uint32_t)(crtc.htotal + 1) * vpix_total));
            crtc.valid = true;
        } else
            crtc.valid = false;
        crtc.hpix_total = hpix_total;
        crtc.vpix_total = vpix_total;
        crtc.max_vis_x = max_vis_x;
        crtc.max_vis_y = max_vis_y;
        crtc.hsync_on = hsync_on;
        crtc.hsync_off = hsync_off;
        crtc.vsync_on = vsync_on;
        crtc.vsync_off = vsync_off;
    }
}

// the line timer's first start (MAME: when it isn't running and the
// registers are valid)
static void crtc_maybe_start(void) {
    if (crtc.running || !crtc.valid) return;
    crtc.running = true;
    crtc.r.line_at = sched_now() + cclks(crtc.htotal + 1u);
    crtc.r.hs_at = SCHED_NEVER;
}

static void crtc_register_w(uint8_t d) {
    crtc_catch_up();
    switch (crtc.addr) {
    case 0x00: crtc.htotal = d; break;
    case 0x01: crtc.hdisp = d; break;
    case 0x02: crtc.hsync_pos = d; break;
    case 0x03: crtc.sync_width = d; break;
    case 0x04: crtc.vtotal = d & 0x7f; break;
    case 0x05: crtc.vadj = d & 0x1f; break;
    case 0x06: crtc.vdisp = d & 0x7f; break;
    case 0x07: crtc.vsync_pos = d & 0x7f; break;
    case 0x08: crtc.mode = d; break;
    case 0x09: crtc.max_ras = d & 0x1f; break;
    case 0x0a: crtc.cur_start = d & 0x7f; break;
    case 0x0b: crtc.cur_end = d & 0x1f; break;
    case 0x0c: crtc.disp_start = (uint16_t)(((d & 0x3f) << 8) | (crtc.disp_start & 0x00ff)); break;
    case 0x0d: crtc.disp_start = (uint16_t)(d | (crtc.disp_start & 0xff00)); break;
    case 0x0e: crtc.cursor_addr = (uint16_t)(((d & 0x3f) << 8) | (crtc.cursor_addr & 0x00ff)); break;
    case 0x0f: crtc.cursor_addr = (uint16_t)(d | (crtc.cursor_addr & 0xff00)); break;
    default: break;
    }
    crtc_recompute();
    crtc_maybe_start();
    crtc_arm();
}

// what an event did: VSYNC changed, a frame started, the sub CPU's interrupt
enum { EV_VSYNC = 1, EV_FRAME = 2, EV_TINT = 4 };

static bool crtc_match_line(crtc_run_t *r) {
    if (r->line == crtc.vdisp) r->line_enable = false;
    if (r->line == crtc.vsync_pos) {
        r->vsync_width_counter = 0;
        r->vsync_ff = 1;
        return true;
    }
    return false;
}

static bool crtc_cursor_visible(const crtc_run_t *r) {    // the HD6845S's
    if (!r->cursor_state) return false;
    if (crtc.cursor_addr < r->line_address || crtc.cursor_addr >= r->line_address + crtc.hdisp) return false;
    const uint16_t start = crtc.cur_start & 0x1f, max_ras = crtc.max_ras;
    if (start > max_ras || start > crtc.cur_end) return false;
    return r->raster >= start && r->raster <= crtc.cur_end;
}

static void crtc_update_cursor_state(crtc_run_t *r) {
    const uint8_t last = r->blink_count;
    r->blink_count++;
    switch (crtc.cur_start & 0x60) {
    case 0x00: r->cursor_state = true; break;
    case 0x40:
        if ((last & 0x10) != (r->blink_count & 0x10)) r->cursor_state = !r->cursor_state;
        break;
    case 0x60:
        if ((last & 0x20) != (r->blink_count & 0x20)) r->cursor_state = !r->cursor_state;
        break;
    default: r->cursor_state = false; break;
    }
}

// a line's start, at r->line_at (mc6845's line timer)
static int crtc_line(crtc_run_t *r) {
    int ev = 0;
    bool new_vsync = r->vsync;
    if (r->vsync_ff) {
        const uint8_t vw = (crtc.sync_width >> 4) & 0x0f;
        r->vsync_width_counter = (r->vsync_width_counter + 1) & 0x0f;
        if (r->vsync_width_counter == vw) {
            r->vsync_ff = 0;
            new_vsync = false;
        }
    }
    if (r->raster == crtc.max_ras) {
        if (r->line == crtc.vtotal) {
            r->adjust_counter = 0;
            r->adjust_active = 1;
        }
        r->raster = 0;
        r->line = (r->line + 1) & 0x7f;
        r->line_address = (uint16_t)((r->line_address + crtc.hdisp) & 0x3fff);
        if (crtc_match_line(r)) new_vsync = true;
    } else
        r->raster = (r->raster + 1) & 0x1f;
    if (r->adjust_active) {
        if (r->adjust_counter == crtc.vadj) {
            r->adjust_active = 0;
            r->raster = 0;
            r->line = 0;
            r->line_address = crtc.disp_start;
            r->line_enable = true;
            if (crtc_match_line(r)) new_vsync = true;
            crtc_update_cursor_state(r);
            ev |= EV_FRAME;
        } else
            r->adjust_counter = (r->adjust_counter + 1) & 0x1f;
    }
    // the timers it sets: DE's fall and the cursor (on a line shown), HSYNC's
    // rise, the next line
    r->line_start = r->line_at;
    if (r->line_enable) {
        r->de_at = r->line_start + cclks(crtc.hdisp);
        if (crtc_cursor_visible(r)) r->cur_at = r->line_start + cclks((uint32_t)(crtc.cursor_addr - r->line_address));
    }
    r->hs_chars = crtc.hsync_pos;
    r->hs_at = r->line_start + cclks(crtc.hsync_pos);
    r->line_at = r->line_start + cclks(crtc.htotal + 1u);
    if (new_vsync != r->vsync) {
        r->vsync = new_vsync;
        ev |= EV_VSYNC;
    }
    return ev;
}

// HSYNC's rise, at r->hs_at: docastle_tint, the sub CPU's interrupt when
// MA6 rises; its fall hw characters on
static int crtc_hs(crtc_run_t *r) {
    int ev = 0;
    if (!r->hsync) {
        r->hsync = true;
        const uint8_t ma6 = (uint8_t)(((r->line_address + r->hs_chars) >> 6) & 1);   // crtc_get_ma's bit 6
        if (ma6 && !r->prev_ma6) ev |= EV_TINT;
        r->prev_ma6 = ma6;
    }
    const uint8_t hw = (crtc.sync_width & 0x0f) ? (crtc.sync_width & 0x0f) : 0x10;
    r->hs_off_at = r->hs_at + cclks(hw);
    r->hs_at = SCHED_NEVER;
    return ev;
}

// the next event's time, and the event (ties: the one MAME set first)
static inline sched_time_t crtc_next(const crtc_run_t *r) {
    sched_time_t t = r->line_at;
    if (r->hs_off_at < t) t = r->hs_off_at;
    if (r->hs_at < t) t = r->hs_at;
    if (r->de_at < t) t = r->de_at;
    if (r->cur_at < t) t = r->cur_at;
    if (r->cur_off_at < t) t = r->cur_off_at;
    return t;
}
static int crtc_event(crtc_run_t *r) {
    const sched_time_t t = crtc_next(r);
    if (r->line_at == t) return crtc_line(r);
    if (r->hs_off_at == t) {            // (DE and the cursor: nothing listens)
        r->hsync = false;               // (docastle_tint(0) does nothing)
        r->hs_off_at = SCHED_NEVER;
    } else if (r->hs_at == t)
        return crtc_hs(r);
    else if (r->de_at == t)
        r->de_at = SCHED_NEVER;
    else if (r->cur_at == t) {
        r->cur_at = SCHED_NEVER;
        r->cur_off_at = t + cclks(1);
    } else
        r->cur_off_at = SCHED_NEVER;
    return 0;
}

static void crtc_apply(int ev) {
    if (ev & EV_FRAME) scr_reset_origin();
    if (ev & EV_VSYNC) {                // (and the sprite CPU's NMI)
        sched_set_input(L_MAIN_IRQ, crtc.r.vsync ? SCHED_ASSERT_LINE : SCHED_CLEAR_LINE);
        if (crtc.r.vsync) crtc.talk_due = true;
    }
    if (ev & EV_TINT) sched_set_input(L_SUB_IRQ, SCHED_HOLD_LINE);
}

// the events up to now, short of the one the timer is set for
static void crtc_catch_up(void) {
    if (!crtc.running) return;
    const sched_time_t now = sched_now();
    sched_time_t t;
    while ((t = crtc_next(&crtc.r)) <= now && t < crtc.armed_at) crtc_apply(crtc_event(&crtc.r));
}

// the timer: for the next event, or (the CPUs not talking) the next that
// does something, looked for on a copy (after 4,096 that don't, a wake-up)
static void crtc_arm(void) {
    if (!crtc.running) return;
    const sched_time_t now = sched_now();
    sched_time_t at = crtc_next(&crtc.r);
    crtc.ahead_ok = false;
#ifndef DC_ALWAYS_FULL
    if (!crtc.main_waiting && !crtc.talk_due && now >= crtc.full_until) {
#else
    if (0) {
#endif
        crtc_run_t r = crtc.r;
        for (int n = 0; n < 4096; n++) {
            at = crtc_next(&r);
            const int ev = crtc_event(&r);
            if (ev) {                   // (kept for the timer: no counting again)
                crtc.ahead = r;
                crtc.ahead_ev = ev;
                crtc.ahead_epoch = sched_epoch();
                crtc.ahead_ok = true;
                break;
            }
        }
    }
    if (at == crtc.armed_at || (crtc.armed_at != SCHED_NEVER && at < now)) return;
    sched_timer_adjust(crtc.t_event, at - now, 0, SCHED_NEVER);
    crtc.armed_at = at;
}

static void crtc_event_timer(int p) { DC_CB(0);
    (void)p;
    crtc.armed_at = SCHED_NEVER;
    if (crtc.ahead_ok && crtc.ahead_epoch == sched_epoch()) {   // the events up to it as crtc_arm counted them
        crtc.r = crtc.ahead;
        crtc_apply(crtc.ahead_ev);
    }
    crtc.ahead_ok = false;
    crtc_catch_up();
    crtc_arm();
}

// the CPUs talk: every event a timer until 100 us on (the perfect
// quantum's time)
#ifndef DC_FULL_US
#define DC_FULL_US 100
#endif
static void crtc_full(void) {
    const sched_time_t until = sched_now() + SCHED_USEC(DC_FULL_US);
    if (until > crtc.full_until) crtc.full_until = until;
    crtc_catch_up();
    crtc_arm();
}

static void crtc_start(void) {
    memset(&crtc, 0, sizeof crtc);
    crtc.t_event = sched_timer_alloc(crtc_event_timer);
    crtc.htotal = 0xff;
    crtc.max_ras = 0x1f;
    crtc.vtotal = 0x7f;
    crtc.hsync_pos = 1;
    crtc.sync_width = 1;
    crtc.r.line_at = crtc.r.hs_at = crtc.r.hs_off_at = SCHED_NEVER;
    crtc.r.de_at = crtc.r.cur_at = crtc.r.cur_off_at = crtc.armed_at = SCHED_NEVER;
    crtc.full_until = 0;
    sched_keep(&crtc.r.line_at);
    sched_keep(&crtc.r.line_start);
    sched_keep(&crtc.r.hs_at);
    sched_keep(&crtc.r.hs_off_at);
    sched_keep(&crtc.r.de_at);
    sched_keep(&crtc.r.cur_at);
    sched_keep(&crtc.r.cur_off_at);
    sched_keep(&crtc.armed_at);
    sched_keep(&crtc.full_until);
}

static void crtc_reset(void) {
    // the outputs low: HSYNC (docastle_tint(0) does nothing) and VSYNC (the
    // main CPU's IRQ0 cleared, through the event queue)
    sched_set_input(L_MAIN_IRQ, SCHED_CLEAR_LINE);
    crtc.cursor_addr = 0;
    crtc.r.line_address = 0;
    crtc.addr = 0;
    crtc_maybe_start();
    crtc_arm();
}

// ---- the SN76489As' READY, through the input merger to the sub CPU's WAIT ----------------
static int8_t sn_ready[4];
static uint32_t merger_state;
static int t_ready[4], t_sound;

static void merger_update(int param) { DC_CB(6);
    const unsigned bit = (unsigned)param >> 1, state = (unsigned)param & 1;
    if (((merger_state >> bit) & 1) != state) {
        merger_state ^= 1u << bit;
        sched_set_input(L_SUB_WAIT, (merger_state ^ ~0u) ? SCHED_ASSERT_LINE : SCHED_CLEAR_LINE);
    }
}

static void sn_set_ready(int chip, int state) {
    if (state != sn_ready[chip]) {
        sn_ready[chip] = (int8_t)state;
        sched_synchronize(merger_update, (chip << 1) | (state ? 1 : 0));
    }
}

static void sn_delayed_ready(int chip) { DC_CB(7); sn_set_ready(chip, 1); }
static void sound_update(int p) { DC_CB(8); (void)p; }   // (the sound manager's 50 Hz update: a slice's end, nothing more)

static void sn_write(int chip, uint8_t d) {
    dc_on_sn(chip, d, sched_ticks(sched_now(), DC_SN_RATE) + 1);
    sn_set_ready(chip, 0);
    sched_timer_adjust(t_ready[chip], SCHED_HZ(DC_HZ / 32), chip, SCHED_NEVER);
}

// ---- the TMS1025s --------------------------------------------------------------------------
static uint8_t inp_h[2], inp_s[2];

static uint8_t inp_port(int s) {        // read_port1-7: DSW2, DSW1, JOYS, -, BUTTONS, -, SYSTEM
    switch (s) {
    case 1: return dc_in.dsw2;
    case 2: return dc_in.dsw1;
    case 3: return dc_in.joys;
    case 5: return dc_in.buttons;
    case 7: return dc_in.system;
    default: return 0;
    }
}

static uint8_t inp_read_h(int i) {
    if (inp_s[i] != 0) inp_h[i] = (uint8_t)((inp_port(inp_s[i]) >> (i * 4)) & 0x0f);
    return inp_h[i];
}

static uint8_t inputs_flipscreen_r(uint16_t offset) {
    const uint8_t d = (uint8_t)((inp_read_h(1) << 4) | inp_read_h(0));
    dc.flip = (offset >> 7) & 1;
    inp_s[0] = inp_s[1] = offset & 7;
    return d;
}

// ---- the main CPU ---------------------------------------------------------------------------
static uint8_t main_rd(uint16_t a) {
    if ((a & 0xf800) == 0xa000) {       // main_from_sub_r
        dc.main_wait = !dc.main_wait;
        if (dc.main_wait) {
            crtc_full();
            DC_CB(13);
            z80_adjust_icount(MAIN, -1);        // (a cycle taken ahead of WAIT)
            sched_perfect_quantum(SCHED_USEC(100));
            sched_set_input(L_MAIN_WAIT, SCHED_ASSERT_LINE);
            z80_retry_access(MAIN);             // (made again once the sub CPU has the latch)
        } else
            z80_adjust_icount(MAIN, 1);
        return dc.latch;
    }
    return 0;
}

static void main_wr(uint16_t a, uint8_t d) {
    if ((a & 0xf800) == 0xa000) {       // main_to_sub_w
        crtc_full();
        DC_CB(11);
#ifdef DC_TAPS
        dc_on_tap(1, a, d);
#endif
        dc.latch = d;
        sched_perfect_quantum(SCHED_USEC(100));
        sched_set_input(L_MAIN_WAIT, SCHED_ASSERT_LINE);
    } else if (a == 0xe000) {           // subcpu_nmi_w
        crtc.talk_due = false;
        crtc_full();
        DC_CB(12);
        sched_perfect_quantum(SCHED_USEC(100));
        sched_set_input(L_SUB_NMI, SCHED_ASSERT_LINE);   // (pulse_input_line, zero width)
        sched_set_input(L_SUB_NMI, SCHED_CLEAR_LINE);
    }
    // a800: the watchdog (its 3 s timer never comes first)
}

static void main_out(uint16_t port, uint8_t d) {
    switch (port & 0xff) {
    case 0x00: crtc.addr = d & 0x1f; break;
    case 0x02: crtc_register_w(d); break;
    default: break;
    }
}

// ---- the sub CPU ---------------------------------------------------------------------------
static uint8_t sub_rd(uint16_t a) {
    if ((a & 0xf800) == 0xa000) {       // sub_from_main_r
        crtc_full();
        sched_set_input(L_MAIN_WAIT, SCHED_CLEAR_LINE);
        return dc.latch;
    }
    if ((a & 0xff78) == 0xc000) return inputs_flipscreen_r(a & 0x87);
    return 0;
}

static void sub_wr(uint16_t a, uint8_t d) {
    if ((a & 0xf800) == 0xa000) {       // sub_to_main_w
        crtc_full();
#ifdef DC_TAPS
        dc_on_tap(2, a, d);
#endif
        dc.latch = d;
        sched_set_input(L_MAIN_WAIT, SCHED_CLEAR_LINE);
        return;
    }
    if ((a & 0xff78) == 0xc000) {       // flipscreen_w
        dc.flip = (a >> 7) & 1;
        return;
    }
    if ((a & 0xf3ff) == 0xe000) {       // e000, e400, e800, ec00
#ifdef DC_TAPS
        dc_on_tap(0, a, d);
#endif
        sn_write((a >> 10) & 3, d);
    }
}

// ---- lines ----------------------------------------------------------------------------------
static void set_main_irq(int s) { z80_set_irq(MAIN, s); }
static void set_main_wait(int s) {
    z80_set_wait(MAIN, s);
    crtc.main_waiting = s != 0;
    crtc_full();
}
static void set_sub_irq(int s) { z80_set_irq(SUB, s); }
static void set_sub_nmi(int s) { z80_set_nmi(SUB, s); }
static void set_sub_wait(int s) { z80_set_wait(SUB, s); }

// ---- power on ----------------------------------------------------------------------------
static void map_pages(void) {
    for (int p = 0; p < 256; p++) {
        z80_rd_page[MAIN][p] = NULL;
        z80_wr_page[MAIN][p] = NULL;
        z80_rd_page[SUB][p] = NULL;
        z80_wr_page[SUB][p] = NULL;
    }
    for (int p = 0x00; p < 0x80; p++) z80_rd_page[MAIN][p] = s_main_rom + (p << 8);
    for (int p = 0x80; p < 0x98; p++) z80_rd_page[MAIN][p] = z80_wr_page[MAIN][p] = dc.main_ram + ((p - 0x80) << 8);
    for (int p = 0x98; p < 0x9a; p++) {
        z80_wr_page[MAIN][p] = dc.sprite_ram + ((p - 0x98) << 8);
        z80_rd_page[MAIN][p] = s_zero_page;
    }
    for (int p = 0; p < 4; p++) {
        z80_rd_page[MAIN][0xb0 + p] = z80_wr_page[MAIN][0xb0 + p] = dc.video_ram + (p << 8);
        z80_rd_page[MAIN][0xb8 + p] = z80_wr_page[MAIN][0xb8 + p] = dc.video_ram + (p << 8);
        z80_rd_page[MAIN][0xb4 + p] = z80_wr_page[MAIN][0xb4 + p] = dc.colour_ram + (p << 8);
        z80_rd_page[MAIN][0xbc + p] = z80_wr_page[MAIN][0xbc + p] = dc.colour_ram + (p << 8);
    }
    for (int p = 0x00; p < 0x40; p++) z80_rd_page[SUB][p] = s_sub_rom + (p << 8);
    for (int p = 0x80; p < 0x88; p++) z80_rd_page[SUB][p] = z80_wr_page[SUB][p] = dc.sub_ram + ((p - 0x80) << 8);
}

void dc_power_on(const uint8_t *main_rom, const uint8_t *sub_rom) {
    s_main_rom = main_rom;
    s_sub_rom = sub_rom;
    memset(&dc, 0, sizeof dc);
    dc_frames = 0;
    map_pages();
    memset(inp_h, 0, sizeof inp_h);
    memset(inp_s, 0, sizeof inp_s);

    sched_init();
    sched_cpu(MAIN, DC_HZ, 1, 1);
    sched_cpu(SUB, DC_HZ, 1, 1);
    sched_line(L_MAIN_IRQ, MAIN, SCHED_LINE_NORMAL, 0xff, set_main_irq);
    sched_line(L_MAIN_WAIT, MAIN, SCHED_LINE_NORMAL, 0xff, set_main_wait);
    sched_line(L_SUB_IRQ, SUB, SCHED_LINE_NORMAL, 0xff, set_sub_irq);
    sched_line(L_SUB_NMI, SUB, SCHED_LINE_NORMAL, 0xff, set_sub_nmi);
    sched_line(L_SUB_WAIT, SUB, SCHED_LINE_NORMAL, 0xff, set_sub_wait);
    z80_start(MAIN);
    z80_start(SUB);
    idle_init();

    // device_start, in MAME's order: the CRTC, the screen, the SN76489As
    crtc_start();
    memset(&scr, 0, sizeof scr);
    scr.t_begin = sched_timer_alloc(scr_vblank_begin);
    scr.t_end = sched_timer_alloc(scr_vblank_end);
    scr.t_scan0 = sched_timer_alloc(scr_scan0);
    sched_keep(&scr.vblank_start);
    sched_keep(&scr.vblank_end);
    // set_raw(9.828 MHz / 2, 312, 8, 248, 264, 0, 192)
    scr_configure(312, 264, 0, 191, (SCHED_SEC / 4914000) * 312 * 264);
    scr.vblank_start = 0;
    scr.vblank_end = scr.vblank_period;
    merger_state = ~0u;
    for (int i = 0; i < 4; i++) {
        sn_ready[i] = -1;
        t_ready[i] = sched_timer_alloc(sn_delayed_ready);
        sched_timer_adjust(t_ready[i], 0, i, SCHED_NEVER);
    }
    t_sound = sched_timer_alloc(sound_update);
    sched_timer_adjust(t_sound, SCHED_HZ(50), 0, SCHED_HZ(50));

    // the machine's reset: the CPUs, the CRTC, then the driver's
    sched_reset_cpu(MAIN);
    z80_reset(MAIN);
    sched_reset_cpu(SUB);
    z80_reset(SUB);
    crtc_reset();
    crtc.r.prev_ma6 = 0;
    dc.main_wait = false;
    inputs_flipscreen_r(0);
}

void dc_run_to(uint64_t tick, uint32_t hz) { sched_run_to(tick, hz); }

uint64_t dc_time(void) { return sched_ticks(sched_base(), DC_HZ); }

int64_t dc_now_as(uint32_t *seconds) {
    sched_time_t t = sched_now();
    uint32_t s = sched_epoch();
    while (t >= SCHED_SEC) { t -= SCHED_SEC; s++; }
    while (t < 0) { t += SCHED_SEC; s--; }
    *seconds = s;
    return t;
}

void dc_regs(int cpu, uint16_t r[8]) {
    z80_regs_t z;
    z80_regs(cpu, &z);
    r[0] = z.pc; r[1] = z.sp; r[2] = z.af; r[3] = z.bc;
    r[4] = z.de; r[5] = z.hl; r[6] = z.ix; r[7] = z.iy;
}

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
// Every timer MAME runs for this board is here, so the scheduler cuts the
// CPUs' slices where MAME's does: the CRTC's line, display-end, cursor
// and HSYNC timers, the screen's three, the four READY timers and the
// sound manager's 50 Hz update.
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
#include "z80.c"

#define SCHED_CPUS 2
#define SCHED_RUN(d, n) z80_run(d, n)
#define SCHED_ABORT(d) z80_abort(d)
#define SCHED_DONE(d) z80_done(d)
#define SCHED_RESET(d) z80_reset(d)
#define SCHED_TIMERS 48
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

static void scr_vblank_begin(int p) {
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

static void scr_scan0(int p) {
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
#define CCLK_AS 1628001628001LL         // HZ_TO_ATTOSECONDS(9.828 MHz / 16)
static inline sched_time_t cclks(uint32_t n) { return (sched_time_t)n * CCLK_AS; }

static struct {
    uint8_t addr;
    uint8_t htotal, hdisp, hsync_pos, sync_width, vtotal, vadj, vdisp, vsync_pos, mode, max_ras, cur_start, cur_end;
    uint16_t disp_start, cursor_addr;
    uint16_t hpix_total, vpix_total, max_vis_x, max_vis_y, hsync_on, hsync_off, vsync_on, vsync_off;
    bool valid;
    uint8_t raster, line, adjust_counter, adjust_active, vsync_ff, vsync_width_counter;
    bool line_enable;
    uint16_t line_address;
    uint8_t blink_count;
    bool cursor_state;
    bool de, hsync, vsync, cur;
    int t_line, t_de_off, t_cur_on, t_cur_off, t_hs_on, t_hs_off;
} crtc;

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
        if (!sched_timer_enabled(crtc.t_line) && crtc.valid) sched_timer_adjust(crtc.t_line, cclks(crtc.htotal + 1u), 0, SCHED_NEVER);
    }
}

static void crtc_register_w(uint8_t d) {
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
}

static uint16_t crtc_get_ma(void) {
    const uint32_t chars = (uint32_t)((uint64_t)sched_timer_elapsed(crtc.t_line) / (uint64_t)CCLK_AS);
    return (uint16_t)((crtc.line_address + chars) & 0x3fff);
}

// the HSYNC callback: docastle_tint, the sub CPU's interrupt on MA6's rise
static void dc_tint(int state) {
    if (state) {
        const uint8_t ma6 = (uint8_t)((crtc_get_ma() >> 6) & 1);
        if (ma6 && !dc.prev_ma6) sched_set_input(L_SUB_IRQ, SCHED_HOLD_LINE);
        dc.prev_ma6 = ma6;
    }
}

static void crtc_set_vsync(bool state) {
    if (crtc.vsync != state) {
        crtc.vsync = state;
        sched_set_input(L_MAIN_IRQ, state ? SCHED_ASSERT_LINE : SCHED_CLEAR_LINE);   // (and the sprite CPU's NMI)
    }
}

static void crtc_set_hsync(bool state) {
    if (crtc.hsync != state) {
        crtc.hsync = state;
        dc_tint(state);
    }
}

static bool crtc_match_line(void) {
    if (crtc.line == crtc.vdisp) crtc.line_enable = false;
    if (crtc.line == crtc.vsync_pos) {
        crtc.vsync_width_counter = 0;
        crtc.vsync_ff = 1;
        return true;
    }
    return false;
}

static bool crtc_cursor_visible(uint16_t ra, uint16_t line_addr) {     // the HD6845S's
    if (!crtc.cursor_state) return false;
    if (crtc.cursor_addr < line_addr || crtc.cursor_addr >= line_addr + crtc.hdisp) return false;
    const uint16_t start = crtc.cur_start & 0x1f, max_ras = crtc.max_ras;
    if (start > max_ras || start > crtc.cur_end) return false;
    return ra >= start && ra <= crtc.cur_end;
}

static void crtc_update_cursor_state(void) {
    const uint8_t last = crtc.blink_count;
    crtc.blink_count++;
    switch (crtc.cur_start & 0x60) {
    case 0x00: crtc.cursor_state = true; break;
    case 0x40:
        if ((last & 0x10) != (crtc.blink_count & 0x10)) crtc.cursor_state = !crtc.cursor_state;
        break;
    case 0x60:
        if ((last & 0x20) != (crtc.blink_count & 0x20)) crtc.cursor_state = !crtc.cursor_state;
        break;
    default: crtc.cursor_state = false; break;
    }
}

static void crtc_line_timer(int p) {
    (void)p;
    bool new_vsync = crtc.vsync;
    if (crtc.vsync_ff) {
        const uint8_t vw = (crtc.sync_width >> 4) & 0x0f;
        crtc.vsync_width_counter = (crtc.vsync_width_counter + 1) & 0x0f;
        if (crtc.vsync_width_counter == vw) {
            crtc.vsync_ff = 0;
            new_vsync = false;
        }
    }
    if (crtc.raster == crtc.max_ras) {
        if (crtc.line == crtc.vtotal) {
            crtc.adjust_counter = 0;
            crtc.adjust_active = 1;
        }
        crtc.raster = 0;
        crtc.line = (crtc.line + 1) & 0x7f;
        crtc.line_address = (uint16_t)((crtc.line_address + crtc.hdisp) & 0x3fff);
        if (crtc_match_line()) new_vsync = true;
    } else
        crtc.raster = (crtc.raster + 1) & 0x1f;
    if (crtc.adjust_active) {
        if (crtc.adjust_counter == crtc.vadj) {
            crtc.adjust_active = 0;
            crtc.raster = 0;
            crtc.line = 0;
            crtc.line_address = crtc.disp_start;
            crtc.line_enable = true;
            if (crtc_match_line()) new_vsync = true;
            crtc_update_cursor_state();
            scr_reset_origin();
        } else
            crtc.adjust_counter = (crtc.adjust_counter + 1) & 0x1f;
    }
    if (crtc.line_enable) {
        sched_timer_adjust(crtc.t_de_off, cclks(crtc.hdisp), 0, SCHED_NEVER);
        if (crtc_cursor_visible(crtc.raster, crtc.line_address))
            sched_timer_adjust(crtc.t_cur_on, cclks((uint32_t)(crtc.cursor_addr - crtc.line_address)), 0, SCHED_NEVER);
    }
    sched_timer_adjust(crtc.t_hs_on, cclks(crtc.hsync_pos), 0, SCHED_NEVER);
    sched_timer_adjust(crtc.t_line, cclks(crtc.htotal + 1u), 0, SCHED_NEVER);
    crtc_set_vsync(new_vsync);
    crtc.de = crtc.line_enable;         // (set_de: nothing listens, and the HD6845S has no transparent update)
}

static void crtc_de_off(int p) { (void)p; crtc.de = false; }
static void crtc_cur_on(int p) {
    (void)p;
    crtc.cur = true;
    sched_timer_adjust(crtc.t_cur_off, cclks(1), 0, SCHED_NEVER);
}
static void crtc_cur_off(int p) { (void)p; crtc.cur = false; }
static void crtc_hs_on(int p) {
    (void)p;
    const uint8_t hw = (crtc.sync_width & 0x0f) ? (crtc.sync_width & 0x0f) : 0x10;
    crtc_set_hsync(true);
    sched_timer_adjust(crtc.t_hs_off, cclks(hw), 0, SCHED_NEVER);
}
static void crtc_hs_off(int p) { (void)p; crtc_set_hsync(false); }

static void crtc_start(void) {
    memset(&crtc, 0, sizeof crtc);
    crtc.t_line = sched_timer_alloc(crtc_line_timer);
    crtc.t_de_off = sched_timer_alloc(crtc_de_off);
    crtc.t_cur_on = sched_timer_alloc(crtc_cur_on);
    crtc.t_cur_off = sched_timer_alloc(crtc_cur_off);
    crtc.t_hs_on = sched_timer_alloc(crtc_hs_on);
    crtc.t_hs_off = sched_timer_alloc(crtc_hs_off);
    crtc.htotal = 0xff;
    crtc.max_ras = 0x1f;
    crtc.vtotal = 0x7f;
    crtc.hsync_pos = 1;
    crtc.sync_width = 1;
}

static void crtc_reset(void) {
    // the outputs low: HSYNC (docastle_tint(0) does nothing) and VSYNC (the
    // main CPU's IRQ0 cleared, through the event queue)
    sched_set_input(L_MAIN_IRQ, SCHED_CLEAR_LINE);
    if (!sched_timer_enabled(crtc.t_line) && crtc.valid) sched_timer_adjust(crtc.t_line, cclks(crtc.htotal + 1u), 0, SCHED_NEVER);
    crtc.cursor_addr = 0;
    crtc.line_address = 0;
    crtc.addr = 0;
}

// ---- the SN76489As' READY, through the input merger to the sub CPU's WAIT ----------------
static int8_t sn_ready[4];
static uint32_t merger_state;
static int t_ready[4], t_sound;

static void merger_update(int param) {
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

static void sn_delayed_ready(int chip) { sn_set_ready(chip, 1); }
static void sound_update(int p) { (void)p; }   // (the sound manager's 50 Hz update: a slice's end, nothing more)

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
#ifdef DC_TAPS
        dc_on_tap(1, a, d);
#endif
        dc.latch = d;
        sched_perfect_quantum(SCHED_USEC(100));
        sched_set_input(L_MAIN_WAIT, SCHED_ASSERT_LINE);
    } else if (a == 0xe000) {           // subcpu_nmi_w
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
        sched_set_input(L_MAIN_WAIT, SCHED_CLEAR_LINE);
        return dc.latch;
    }
    if ((a & 0xff78) == 0xc000) return inputs_flipscreen_r(a & 0x87);
    return 0;
}

static void sub_wr(uint16_t a, uint8_t d) {
    if ((a & 0xf800) == 0xa000) {       // sub_to_main_w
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
static void set_main_wait(int s) { z80_set_wait(MAIN, s); }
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
    dc.prev_ma6 = 0;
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

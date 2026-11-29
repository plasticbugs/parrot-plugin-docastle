// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart contributors
//
// dcboard.h -- the Mr. Do's Castle board (Universal, 1983) as MAME 0.288's
// docastle driver runs it (src/mame/universal/docastle.cpp, by Brad Oliver
// and others): the main and sub Z80s at 4 MHz with the latch between them,
// the HD6845S CRTC that makes the interrupts, the screen's VBLANK, the two
// TMS1025 input chips, and the four SN76489As' writes and READY lines. The
// sprite CPU is left out: nothing it does reaches the other two.
//
// Built on src/dcz80 (lib/z80 with the WAIT line and retried reads) and
// lib/sched, so the CPUs run the same cycles as MAME's, in the same slices.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DC_HZ 4000000u                  // each CPU's clock
#define DC_SN_RATE 2000000u             // the SN76489As' stream rate (clock / 2)

// the board's RAM, as the CPUs see it
typedef struct {
    uint8_t main_ram[0x1800];           // main 8000-97ff
    uint8_t sprite_ram[0x200];          // main 9800-99ff (write only)
    uint8_t video_ram[0x400];           // main b000-b3ff (and b800-bbff)
    uint8_t colour_ram[0x400];          // main b400-b7ff (and bc00-bfff)
    uint8_t sub_ram[0x800];             // sub 8000-87ff
    uint8_t latch;                      // m_shared_latch
    bool main_wait;                     // m_maincpu_wait (a read's first try made)
    bool flip;                          // flip_screen (the LS273's A7)
} dc_ram_t;
extern dc_ram_t dc;

// the inputs, active low as the board reads them (MAME's ports)
typedef struct {
    uint8_t joys, buttons, system, dsw1, dsw2;
} dc_inputs_t;
extern dc_inputs_t dc_in;
// The EXTRA letters the player up has, in main RAM: E 0x80, X 0x40, T 0x20,
// R 0x10, A 0x08 (the ROM's 4605 sets one, 24A2 draws the flags from it,
// and the players' turns swap it). After the fifth, the game shows all five
// for about a second, then (its HUD down) the EXTRA scene, clears it, and
// gives the extra life.
#define DC_EXTRA 0x811a
#define DC_DSW1_DEFAULT 0xdf            // easy, rack test off, bonus credit, extra easy, upright, 3 lives
#define DC_DSW2_DEFAULT 0xff            // 1 coin 1 credit, both slots

// power on and the machine's reset: main_rom 32 KB (0000-7fff), sub_rom
// 16 KB (0000-3fff), kept as pointers
void dc_power_on(const uint8_t *main_rom, const uint8_t *sub_rom);
// run until the base time reaches tick / hz seconds from power on
void dc_run_to(uint64_t tick, uint32_t hz);
// the board's time in the main CPU's cycles (the base time)
uint64_t dc_time(void);
// frames: VBLANKs since power on
extern uint32_t dc_frames;

// ---- what the board calls (the plugin, or the Mac host, defines them) --------------------
// at each VBLANK start, where MAME's frame_done runs
void dc_on_vblank(void);
// a write to SN76489A `chip` (0-3), at stream sample `tick` (DC_SN_RATE,
// from power on): the chip takes it from that sample on
void dc_on_sn(int chip, uint8_t data, uint64_t tick);

// ---- for the Mac tests --------------------------------------------------------------------
#ifndef Z80_NO_TRACE
extern void (*dc_trace[2])(void);       // before each instruction of CPU 0 (main) or 1 (sub)
#endif
#ifdef DC_TAPS
// every write the compare's description taps: 0 the SN76489As (sub e000-efff),
// 1 the latch from the main CPU, 2 from the sub CPU
void dc_on_tap(int tap, uint16_t addr, uint8_t data);
#endif
int64_t dc_now_as(uint32_t *seconds);   // the machine time: seconds and attoseconds
void dc_regs(int cpu, uint16_t r[8]);   // PC SP AF BC DE HL IX IY

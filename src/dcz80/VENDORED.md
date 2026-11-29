# src/dcz80

The kit's `lib/z80` (kit b326360), MAME 0.288's Z80 in C, with two things
it leaves out that this board needs. Both are as MAME 0.288's `z80.cpp`
and `z80make.py` have them.

- The WAIT line (`z80_set_wait`, `z80_waiting`). While it's held, a
  timeslice runs no instruction and counts as run, as MAME's
  `execute_run` does (`m_icount = 0`). The sub CPU's WAIT comes from the
  SN76489As' READY through the input merger, and the main CPU's from the
  latch.
- A data read made again (`z80_retry_access`, MAME's `retry_access`).
  The main CPU's read of the latch, when the sub CPU hasn't had it yet,
  ends the slice and is made again when the CPU next runs. `z80gen.py`
  gives each data read a step of its own to start from, and `z80_ops.h`
  is made again from it.

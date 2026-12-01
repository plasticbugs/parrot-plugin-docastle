# What in this repository came from elsewhere

The plugin's code is BSD 3-Clause (`LICENSE`), as MAME's is: its board,
sound and picture are MAME 0.288's in C. The plugin template it started
from (its build files, `lib/`, `test/`, `tools/`, `docs/` and workflows)
and the copy of the cart's SDK in `sdk/` are by the Parrot Cart
contributors, under the MIT license below. These parts came from other
projects and keep their original licenses:

| Where | What | License |
|---|---|---|
| `src/dcboard.c`, `src/dcboard.h` | MAME 0.288's docastle driver (`src/mame/universal/docastle.cpp`: Brad Oliver, Nicola Salmoria and others), its HD6845S (`src/devices/video/mc6845.cpp`: Zsolt Vasvari, Couriersud), the screen's VBLANK timing (`src/emu/screen.cpp`: Aaron Giles), the TMS1025 (`src/devices/machine/tms1024.cpp`: hap), the input merger (`src/devices/machine/input_merger.cpp`: Dirk Best) and the SN76489A's READY line, in C | BSD 3-Clause |
| `src/dcsound.c`, `src/dcsound.h`, `src/dcnoise.h` | MAME 0.288's SN76489A (`src/devices/sound/sn76496.cpp`: Nicola Salmoria and others), in C; `dcnoise.h` is its noise register's shifts, made by `test/dc/mknoise.py` | BSD 3-Clause |
| `src/dcvideo.c`, `src/dcvideo.h` | MAME 0.288's docastle picture (`docastle.cpp`'s tiles, palette, sprites and screen update: Brad Oliver and others), with drawgfx's priority mask (`src/emu/drawgfx.cpp`: Nicola Salmoria, Aaron Giles), in C | BSD 3-Clause |
| `src/dcz80/` | the kit's `lib/z80` (MAME 0.288's Z80: Juergen Buchmueller, Andrei I. Holub) with the WAIT line and a read made again, as MAME's has them (`src/dcz80/VENDORED.md`) | BSD 3-Clause (`src/dcz80/LICENSE`) |
| `sdk/firmware/revc/sdk/tinyusb/` | [TinyUSB](https://github.com/hathach/tinyusb) (Ha Thach and contributors), with the cart's fixes, listed in its `VENDORED.md` | MIT (`sdk/firmware/revc/sdk/tinyusb/LICENSE`) |
| `sdk/firmware/revc/sdk/xinput.c`, `xinput.h` and the Xbox pads' driver in `cvpad.c` | ported from [OGX-Mini](https://github.com/wiredopposite/OGX-Mini)'s wired host drivers (Copyright (c) 2024 wiredOpposite, (c) 2024 OpenStickCommunity, (c) 2021 Jason Skuby, (c) 2020 Ryan Wendland), in C | MIT (in `xinput.c`) |
| `sdk/firmware/revc/midihello/tinyusb_fix/hub.c` | TinyUSB 0.18's hub driver with one fix (used only when a plugin builds against the pico-sdk's TinyUSB) | MIT (its header) |
| `sim/third_party/rtmidi/` | [RtMidi](https://github.com/thestk/rtmidi) 6.1.0 (Gary P. Scavone and contributors), unchanged, listed in its `VENDORED.md`: the simulator's MIDI ports | MIT-style (`sim/third_party/rtmidi/LICENSE`) |
| `lua/vendor/lua-5.4.8/` | [Lua](https://www.lua.org) 5.4.8 (Roberto Ierusalimschy, Luiz Henrique de Figueiredo and Waldemar Celes, PUC-Rio), with two lines of `luaconf.h` changed, listed in its `VENDORED.md`: the Lua plugin's language | MIT (`lua/vendor/lua-5.4.8/LICENSE`) |
| `lib/z80/` | the Z80, from [MAME](https://github.com/mamedev/mame) 0.288's `src/devices/cpu/z80` (`z80.cpp`, `z80.h`, `z80.lst`; Juergen Buchmueller, Andrei I. Holub), in C | BSD 3-Clause (`lib/z80/LICENSE`) |
| `lib/sched/` | MAME 0.288's scheduler, from `src/emu/schedule.cpp` and `src/emu/diexec.cpp` (Aaron Giles), in C | BSD 3-Clause (`lib/sched/LICENSE`) |
| `lib/mcs48/` | the 8035 (MCS-48), from MAME 0.288's `src/devices/cpu/mcs48/mcs48.cpp` (Dan Boris, Mirko Buffoni, Aaron Giles, Couriersud), in C | BSD 3-Clause (`lib/mcs48/LICENSE`) |
| `lib/sp0250/` | the SP0250 speech chip, from MAME 0.288's `src/devices/sound/sp0250.cpp` (Olivier Galibert), in C | BSD 3-Clause (`lib/sp0250/LICENSE`) |
| `lib/ay8910/` | the AY-3-8910 and YM2149, from MAME 0.288's `src/devices/sound/ay8910.cpp` (Couriersud), in C | BSD 3-Clause (`lib/ay8910/LICENSE`) |
| `lib/wsg/` | Namco's wavetable sound chips (the 3-voice WSG, the 15XX and the CUS30), from MAME 0.288's `src/devices/sound/namco.cpp` (Nicola Salmoria, Aaron Giles), in C | BSD 3-Clause (`lib/wsg/LICENSE`) |
| `lib/resnet/` | the resistor-network colour weights, from MAME 0.288's `src/emu/video/resnet.cpp` and `resnet.h` (Couriersud), in C | BSD 3-Clause (`lib/resnet/LICENSE`) |
| `lib/m6809/` | the 6809, from MAME 0.288's `src/devices/cpu/m6809` (`m6809.cpp`, `m6809.h`, `m6809inl.h`, `base6x09.lst`, `m6809.lst`; Nathan Woods), in C | BSD 3-Clause (`lib/m6809/LICENSE`) |
| `lib/m6800/` | the 6800, 6802 and 6808, from MAME 0.288's `src/devices/cpu/m6800` (`m6800.cpp`, `m6800.h`, `6800ops.hxx`; Aaron Giles), in C | BSD 3-Clause (`lib/m6800/LICENSE`) |
| `lib/nescv/` | the NES plugin's picture encoder, from [parrot-plugin-nes](https://github.com/plasticbugs/parrot-plugin-nes) (dfd06f5, the Parrot Cart contributors), with the Neo Geo Pocket Color plugin's additions (a band over some columns, `NESCV_FAST_KEYS`, pixels that are colours already) | LGPL 2.1 (`lib/nescv/LICENSE`) |
| `cmake/pico_sdk_import.cmake` | from the [Raspberry Pi Pico SDK](https://github.com/raspberrypi/pico-sdk) | BSD 3-Clause |
| `tools/licenses/GPL-2.0.txt`, `GPL-3.0.txt`, `LGPL-2.1.txt` | the GNU licenses, as the [Free Software Foundation](https://www.gnu.org/licenses/) publishes them | verbatim copies, as each text allows |
| `tools/licenses/Apache-2.0.txt` | the Apache License 2.0, as the [Apache Software Foundation](https://www.apache.org/licenses/) publishes it | verbatim copy |

A plugin built with one of `lib/`'s MAME cores contains MAME's code, so
credit MAME and the core's copyright holders in its README. A plugin
built with `lib/nescv/` contains LGPL code: credit it, and link to the
plugin's source as `docs/release-checklist.md` says. A built
plugin also contains the Raspberry Pi Pico SDK's runtime (BSD
3-Clause) and, if it uses USB, TinyUSB (MIT). Say so in your plugin's
credits (`docs/release-checklist.md`). A plugin written in Lua (`docs/lua.md`)
also contains Lua (MIT).

The 8x8 screen font's letter shapes come from the 1982 arcade game Mr. Do!

## The plugin template's license

```
MIT License

Copyright (c) 2026 Parrot Cart contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

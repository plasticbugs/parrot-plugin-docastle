# Mr. Do's Castle

Universal's 1983 arcade game, played from your own MAME ROM set.

## Controls

- Stick or d-pad: move. The stick has four ways, as on the arcade's.
- Either fire button: the hammer (any face button on a USB pad)
- Keypad \* or #: a coin (the pad's minus button)
- Keypad 1: start a one-player game (the pad's plus button)
- Keypad 2: start a two-player game
- Keypad 3: the settings page (the pad's Home button)
- Either controller plays. In a two-player game the players take turns, as on the upright cabinet.
- RESET, or both fire buttons and \* held for 2 seconds: back to the cart's menu

The settings page has the arcade's DIP switches: the difficulty, how hard EXTRA is, the lives, a credit for the diamond, and the coins. A change starts the game again and is kept in `docastle.dip` next to the set, with cart firmware 1.14 or later.

## What it needs

- The docastle set from MAME 0.288 (Mr. Do's Castle, set 1), as `docastle.zip` or its 11 files. It can go anywhere on the card. The cart looks for `/ARCADE/docastle.zip` first. If it isn't there, the cart asks you to pick it the first time and remembers where it is. For loose files, pick any one of them. The screen says which file is missing. Cart firmware older than 1.11 looks only in `/ARCADE` and `/DOCASTLE`.
- The plugin goes in `/PLUGINS/ARCADE` with the other arcade games.
- It runs the cart at 150 MHz.
- For a USB game pad, a powered USB hub between it and the cart.

## The picture

The arcade's screen stands up, so the play field sits on the left at its full width, squeezed a little to fit the TV's height. The scores, EXTRA, lives and scene number are in a column on the right at full size. The top of the sky above the castle isn't shown.

## Credits

- MAME 0.288: the docastle driver (Brad Oliver, Nicola Salmoria and others), the HD6845S, the SN76489A, the TMS1025, the input merger, the screen's timing, the Z80 (Juergen Buchmueller, Andrei I. Holub) and the scheduler (Aaron Giles), BSD 3-Clause: <https://github.com/mamedev/mame>
- Parrot Cart plugin template and SDK, by the Parrot Cart contributors, MIT: <https://github.com/plasticbugs/parrot-plugin-template>
- TinyUSB, by Ha Thach and contributors, MIT: <https://github.com/hathach/tinyusb>
- OGX-Mini's Xbox pad drivers, by wiredOpposite, OpenStickCommunity, Jason Skuby and Ryan Wendland, MIT: <https://github.com/wiredopposite/OGX-Mini>
- Raspberry Pi Pico SDK, BSD 3-Clause: <https://github.com/raspberrypi/pico-sdk>

Mr. Do's Castle is a trademark of its owner. This plugin isn't made or approved by them. It has none of the game's ROMs and needs your own.

## License

BSD 3-Clause. See LICENSE, and THIRD-PARTY.md for the parts from other projects.

Source: <https://github.com/plasticbugs/parrot-plugin-docastle>

## How it works

The board is MAME 0.288's docastle driver in C: the main and sub Z80s at 4 MHz with the latch between them, the HD6845S's interrupts, the two TMS1025 input chips and the four SN76489As (`src/dcboard.c`, `src/dcsound.c`). It runs on the kit's `lib/sched` with the timers MAME has, so both CPUs take the same turns as in MAME. The sprite CPU, MAME's third Z80, is left out, since nothing it does reaches the other two.

Each list runs the board for the list's time (`src/dcgame.c`), draws the picture from the last VBLANK (`src/dcpic.c`) and makes the sound as samples. Only the parts of the TV picture that changed are made again.

The arcade draws its scores, lives and scene number in tiles at the play field's edges, which the plugin finds by their places and codes and moves to the column on the right, with the castle's wall in their places. The arcade shows EXTRA as flags above the castle, in the part of the sky that's cut, so the column shows it from the board's RAM instead (`$811A`, the letters the player up has).

The characters (the board's sprite entries 100 to 127: Mr. Do, his hammer, the unicorns and the letter monsters) are the console's 16x16 sprites (the kit's `lib/arcade`). Each is scaled by itself to 16 x 15 and takes its most common colour. Its other colours go into the picture under it. A character whose second colour is far from its first (Mr. Do's white, a letter monster's yellow, but not a unicorn's lighter red) gets a second sprite for it where the line has room. No more than 4 go on a TV line: Mr. Do first, then those that had sprites in the last picture, then the board's order. A character with no room is drawn into the picture.

The menu's note reads like `DOCASTLE 60/s 0 late 12.3ms`: the pictures made in the last second, the lists the console had to run again, and the longest list's work.

## Building

```sh
cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
ninja -C build
```

That makes `build/DOCASTLE.CVP`, which runs the cart at 150 MHz. `-DDC_CLOCK=200` builds one for 200 MHz, to compare. That one keeps up in busy scenes too, but on a console without the Super Game Module its picture is less steady.

## Testing

The tests read your own `docastle.zip` from `DC_ROMS`. Nothing from the set is in this repository. `test/run.sh docastle-game` plays it from `/DOCASTLE` on a card image, `docastle-need` reads it where the menu found it, in a folder of its own, and `docastle-wrong` gives the plugin a zip that isn't Mr. Do's Castle's set.

- `sh test/dc/compare.sh random 1 7200` runs the board model and MAME (headless) on the same two minutes of play and compares them frame by frame: both CPUs' registers and RAM, the sprite, video and colour RAM, every write to the latch and the sound chips with its time, and a picture a second. `sweep` instead of `random 1` is a busier game, and `DC_PLAYERS=2` makes a two-player one. `DC_DSW="5e ff"` sets the DIP switches in both.
- `sh test/dips.sh` tests the settings page: the board started again with new switches against one powered on with them (`test/dc/restart.c`), then the plugin on the kit's model with a card as the menu leaves it, the same card again, and cards with no `docastle.dip`, each checked in MAME's real kernel too when `MAME_ROMPATH` has the ColecoVision BIOS.
- `test/dc/build.sh` builds the model alone (`test/dc/dchost.c`). Its `-tvcheck 1` checks every frame's TV picture, made a piece at a time, against the board's whole picture without the characters made sprites (but for their other colours), each sprite's pattern, colour and place against the character scaled by itself, and that no line has more than 4. `-sprites 0` puts all the characters in the picture.
- `test/bench.c` times the lists on the kit's model of the cart's M33 (`tools/armcount`). Its header has the commands. Built for the computer, it also runs each list on a model of the console's VDP and checks that it holds what the plugin thinks it does.
- `test/dc/mknoise.py` makes `src/dcnoise.h`, the sound's table for a silent noise channel.

Set `TMPDIR` to a folder of your own first. The kit's `docs/testing.md` has the console tests.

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

The arcade's screen stands up, so the play field sits on the left at its full width, squeezed a little to fit the TV's height. The scores, EXTRA, lives and scene number are in a column on the right at their own size. The top of the sky above the castle isn't shown.

Mr. Do and the monsters are the console's sprites, so their colours don't run into the walls. The console shows four sprites on a line, so when more share a floor, the extra ones are drawn into the picture.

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

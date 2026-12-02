Your MAME set can go anywhere on the card. The cart asks for it the first time if it isn't in `/ARCADE`, and remembers where it is (cart firmware 1.11).

Works with more USB pads: Xbox 360, Xbox One and Series pads, and the Logitech F310 in either mode. Fixes pads that were found but never sent their buttons.

Fixes the full-screen flashes and most of the stray lines on consoles without the Super Game Module.

- Mr. Do's Castle from your own MAME 0.288 set. Put `docastle.zip` in `/DOCASTLE` on the card and the plugin in `/PLUGINS/ARCADE`.
- The board runs as MAME runs it, with its four sound chips. One or two players take turns, with the console's controllers or a USB pad on a powered hub.
- The play field is on the left at the arcade's full width, squeezed a little to fit the TV. The scores, EXTRA, lives and scene number are in a column on the right.
- Mr. Do and the monsters are the console's sprites. When more than four share a line, the rest are drawn into the picture.
- The picture changes up to 60 times a second, and fewer in busy play.

It's made with MAME 0.288's docastle driver and chips (BSD 3-Clause), the Parrot Cart plugin template and SDK (MIT), TinyUSB (MIT) and the Raspberry Pi Pico SDK (BSD 3-Clause). The README and THIRD-PARTY.md have the full credits. The plugin has no ROMs in it.

Source: https://github.com/plasticbugs/parrot-plugin-docastle/tree/v0.1.7

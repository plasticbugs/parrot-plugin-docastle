# Mr. Do's Castle: Universal's 1983 arcade game Mr. Do's Castle, played from your own MAME ROM set.
#
#   cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
#   ninja -C build                     -> build/DOCASTLE.CVP
#
# and copy the .CVP into the card's /PLUGINS folder (docs/getting-started.md).
# Made by tools/new-plugin.py.
cmake_minimum_required(VERSION 3.13)
include(cmake/parrotcart.cmake)
project(mr_do_s_castle C CXX ASM)
parrotcart_init()

# The same source makes the same file, whenever and wherever it's built (your
# Mac today, GitHub's release build tomorrow): __DATE__ and __TIME__ come from
# SOURCE_DATE_EPOCH, fixed here (2026-11-29).
set(BUILD_EPOCH 1795910400)
set(CMAKE_C_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})
set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})

add_executable(mr_do_s_castle src/main.c src/dcgame.c src/dcroms.c src/dcvideo.c
    src/dcboard.c src/dcsound.c src/dcpic.c src/dcdips.c
    ${PARROTCART_DIR}/lib/arcade/arclist.c ${PARROTCART_DIR}/lib/arcade/arcdac.c
    ${PARROTCART_DIR}/lib/arcade/arcscreen.c ${PARROTCART_DIR}/lib/arcade/arcroms.c
    ${PARROTCART_DIR}/lib/scalen/scalen.c ${PARROTCART_SDK}/sdk/swzip.c)
target_include_directories(mr_do_s_castle PRIVATE src src/dcz80)
target_compile_definitions(mr_do_s_castle PRIVATE Z80_NO_TRACE=1 Z80_COMPACT=1)   # (Z80_COMPACT: 15 KB less, 2% slower; lib/z80/README.md)
# The play field on the TV (src/dcpic.h): DC_TOP lines cut off the top of
# the arcade's picture, then DC_SKY lines (the sky) made half as tall.
set(DC_TOP 24 CACHE STRING "lines cut off the top of the play field (0, 16 or 24)")
set(DC_SKY 0 CACHE STRING "lines of sky made half as tall (even; 0: none)")
target_compile_definitions(mr_do_s_castle PRIVATE DCP_FIELD_Y0=${DC_TOP} DCP_SKY=${DC_SKY})
# the board, its sound and the picture as an emulator's files are built
# (porting.md, "Memory and the build")
set_source_files_properties(src/dcboard.c src/dcsound.c src/dcpic.c PROPERTIES COMPILE_OPTIONS "-O3;-fno-data-sections")
# a list a frame from the frame kernel, back to back with samples, reading
# the console's controller 2 too (cvf_input2)
parrotcart_frames(mr_do_s_castle CONTROLLER2 BACK_TO_BACK)

# The features (docs/features.md). Each one links its code, sets up the
# USB port with only what it needs, and puts its flag in the .CVP's USES:
#   PADS KEYBOARD MOUSE MIDI_IN   the USB port as a host, through a powered hub
#   MIDI_OUT                      the USB port as a MIDI device, on a computer
#   PSRAM                         the 8 MB PSRAM
#   CARD                          the card: files and saves (a plugin with
#                                 OPENS needs it to read its file)
# To add one later, add its word here and its code to src/main.c.
cvcart_features(mr_do_s_castle PADS CARD)
# The USB code at -Os: with the USB pad fix (TinyUSB's RP2 host driver polls
# every interrupt endpoint in software, and the Xbox pads) the plugin no
# longer fit below the launch block at -O3. Only core 0 runs it.
file(GLOB_RECURSE usb_os ${PICO_TINYUSB_PATH}/src/*.c)
foreach(f cvpad.c swpro.c hidpad.c xinput.c cvusb.c)
    list(APPEND usb_os ${PARROTCART_SDK}/sdk/${f})
endforeach()
set_property(SOURCE ${usb_os} APPEND PROPERTY COMPILE_OPTIONS -Os)

# The plugin (docs/plugin-rules.md): the ID is yours for good; the version
# is the release's tag without its v. It runs the cart at 150 MHz: on a
# console without the Super Game Module, the picture is steadier there than
# at 200 (the SDK's CLOCK.md). At 150 a list takes 16.3 ms of its 16.77 on
# armcount's model (test/bench.c, lists 300 to 900) and 8 of the 600 are
# late; at 200 it takes 12.2 ms, the longest 17.8, none late.
# -DDC_CLOCK=200 builds the 200 MHz one, to compare.
set(DC_CLOCK 150 CACHE STRING "the plugin's clock, MHz (150 or 200)")
cvcart_plugin(mr_do_s_castle ID parrotcart.docastle NAME "Mr. Do's Castle" VERSION 0.1.9 BY "Parrot Cart"
              ICON src/icon.txt README CART-README.md FILE DOCASTLE.CVP
              NEEDS /ARCADE/docastle.zip USES dips CLOCK ${DC_CLOCK})

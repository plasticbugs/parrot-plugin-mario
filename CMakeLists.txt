# Mario Bros.: the 1983 arcade game, from your own MAME ROM set.
#
#   cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
#   ninja -C build                     -> build/MARIO.CVP
#
# and copy the .CVP into the card's /PLUGINS folder (docs/getting-started.md).
# Made by tools/new-plugin.py.
cmake_minimum_required(VERSION 3.13)
include(cmake/parrotcart.cmake)
project(mario_bros C CXX ASM)
parrotcart_init()

# The same source makes the same file, whenever and wherever it's built (your
# Mac today, GitHub's release build tomorrow): __DATE__ and __TIME__ come from
# SOURCE_DATE_EPOCH, fixed here (2026-11-28).
set(BUILD_EPOCH 1795824000)
set(CMAKE_C_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})
set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})

add_executable(mario_bros src/main.c src/mb.c src/mbroms.c src/mbsound.c src/mbtms.c)
target_include_directories(mario_bros PRIVATE src ${PARROTCART_DIR}/lib/arcade ${PARROTCART_DIR}/lib/scalen)
target_sources(mario_bros PRIVATE
    ${PARROTCART_DIR}/lib/arcade/arclist.c ${PARROTCART_DIR}/lib/arcade/arcdac.c
    ${PARROTCART_DIR}/lib/arcade/arcscreen.c ${PARROTCART_DIR}/lib/arcade/arcroms.c
    ${PARROTCART_DIR}/lib/scalen/scalen.c ${PARROTCART_DIR}/lib/scalen/scfit.c
    ${PARROTCART_DIR}/lib/dips/dips.c ${PARROTCART_DIR}/lib/dips/dipscard.c
    ${PARROTCART_SDK}/sdk/swzip.c)
# The board (its Z80, MCU and scheduler are #included in mb.c), its sound
# and its picture: fast, and each file's variables from one base address
# (references/porting.md, "Memory and the build")
set_source_files_properties(src/mb.c src/mbsound.c src/mbtms.c PROPERTIES COMPILE_OPTIONS "-O3;-fno-data-sections")
# the Z80 core 15 KB smaller for 2% of its speed (lib/z80/README.md): the RAM is short
target_compile_definitions(mario_bros PRIVATE Z80_NO_TRACE Z80_COMPACT=1)
# lists back to back, with samples (lib/arcade), reading controller 2 too (cvf_input2)
parrotcart_frames(mario_bros CONTROLLER2 BACK_TO_BACK)

# The features (docs/features.md). Each one links its code, sets up the
# USB port with only what it needs, and puts its flag in the .CVP's USES:
#   PADS KEYBOARD MOUSE MIDI_IN   the USB port as a host, through a powered hub
#   MIDI_OUT                      the USB port as a MIDI device, on a computer
#   PSRAM                         the 8 MB PSRAM
#   CARD                          the card: files and saves (a plugin with
#                                 OPENS needs it to read its file)
# To add one later, add its word here and its code to src/main.c.
cvcart_features(mario_bros PADS CARD)
# The USB code at -Os, as the kit builds it now (its CVUSB_OPTIMIZE): only
# core 0 runs it, from a 1 ms timer, and at -O3 it took the RAM the
# settings page needs.
file(GLOB_RECURSE usb_os ${PICO_TINYUSB_PATH}/src/*.c)
foreach(f cvpad.c swpro.c hidpad.c xinput.c cvusb.c)
    list(APPEND usb_os ${PARROTCART_SDK}/sdk/${f})
endforeach()
set_property(SOURCE ${usb_os} APPEND PROPERTY COMPILE_OPTIONS -Os)
# The settings page's file (lib/dips) is made by the menu (firmware 1.14,
# USES dips below): fsro's code that makes files would take 20 KB of RAM.
set_property(SOURCE ${PARROTCART_DIR}/lib/dips/dipscard.c APPEND PROPERTY COMPILE_DEFINITIONS DIPS_NO_CREATE)

# The plugin (docs/plugin-rules.md): the ID is yours for good; the version
# is the release's tag without its v.
cvcart_plugin(mario_bros ID parrotcart.mario NAME "Mario Bros." VERSION 0.1.5 BY "Parrot Cart"
              ICON src/icon.txt README README.md FILE MARIO.CVP
              NEEDS /ARCADE/mario.zip USES dips)

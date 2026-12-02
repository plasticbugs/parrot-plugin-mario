// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 Parrot Cart
//
// Mario Bros.: the 1983 arcade game, from the user's own MAME ROM set
// (mariof, the US rev F board, as mario.zip: NEEDS /ARCADE/mario.zip,
// wherever the menu found it, or under an older menu /ARCADE, then /MARIO
// and /MARIO.ZIP).
//
// The board (src/mb.c) is MAME 0.288's mario.cpp, frame for frame: the Z80
// and its DMA, the sound MCU, the latches between them. Each list runs it
// for the list's time (lib/arcade's arcrun.h). The picture at its last
// VBLANK goes to the console 8 pixels at a time (src/mbtms.c), and its
// sound board (src/mbsound.c) gives the list's 100 samples, which go out
// through the SN76489 as a DAC (lib/arcade's arcdac.h), back to back.
//
// Keypad 3 (or a USB pad's Home) opens the settings page: the board's DIP
// switches by MAME's names (lib/dips, src/mario_dips.h: mariof's, as the
// set is), kept in mario.dip next to the set. The game stops while it's
// up. The board reads most of its switches when it starts, so a change
// starts it again.
//
// The note, once a second: "MARIO 60/s 0L 9.8ms s0 h0", pictures a
// second, the lists the console ran again because the next wasn't there in
// time, the slowest list of the second (a list has 16.8 ms), and the
// addresses the bus loop refused (cvf_bus_counts: s looked like a select,
// h like the header). Or why it stopped ("MARIO: 3 of 14 ROMs missing",
// the first on the TV).
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"

#include "arcade/arcdac.h"
#include "arcade/arclist.h"
#include "arcade/arcroms.h"
#include "arcade/arcrun.h"
#include "arcade/arcscreen.h"
#include "cvdiag.h"
#include "cvframes.h"
#include "cvinput.h"
#include "cvsd.h"
#include "cvusb.h"
#include "dips/dipsarc.h"
#include "dips/dipscard.h"
#include "font8.h"
#include "gbkernel.h"
#include "handoff.h"
#include "mario_dips.h"
#include "mb.h"
#include "mbroms.h"
#include "mbsound.h"
#include "mbtms.h"

// The sound board's samples (MAME's scale) to the DAC's. MAME's mix is
// about -17 dBFS and its walk sounds reach full scale, so the DAC's knee
// rounds those off. 2.6 brings the plugin to -25 dBFS, near an ordinary
// cartridge's -22 (tools/listlevel.py, tools/loudness.sh).
#ifndef MARIO_GAIN
#define MARIO_GAIN 2.6f
#endif
// When the lists have fallen behind their time (16,770 us each) by more
// than this, the next list makes no picture, so it's a quick one. A slow
// list now and then is fine: the SDK holds one more, and the quick ones
// after it catch up. Several slow ones in a row (the whole picture new each
// frame, as when the POW block shakes the screen) aren't.
#define MARIO_LIST_US 16770u
#define MARIO_BEHIND_US 6000u

static mb_roms_t roms;
static uint32_t pal[256];
static arc_screen_t screen;
static arc_dac_t dac;
static arc_run_t run;
static arc_coin_t coin;
static arc_late_t late;
static mb_video_t keep[2];                  // the picture's state at the VBLANKs (arcrun.h's slots)
static uint8_t list[CVF_LIST_MAX];
static fs_t fs;
static dips_t dips;                         // the settings page, and the board's switches
static char dips_dir[FS_LNAME];
static const char *dips_where;              // the set's folder: mario.dip goes there
static uint8_t sector[512];
static bool page_closed;                    // the note's counts start again
static bool first;                          // the next picture is drawn whole
static uint64_t t0_q16;                     // the sound's time at the board's start

// ---- the console ---------------------------------------------------------------------
// between the card's sectors: the console is served all along
static void tick(void) {
    cvf_task(time_us_32());
    cvusb_task();
}

static void send(size_t n) {
    while (!cvf_publish(list, n)) tick();
    arc_late_published(&late);
    tick();
}

// ---- a message, when the game can't start ------------------------------------------------
// rows of text, drawn 8 pixels at a time (there's no RAM for a canvas)
// (26 characters to a line: the TV cuts the edges)
static void __attribute__((noreturn)) stop(const char *l1, const char *l2, const char *l3, const char *l4,
                                           const char *note) {
    const char *rows[24] = {0};
    uint8_t colour[24] = {0};
    rows[3] = "MARIO BROS.", colour[3] = 11;
    rows[6] = l1, colour[6] = 15;
    rows[7] = l2, colour[7] = 15;
    rows[9] = l3, colour[9] = 14;
    rows[10] = l4, colour[10] = 14;
    rows[20] = "RESET: BACK TO THE MENU", colour[20] = 14;
    arc_screen_init(&screen);
    for (int row = 0; row < 24; row++) {
        const char *t = rows[row];
        const int n = t ? (int)strlen(t) : 0;
        for (int r = 0; r < 8; r++)
            for (int cx = 0; cx < 32; cx++) {
                uint8_t c[8];
                const int k = cx - 3;               // three columns in from the left
                const int ch = k >= 0 && k < n ? (t[k] >= 32 && t[k] < 96 ? t[k] : '?') : ' ';
                for (int i = 0; i < 8; i++) c[i] = (font8[ch - 32][r] >> (7 - i) & 1) ? colour[row] : ARC_BLACK;
                arc_screen_span(&screen, (unsigned)(row * 256 + cx * 8 + r), c);
            }
        arc_screen_band(&screen, (unsigned)row);
    }
    arc_screen_done(&screen);
    cvf_note(note);
    uint8_t psg[10];
    const int np = arc_dac_silence(&dac, psg);
    for (;;) send(arc_screen_plain_list(&screen, list, psg, np));
}

// ---- the ROMs ------------------------------------------------------------------------------
static void load_roms(void) {
    if (!cvsd_card_in() || !cvsd_init() || fs_mount(&fs, cvsd_read) != FS_OK)
        stop("NO CARD, OR NOTHING", "ON IT THAT CAN BE READ.", "", "", "MARIO: no card");
    arc_rom_t files[MB_NROMS];
    mb_rom_list(&roms, files);
    // the zip's pieces in the screen's copies of video RAM (24 KB), which
    // aren't in use yet (arc_screen_init after)
    uint8_t *buf = (uint8_t *)&screen;
    const uint32_t room = (uint32_t)offsetof(arc_screen_t, names_done);
    bool menu;
    const uint32_t found = arc_roms_need(&fs, 0, CVPLUGIN_NEED0, "/MARIO", "/MARIO.ZIP", files, MB_NROMS, buf, room,
                                         tick, &menu);
    arc_screen_init(&screen);
    if (found != ARC_ROMS_ALL(MB_NROMS)) {
        const char *first;
        const int missing = arc_roms_missing(files, MB_NROMS, found, &first);
        static char line[40], name[40], note[64];
        snprintf(line, sizeof line, "%d OF %d FILES MISSING.", missing, MB_NROMS);
        snprintf(name, sizeof name, "FIRST: %.19s", first);
        for (char *p = name; *p; p++)
            if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
        snprintf(note, sizeof note, "MARIO: %d of %d ROMs missing", missing, MB_NROMS);   // (32 characters at most)
        if (menu) {                     // the set the menu gave: it asks for another next time
            cvsd_need_bad(0);
            stop("THAT ISN'T MARIO'S SET", "PICK IT AGAIN NEXT TIME", line, name, note);
        }
        stop("PUT MAME'S MARIO.ZIP", "IN /ARCADE ON THE CARD", line, name, note);
    }
}

// ---- the controls ---------------------------------------------------------------------
// Player 1: controller 1 and USB pad 1; player 2: controller 2 and pad 2.
// Left and right, and either fire button (a pad's face buttons) jumps.
// Keypad 1 or pad 1's plus: one player; keypad 2 or pad 2's plus: two
// players. Keypad * or #, or a pad's minus: a coin. Keypad 3 on either
// controller, or either pad's Home: the settings page, where either stick
// or d-pad picks and changes (the game uses neither up nor down).
enum { IN_RIGHT = 0x01, IN_LEFT = 0x02, IN_JUMP = 0x10, IN_START1 = 0x20, IN_START2 = 0x40, IN_COIN = 0x20 };
enum { PAGE_UP = 1, PAGE_DOWN = 2, PAGE_HOME = 4 };

static uint8_t player(uint8_t joy, uint8_t fire, int pad, int key, bool *coin_key, bool *plus, unsigned *page) {
    uint8_t v = 0;
    if (!(joy & 2)) v |= IN_RIGHT;
    if (!(joy & 8)) v |= IN_LEFT;
    if ((fire & 3) != 3) v |= IN_JUMP;
    if (!(joy & 1)) *page |= PAGE_UP;
    if (!(joy & 4)) *page |= PAGE_DOWN;
    gamepad_t p;
    *plus = false;
    if (cvusb_pad(pad, &p)) {
        const uint32_t d = cvusb_pad_dirs(&p);
        if (d & GP_RIGHT) v |= IN_RIGHT;
        if (d & GP_LEFT) v |= IN_LEFT;
        if (d & GP_UP) *page |= PAGE_UP;
        if (d & GP_DOWN) *page |= PAGE_DOWN;
        if (p.buttons & (GP_SOUTH | GP_EAST | GP_WEST | GP_NORTH)) v |= IN_JUMP;
        if (p.buttons & GP_MINUS) *coin_key = true;
        if (p.buttons & GP_HOME) *page |= PAGE_HOME;
        *plus = (p.buttons & GP_PLUS) != 0;
    }
    if ((v & (IN_RIGHT | IN_LEFT)) == (IN_RIGHT | IN_LEFT)) v &= (uint8_t)~(IN_RIGHT | IN_LEFT);   // a 2-way stick
    if (key == CVIN_STAR || key == CVIN_HASH) *coin_key = true;
    return v;
}

// the board's inputs, and the settings page's keys (dips_keys)
static unsigned controls(void) {
    uint8_t joy, fire, lines;
    bool coin_key = false, plus1, plus2;
    unsigned page = 0;
    cvf_input(&joy, &fire, &lines);
    const int key1 = cvin_decode_key(lines);
    uint8_t in0 = player(joy, fire, 0, key1, &coin_key, &plus1, &page);
    cvf_input2(&joy, &fire, &lines);
    const int key2 = cvin_decode_key(lines);
    uint8_t in1 = player(joy, fire, 1, key2, &coin_key, &plus2, &page);
    const uint8_t both = in0 | in1;
    if (key1 == 1 || key2 == 1 || plus1) in0 |= IN_START1;
    if (key1 == 2 || key2 == 2 || plus2) in0 |= IN_START2;
    if (arc_coin(&coin, coin_key)) in1 |= IN_COIN;
    mb_in0 = in0;
    mb_in1 = in1;
    return dips_keys(page & PAGE_UP, page & PAGE_DOWN, both & IN_LEFT, both & IN_RIGHT, both & IN_JUMP, key1, key2,
                     page & PAGE_HOME);
}

// ---- the board's VBLANK: keep the picture's state for the list it belongs to -----------
static void vblank(void) { mb_video(&keep[arc_run_vblank(&run, mb_now())]); }

// ---- the board, from power on, with the page's switches ----------------------------------
// (the sound's events and time start again with the board's: mbs_init after)
static void board_start(void) {
    mb_dsw = dips_port(&dips, 0, mb_dsw);
    mb_power_on(&roms);
    mbs_init();
    arc_run_start(&run, mb_now(), ARC_CYCLES_Q16(MB_Z80_HZ), 2600, 4);
    t0_q16 = (run.start * (MB_EV_HZ / MB_Z80_HZ)) << 16;
    coin = (arc_coin_t){0};
    first = true;
}

// ---- the settings page (lib/dips) ------------------------------------------------------------
// While it's up the board waits where it is, and the lists are plain ones:
// the page and silence.
static void page_open(void *ctx) {
    (void)ctx;
    dips_arc_open(&screen);
}
static void page_list(void *ctx) {
    (void)ctx;
    uint8_t psg[10];
    send(dips_arc_list(&dips, &screen, list, psg, arc_dac_silence(&dac, psg)));
}
// the page closed: a change is kept (dips_frame saved it) and the board
// starts again; nothing changed, and the game's next picture is drawn whole
static void page_back(void *ctx, bool changed) {
    (void)ctx;
    if (changed) {
        if (!dips.saved) cvf_note("MARIO: settings not saved");
        board_start();
    }
    first = true;
    arc_late_start(&late, cvf_frames(), cvf_waiting());
    page_closed = true;
}
static const dips_calls_t page = {page_open, page_list, page_back};

int main(void) {
    static const cvf_config_t cfg = {gbkernel_bin, GBKERNEL_BIN_LEN, handoff_bin, HANDOFF_BIN_LEN};
    cvf_start(&cfg);
    cvd_start();
    cvf_note("MARIO: starting");
    arc_screen_init(&screen);
    arc_dac_init(&dac);
    cvusb_start();
    load_roms();

    // the settings: mario.dip next to the set, if it's there
    fs_set_writer(&fs, cvsd_write);
    dips_init(&dips, &mariof_dips);
    dips_where = dips_folder(&fs, "/MARIO", dips_dir);
    dips_load(&dips, &fs, dips_where, sector);

    mb_palette(roms.prom, pal);
    mbt_init(pal, &roms);
    mb_vblank_hook = vblank;
    board_start();
    arc_late_start(&late, cvf_frames(), cvf_waiting());
    uint32_t pics = 0, t_note = time_us_32(), slowest = 0, behind = 0;
    static int16_t board_pcm[ARC_PCM_N], pcm[ARC_PCM_N];
    for (;;) {
        const uint32_t t_list = time_us_32();
        const unsigned keys = controls();
        if (!dips_frame(&dips, keys, &fs, dips_where, sector, &page, NULL)) {
            if (page_closed) {
                page_closed = false;
                pics = run.pictures;
                t_note = time_us_32();
                slowest = behind = 0;
            }
            continue;
        }
        mb_run_to(arc_run_next(&run));
        const int k = arc_run_picture(&run, screen.dirty || behind > MARIO_BEHIND_US);
        if (k >= 0) {
            mbt_draw(&screen, &keep[k], first);
            first = false;
        }
        mbs_render(board_pcm, ARC_PCM_N, t0_q16 + (uint64_t)run.lists * run.cycles_q16 * (MB_EV_HZ / MB_Z80_HZ));
        for (int i = 0; i < ARC_PCM_N; i++) {
            const float s = (float)board_pcm[i] * MARIO_GAIN;
            pcm[i] = (int16_t)(s > 32767.0f ? 32767 : s < -32768.0f ? -32768 : s);
        }
        const size_t n = arc_screen_pcm_list(&screen, list, arc_dac_samples(&dac, pcm, ARC_PCM_N));
        const uint32_t took = time_us_32() - t_list;
        if (took > slowest) slowest = took;
        behind = behind + took > MARIO_LIST_US ? behind + took - MARIO_LIST_US : 0;
        send(n);
        if (time_us_32() - t_note >= 1000000) {
            static char note[48];
            uint32_t unsel, early, unhdr;
            cvf_bus_counts(&unsel, &early, &unhdr);
            // (the menu shows 32 characters of the note. GCC sees that huge numbers would
            // cut it short: they don't come here)
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif
            snprintf(note, sizeof note, "MARIO %lu/s %luL %lu.%lums s%lu h%lu", (unsigned long)(run.pictures - pics),
                     (unsigned long)arc_late(&late, cvf_frames(), cvf_waiting()), (unsigned long)(slowest / 1000),
                     (unsigned long)(slowest % 1000 / 100), (unsigned long)unsel, (unsigned long)unhdr);
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
            cvf_note(note);
            pics = run.pictures;
            slowest = 0;
            t_note += 1000000;
        }
    }
}

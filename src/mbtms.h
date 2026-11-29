// SPDX-License-Identifier: BSD-3-Clause
// mbtms.h -- Mario Bros.' picture on the console. The board's 256 x 224
// pens (as src/mbvideo.c draws them, made a line at a time here) are
// squeezed to 192 lines with the score line kept at full size (lib/scalen's
// scfit), each pen made the nearest TMS9918 colour, and handed to
// lib/arcade's arcscreen 8 pixels at a time, only in the bands that changed.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "arcscreen.h"
#include "mb.h"

#define MBT_KEEP_TOP 8                      // the score line, at full size

// once, with the board's palette (mb_palette's) and ROMs
void mbt_init(const uint32_t pal[256], const mb_roms_t *roms);
// The picture of a VBLANK's video state into s. all: every band again
// (the first picture).
void mbt_draw(arc_screen_t *s, const mb_video_t *v, bool all);
// for the tests: each output line made (r, 0-191), its 256 pens before
// they become colours (NULL: none)
extern void (*mbt_line_hook)(int r, const uint8_t *line);
// each pen's TMS9918 colour
extern uint8_t mbt_colour[256];
// for the tests: the pictures, the bands made, and the pictures made whole
extern uint32_t mbt_stat_pictures, mbt_stat_bands, mbt_stat_full;

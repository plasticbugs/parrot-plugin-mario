// SPDX-License-Identifier: BSD-3-Clause
// mbtms.c -- Mario Bros.' picture on the console (mbtms.h).
//
// The board's lines are src/mbvideo.c's, made a line at a time and faster:
// the bank of tiles in use unpacked, in the order the flipped screen shows
// them, and each line's sprites 8 pixels at a time. RAM is short for the
// whole picture, so the lines that changed are worked out from the video
// state (the tiles written, the sprites that moved, a new scroll or bank),
// and only the bands of the squeezed picture that read them are made
// again, from a window of the source lines they need (lib/scalen's
// scfit_squeeze_row_win).
#include "mbtms.h"

#include <string.h>

#include "mbvideo.h"
#include "scfit.h"

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define MBT_HOT __attribute__((section(".time_critical.mbtms")))
#else
#define MBT_HOT
#endif

uint8_t mbt_colour[256];
uint32_t mbt_stat_bands, mbt_stat_pictures, mbt_stat_full;
void (*mbt_line_hook)(int r, const uint8_t *line);
// the score line's: its letters' dark blue shadow left out (black), so
// the white letters and digits stay whole with two colours to 8 pixels
static uint8_t hud_colour[256];
static const mb_roms_t *rom;
static uint8_t tiles[256 * 16];             // each tile's 8 lines of 8 pixels (2 bits each), as the screen shows them
static uint32_t spread[256];                // 4 pixels of 2 bits to 4 bytes
static int tiles_for = -1;                  // the bank and flip they were unpacked for
static mb_video_t last;                     // the video state of the last picture
static uint8_t changed[MBV_H];
static scfit_squeeze_t q;
#define WIN 12                              // scfit_squeeze_window(&q) is 11
static uint8_t win[WIN][MBV_W];
// The score line runs edge to edge. Its three groups (MARIO and his score,
// TOP and the high score, LUIGI and his) are kept whole and moved in 6
// pixels from the edges, the gaps between them 4 pixels instead of 10.
static const scfit_span_t score_groups[] = {{0, 80}, {90, 78}, {178, 78}};
static int16_t hud[MBV_W];
static uint8_t black_pen;

// this picture's sprites, in the order MAME draws them
typedef struct {
    int16_t x, y;                           // the top left, in the screen's lines (0: MAME's line 16)
    uint8_t code, flipx, flipy, color;      // color: the pens' base
} spr_t;
static spr_t spr[256];
static int nspr;

static void unpack_tiles(int bank, int flip) {
    const uint8_t *g = rom->gfx1 + bank * 0x800;
    for (unsigned code = 0; code < 256; code++)
        for (unsigned py = 0; py < 8; py++) {
            const unsigned a = code * 8 + py;
            uint16_t row = 0;
            for (unsigned i = 0; i < 8; i++) {
                const unsigned px = flip ? 7 - i : i, s = 7 - px;
                row |= (uint16_t)((((g[0x1000 + a] >> s) & 1) << 1 | ((g[a] >> s) & 1)) << (2 * i));
            }
            tiles[code * 16 + py * 2] = (uint8_t)row;
            tiles[code * 16 + py * 2 + 1] = (uint8_t)(row >> 8);
        }
    tiles_for = bank << 1 | flip;
}

void mbt_init(const uint32_t pal[256], const mb_roms_t *roms) {
    rom = roms;
    for (unsigned b = 0; b < 256; b++)
        spread[b] = (b & 3) | (b >> 2 & 3) << 8 | (b >> 4 & 3) << 16 | (b >> 6 & 3) << 24;
    // the nearest colour, but for a few picked by eye against MAME's picture
    static const uint32_t pick[][2] = {
        {0x4d4d0a, 10},                     // the POW block's dark edge: dark yellow, not dark red
    };
    for (int i = 0; i < 256; i++) {
        mbt_colour[i] = pal[i] ? arc_nearest(pal[i], 0) : ARC_BLACK;
        for (unsigned k = 0; k < sizeof pick / sizeof pick[0]; k++)
            if (pal[i] == pick[k][0]) mbt_colour[i] = (uint8_t)pick[k][1];
        hud_colour[i] = pal[i] == 0x03018a ? ARC_BLACK : mbt_colour[i];
    }
    scfit_squeeze_init(&q, MBV_H, ARC_H, MBT_KEEP_TOP, 0);
    scfit_hud_map(hud, MBV_W, score_groups, 3, 6);
    for (int i = 255; i >= 0; i--)
        if (!pal[i]) black_pen = (uint8_t)i;
    tiles_for = -1;
}

// a sprite's place and look, as mbvideo.c (MAME's draw_sprites) works them out
static spr_t sprite_of(const mb_video_t *v, const uint8_t *s) {
    const int flip = v->flip ? 0xff : 0;
    int y = (s[0] + (flip ? 0xf7 : 0xf9) + 1) & 0xff;
    int x = s[3];
    y = 240 - y;
    y ^= flip;
    x ^= flip;
    int flipx = s[1] & 0x80, flipy = s[1] & 0x40;
    if (flip) {
        y -= 14;
        x -= 7;
        flipx = !flipx;
        flipy = !flipy;
    } else {
        y += 1;
        x -= 8;
    }
    return (spr_t){(int16_t)x, (int16_t)(y - MBV_TOP), s[2], (uint8_t)!!flipx, (uint8_t)!!flipy,
                   (uint8_t)(((s[1] & 0x0f) + 16u * v->pal_bank) * 8u)};
}

static void mark(int y0, int n) {
    for (int y = y0 < 0 ? 0 : y0; y < y0 + n && y < MBV_H; y++) changed[y] = 1;
}

// the lines whose pens may differ from the last picture's
static void find_changes(const mb_video_t *v, bool all) {
    if (all || v->scroll != last.scroll || v->flip != last.flip || v->gfx_bank != last.gfx_bank ||
        v->pal_bank != last.pal_bank) {
        memset(changed, 1, sizeof changed);
        mbt_stat_full++;
        return;
    }
    memset(changed, 0, sizeof changed);
    const int colscroll = v->scroll + 17;
    for (int a = 0; a < 0x400; a++) {
        if (v->vram[a] == last.vram[a]) continue;
        // the tile's 8 lines of the map, on the screen
        for (int py = (a >> 5) * 8; py < (a >> 5) * 8 + 8; py++) {
            const int sy = (v->flip ? 255 + colscroll - py : py - colscroll) & 255;
            if (sy >= MBV_TOP && sy < MBV_TOP + MBV_H) changed[sy - MBV_TOP] = 1;
        }
    }
    for (int offs = 0; offs < 0x400; offs += 4) {
        const uint8_t *s = v->spr + offs, *o = last.spr + offs;
        if (!memcmp(s, o, 4)) continue;
        if (o[0]) mark(sprite_of(&last, o).y, 16);
        if (s[0]) mark(sprite_of(v, s).y, 16);
    }
}

// source line y (0 is MAME's visible line 16): the tiles, then the sprites
static MBT_HOT void make_line(const mb_video_t *v, int y, uint8_t *row) {
    const int sy = y + MBV_TOP, colscroll = v->scroll + 17;
    const unsigned py = (unsigned)(v->flip ? 255 - sy + colscroll : sy + colscroll) & 255;
    const uint8_t *names = v->vram + (py >> 3) * 32;
    const unsigned pal = 8u + 16u * v->pal_bank;
    const uint8_t *trow = tiles + (py & 7) * 2;
    for (int sx = 0; sx < 32; sx++) {
        const uint8_t t = names[v->flip ? 31 - sx : sx];
        const uint32_t base = ((pal + (t >> 5)) * 8u) * 0x01010101u;
        const uint8_t *src = trow + t * 16;
        const uint32_t w0 = spread[src[0]] | base, w1 = spread[src[1]] | base;
        memcpy(row + sx * 8, &w0, 4);
        memcpy(row + sx * 8 + 4, &w1, 4);
    }
    const uint8_t *g = rom->gfx2;
    for (int k = 0; k < nspr; k++) {
        const spr_t *p = &spr[k];
        const int dy = y - p->y;
        if ((unsigned)dy >= 16) continue;
        const unsigned ry = p->flipy ? 15u - (unsigned)dy : (unsigned)dy;
        for (int half = 0; half < 2; half++) {
            // the left half (dx 0-7) is the sprite's pixels 0-7 unless it's flipped
            const unsigned ph = p->flipx ? 1u - (unsigned)half : (unsigned)half;
            const unsigned a = p->code * 16u + ry + (ph ? 0x1000u : 0);
            const unsigned b0 = g[a], b1 = g[0x2000 + a], b2 = g[0x4000 + a];
            if (!(b0 | b1 | b2)) continue;
            for (int i = 0; i < 8; i++) {
                const int sx = p->x + half * 8 + i;
                if ((unsigned)sx >= MBV_W) continue;
                const unsigned s7 = p->flipx ? (unsigned)i : 7u - (unsigned)i;
                const unsigned c = ((b2 >> s7) & 1) << 2 | ((b1 >> s7) & 1) << 1 | ((b0 >> s7) & 1);
                if (c) row[sx] = (uint8_t)(p->color + c);
            }
        }
    }
}

static MBT_HOT void send_line(arc_screen_t *s, int r, const uint8_t *line) {
    if (mbt_line_hook) mbt_line_hook(r, line);
    const unsigned at = (unsigned)((r >> 3) * 256 + (r & 7));
    const uint8_t *map = r < MBT_KEEP_TOP ? hud_colour : mbt_colour;
    uint8_t c[8];
    for (int cx = 0; cx < 32; cx++) {
        const uint8_t *p = line + cx * 8;
        for (int i = 0; i < 8; i++) c[i] = map[p[i]];
        arc_screen_span(s, at + (unsigned)cx * 8, c);
    }
}

void MBT_HOT mbt_draw(arc_screen_t *s, const mb_video_t *v, bool all) {
    if (tiles_for != (v->gfx_bank << 1 | (v->flip ? 1 : 0))) unpack_tiles(v->gfx_bank, v->flip ? 1 : 0);
    find_changes(v, all);
    nspr = 0;
    for (int offs = 0; offs < 0x400; offs += 4)
        if (v->spr[offs]) spr[nspr++] = sprite_of(v, v->spr + offs);
    const uint32_t bands = scfit_squeeze_bands(&q, changed);
    uint8_t line[MBV_W];
    int lo = 0, n = 0;
    for (int b = 0; b < q.bands; b++) {
        if (!(bands >> b & 1)) continue;
        for (int y = scfit_window_to_band(&q, b, win[0], MBV_W, WIN, &lo, &n); y <= q.band_hi[b]; y++, n++)
            make_line(v, y, win[y - lo]);
        for (int r = 8 * b; r < 8 * b + 8; r++) {
            if (r < MBT_KEEP_TOP) scfit_hud_line(hud, MBV_W, win[r - lo], black_pen, line);
            else scfit_squeeze_row_win(&q, win[0], MBV_W, MBV_W, lo, n, r, line);
            send_line(s, r, line);
        }
        arc_screen_band(s, (unsigned)b);
        mbt_stat_bands++;
    }
    mbt_stat_pictures++;
    last = *v;
    arc_screen_done(s);
}

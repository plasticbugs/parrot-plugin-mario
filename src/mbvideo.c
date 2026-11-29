// SPDX-License-Identifier: BSD-3-Clause
// mbvideo.c -- Mario Bros.' screen as MAME 0.288 draws it (mario.cpp's
// screen_update: the tilemap, then the sprites), in pens. The board runs
// its screen flipped (7E82 = 1), which MAME's tilemap does by turning the
// whole map round and scrolling it the other way.
#include "mbvideo.h"

// a tile's pixel: 2 bits, the planes 0x1000 bytes apart (charlayout)
static inline uint8_t tile_pix(const uint8_t *gfx1, unsigned code, unsigned px, unsigned py) {
    const unsigned a = code * 8 + py, s = 7 - px;
    return (uint8_t)(((gfx1[0x1000 + a] >> s) & 1) << 1 | ((gfx1[a] >> s) & 1));
}
// a sprite's pixel: 3 bits, the planes 0x2000 bytes apart, the right half 0x1000 on (spritelayout)
static inline uint8_t spr_pix(const uint8_t *gfx2, unsigned code, unsigned px, unsigned py) {
    const unsigned a = code * 16 + py + (px >= 8 ? 0x1000 : 0), s = 7 - (px & 7);
    return (uint8_t)(((gfx2[0x4000 + a] >> s) & 1) << 2 | ((gfx2[0x2000 + a] >> s) & 1) << 1 | ((gfx2[a] >> s) & 1));
}

void mbv_draw(const mb_video_t *v, const uint8_t *gfx1, const uint8_t *gfx2, uint8_t *pens) {
    const int colscroll = v->scroll + 17;
    for (int y = MBV_TOP; y < MBV_TOP + MBV_H; y++) {
        uint8_t *row = pens + (y - MBV_TOP) * MBV_W;
        for (int x = 0; x < MBV_W; x++) {
            unsigned px, py;
            if (v->flip) {
                py = (unsigned)(255 - y + colscroll) & 255;
                px = 255 - x;
            } else {
                py = (unsigned)(y + colscroll) & 255;
                px = x;
            }
            const uint8_t t = v->vram[(py >> 3) * 32 + (px >> 3)];
            const unsigned code = t + 256u * v->gfx_bank;
            const unsigned color = 8 + (t >> 5) + 16u * v->pal_bank;
            row[x] = (uint8_t)(color * 8 + tile_pix(gfx1, code, px & 7, py & 7));
        }
    }
    const int flip = v->flip ? 0xff : 0;
    for (int offs = 0; offs < 0x400; offs += 4) {
        const uint8_t *s = v->spr + offs;
        if (!s[0]) continue;
        int y = (s[0] + (flip ? 0xf7 : 0xf9) + 1) & 0xff;
        int x = s[3];
        y = 240 - y;
        y ^= flip;
        x ^= flip;
        const unsigned code = s[2];
        const unsigned color = (s[1] & 0x0f) + 16u * v->pal_bank;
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
        for (int dy = 0; dy < 16; dy++) {
            const int sy = y + dy;
            if (sy < MBV_TOP || sy >= MBV_TOP + MBV_H) continue;
            uint8_t *row = pens + (sy - MBV_TOP) * MBV_W;
            const unsigned ry = flipy ? 15 - dy : dy;
            for (int dx = 0; dx < 16; dx++) {
                const int sx = x + dx;
                if (sx < 0 || sx >= MBV_W) continue;
                const uint8_t p = spr_pix(gfx2, code, flipx ? 15 - dx : dx, ry);
                if (p) row[sx] = (uint8_t)(color * 8 + p);
            }
        }
    }
}

// SPDX-License-Identifier: BSD-3-Clause
// mbvideo.h -- Mario Bros.' screen in pens, as MAME draws it
#pragma once
#include <stdint.h>

#include "mb.h"

#define MBV_W 256
#define MBV_H 224
#define MBV_TOP 16                          // the first visible line

// the screen MAME's screen_update draws from v: MBV_W x MBV_H pens
void mbv_draw(const mb_video_t *v, const uint8_t *gfx1, const uint8_t *gfx2, uint8_t *pens);

// SPDX-License-Identifier: BSD-3-Clause
#include "mbroms.h"

void mb_rom_list(mb_roms_t *r, arc_rom_t roms[MB_NROMS]) {
    const arc_rom_t list[MB_NROMS] = {
        {"tma1-c-7f_f.7f", 0x2000, 0xc0c6e014, r->main + 0x0000},
        {"tma1-c-7e_f.7e", 0x2000, 0x94fb60d6, r->main + 0x2000},
        {"tma1-c-7d_f.7d", 0x2000, 0xdcceb6c1, r->main + 0x4000},
        {"tma1-c-7c_f.7c", 0x1000, 0x4a63d96b, r->main + 0x6000},   // F000-FFFF
        {"tma1-c-6k_e.6k", 0x1000, 0x06b9ff85, r->sound},
        {"tma1-v-3f.3f", 0x1000, 0x28b0c42c, r->gfx1 + 0x0000},
        {"tma1-v-3j.3j", 0x1000, 0x0c8cc04d, r->gfx1 + 0x1000},
        {"tma1-v-7m.7m", 0x1000, 0x22b7372e, r->gfx2 + 0x0000},
        {"tma1-v-7n.7n", 0x1000, 0x4f3a1f47, r->gfx2 + 0x1000},
        {"tma1-v-7p.7p", 0x1000, 0x56be6ccd, r->gfx2 + 0x2000},
        {"tma1-v-7s.7s", 0x1000, 0x56f1d613, r->gfx2 + 0x3000},
        {"tma1-v-7t.7t", 0x1000, 0x641f0008, r->gfx2 + 0x4000},
        {"tma1-v-7u.7u", 0x1000, 0x7baf5309, r->gfx2 + 0x5000},
        {"tma1-c-4p_1.4p", 0x0200, 0x8187d286, r->prom},
    };
    for (int i = 0; i < MB_NROMS; i++) roms[i] = list[i];
}

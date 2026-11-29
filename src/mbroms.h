// SPDX-License-Identifier: BSD-3-Clause
// mbroms.h -- the mariof set's files (MAME 0.288's ROM_START( mariof )),
// found by size and CRC-32 with lib/arcade's arcroms
#pragma once
#include "arcroms.h"
#include "mb.h"

#define MB_NROMS 14
// fills roms[MB_NROMS] with where each file goes in r
void mb_rom_list(mb_roms_t *r, arc_rom_t roms[MB_NROMS]);

// mario_dips.h -- made by tools/mkdips.py from MAME 0.288's mariof (Mario Bros. (US, revision F)); don't edit.
// Its ports: 0 DSW.
// The file: mario.dip (mariof is a clone of mario, in its zip).
// Command: tools/mkdips.py mariof --title 'MARIO BROS.' -o src/mario_dips.h
#pragma once
#include "dips/dips.h"

static const dips_switch_t mariof_dips_sw[] = {
    {"LIVES", 0, 0x03, 0, 4},   // DSW Lives
    {"BONUS LIFE", 0, 0x30, 4, 4},   // DSW Bonus Life
    {"DIFFICULTY", 0, 0xc0, 8, 4},   // DSW Difficulty
    {"COINAGE", 0, 0x0c, 12, 4},   // DSW Coinage
};

static const dips_option_t mariof_dips_opt[] = {
    {0x00, DIPS_ALWAYS, 0, 0, "3"},
    {0x01, DIPS_ALWAYS, 0, 0, "4"},
    {0x02, DIPS_ALWAYS, 0, 0, "5"},
    {0x03, DIPS_ALWAYS, 0, 0, "6"},
    {0x00, DIPS_ALWAYS, 0, 0, "20K 40K 20K+"},
    {0x10, DIPS_ALWAYS, 0, 0, "30K 50K 20K+"},
    {0x20, DIPS_ALWAYS, 0, 0, "40K 60K 20K+"},
    {0x30, DIPS_ALWAYS, 0, 0, "NONE"},
    {0x00, DIPS_ALWAYS, 0, 0, "EASY"},
    {0x80, DIPS_ALWAYS, 0, 0, "MEDIUM"},
    {0x40, DIPS_ALWAYS, 0, 0, "HARD"},
    {0xc0, DIPS_ALWAYS, 0, 0, "HARDEST"},
    {0x04, DIPS_ALWAYS, 0, 0, "2 COINS/1 CREDIT"},
    {0x00, DIPS_ALWAYS, 0, 0, "1 COIN/1 CREDIT"},
    {0x08, DIPS_ALWAYS, 0, 0, "1 COIN/2 CREDITS"},
    {0x0c, DIPS_ALWAYS, 0, 0, "1 COIN/3 CREDITS"},
};

static const dips_game_t mariof_dips = {
    "MARIO BROS.", "mario", 1, 4, 0,
    {0x00},
    {0xff},
    mariof_dips_sw, mariof_dips_opt,
};

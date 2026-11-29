// SPDX-License-Identifier: BSD-3-Clause
// mbsound.h -- Mario Bros.' sound board after MAME 0.288's netlist
// (nl_mario.cpp): the sound CPU's 8-bit DAC through its LM3900 filter,
// the two walk sounds and the skid sound (74123 one-shots, 74LS629 VCOs,
// a CD4020), mixed and filtered as the board mixes them.
#pragma once
#include <stdint.h>

void mbs_init(void);
// n samples for the board's time from the last call's end to t_end (in
// MB_EV_HZ ticks, << 16), from the events in mb_ev up to then. The
// samples are MAME's (its -wavwrite's int16), clipped.
void mbs_render(int16_t *out, int n, uint64_t t_end_q16);
// for the tests: the most events waiting at a call (mb.h's MB_EVENTS
// must stay above it)
extern uint32_t mbs_most_pending;

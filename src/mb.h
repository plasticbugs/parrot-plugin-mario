// SPDX-License-Identifier: BSD-3-Clause
// mb.h -- the Mario Bros. board (MAME 0.288's nintendo/mario.cpp, set mariof):
// a Z80 at 4 MHz with a Z80 DMA, an M58715 sound MCU at 11 MHz, the latches
// between them, and the screen's timing. The same code runs on the cart and
// in the Mac tests against MAME (test/mario).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define MB_Z80_HZ 4000000u                  // 8 MHz / 2
#define MB_MCU_HZ 11000000u                 // 15 clocks a cycle

// the ROMs, as MAME's regions hold them
typedef struct {
    uint8_t main[0x7000];                   // 0000-5FFF, then F000-FFFF at 0x6000
    uint8_t sound[0x1000];                  // tma1-c-6k
    uint8_t gfx1[0x2000];                   // the tiles: 3f, 3j
    uint8_t gfx2[0x6000];                   // the sprites: 7m 7n 7p 7s 7t 7u
    uint8_t prom[0x200];                    // the colours: 4p
} mb_roms_t;

// the video state at a VBLANK: what screen_update draws from
typedef struct {
    uint8_t vram[0x400];                    // 7400-77FF
    uint8_t spr[0x400];                     // 7000-73FF
    uint8_t gfx_bank, pal_bank, flip, scroll;   // scroll: the byte written to 7D00
} mb_video_t;

// a sound event, at its time in 8 MHz ticks from power on: the low 32
// bits (they wrap every 536 seconds), which the sound's own time puts back
// together (mb_event_time)
enum { MB_EV_DAC, MB_EV_SND0, MB_EV_SND1, MB_EV_SND7 };
typedef struct {
    uint32_t t;
    uint8_t what, v;
} mb_event_t;
// a power of two. A list makes about 60, and up to 377 wait for the sound
// at a time (test/mario/host.c, play1 and play2: the DAC's fastest)
#define MB_EVENTS 1024
#define MB_EV_HZ 8000000u

extern const mb_roms_t *mb_rom;
extern uint8_t mb_ram[0x1800];              // 6000-77FF: work RAM, NVRAM, sprites, video
extern uint8_t mb_in0, mb_in1, mb_dsw;      // the inputs as the board reads them (active high)
extern mb_event_t mb_ev[MB_EVENTS];
extern uint32_t mb_ev_head;                 // events written (mb_ev[head % MB_EVENTS] next)

// the board's own state, for the tests
typedef struct {
    uint8_t gfx_bank, pal_bank, flip, nmi_mask, scroll, latch259;
    uint8_t latch[4];                       // the sound latches, as applied
    uint8_t snd[3];                         // SOUND0, SOUND1, SOUND7 as applied
    uint8_t dac;
    uint32_t frames;                        // VBLANKs so far
} mb_state_t;
extern mb_state_t mb;

void mb_power_on(const mb_roms_t *roms);    // start and reset, at time 0
void mb_run_to(uint64_t tick);              // run until the board's time reaches tick (Z80 cycles from power on)
uint64_t mb_now(void);                      // the board's time, in Z80 cycles from power on
uint64_t mb_event_now(void);                // the same in MB_EV_HZ ticks
// an event's whole time, from a time within 268 seconds of it
static inline uint64_t mb_event_time(const mb_event_t *e, uint64_t near) {
    return near + (uint64_t)(int64_t)(int32_t)(e->t - (uint32_t)near);
}

// called at each VBLANK's start, after the picture's state is final and
// before the NMI: the board's hook (the plugin keeps the picture's state,
// the tests write their dumps and apply their inputs)
extern void (*mb_vblank_hook)(void);
void mb_video(mb_video_t *v);               // the video state now

// the Z80 and MCU, for the tests
typedef struct {
    uint16_t pc, sp, af, bc, de, hl, ix, iy;
} mb_z80_regs_t;
void mb_z80_regs(mb_z80_regs_t *r);
typedef struct {
    uint16_t pc;
    uint8_t a, p1, p2, timer, ea;
    const uint8_t *ram;                     // 128 bytes
} mb_mcu_regs_t;
void mb_mcu_regs(mb_mcu_regs_t *r);

// writes to 7C00-7FFF and the DAC, for the tests' write log (NULL: none)
extern void (*mb_tap_hook)(int which, uint16_t addr, uint8_t data, uint64_t secs, uint64_t attos);
enum { MB_TAP_IO, MB_TAP_DAC };

// the palette: MAME's for the Nintendo monitor, 256 pens as 0xRRGGBB
void mb_palette(const uint8_t *prom, uint32_t rgb[256]);

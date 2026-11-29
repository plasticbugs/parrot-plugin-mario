// SPDX-License-Identifier: BSD-3-Clause
// mb.c -- the Mario Bros. board, after MAME 0.288's src/mame/nintendo/mario.cpp
// (copyright-holders Mirko Buffoni, Couriersud), its Z80 DMA
// (src/devices/machine/z80dma.cpp, Couriersud), its latches (gen_latch.cpp,
// 74259.cpp) and its screen's timers (src/emu/screen.cpp), with the kit's
// lib/z80, lib/mcs48 and lib/sched. BSD-3-Clause, as MAME's.
//
// Everything MAME does through its scheduler is done the same way here, so
// the CPUs run the same cycles in the same order: the latches' writes and
// the DMA's RDY through synchronize(), the input lines through their event
// queues, the DMA's clock as a timer, the screen's three timers and the
// sound manager's 50 Hz one.
#include "mb.h"

#include <string.h>

#include "mcs48/mcs48.h"
#include "sched/sched.h"
#include "z80redo/z80.h"

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define MB_HOT __attribute__((section(".time_critical.mb")))
#else
#define MB_HOT
#endif

const mb_roms_t *mb_rom;
uint8_t mb_ram[0x1800];
uint8_t mb_in0, mb_in1, mb_dsw;
mb_event_t mb_ev[MB_EVENTS];
uint32_t mb_ev_head;
mb_state_t mb;
void (*mb_vblank_hook)(void);
void (*mb_tap_hook)(int which, uint16_t addr, uint8_t data, uint64_t secs, uint64_t attos);

enum { D_MAIN, D_SND, D_N };
enum { IN_NMI, IN_BUSREQ, IN_SND_IRQ, IN_SND_EA };

static mcs48_t snd;
static uint8_t snd_int[0x1000];             // the program with EA low: the internal ROM's bootstrap, then 6K's top half
static uint8_t snd_ea;                      // the EA pin: 1 external ROM
static bool z80_sync;                       // tune_r's retry_access toggle
static bool z80_redo;                       // the Z80's access_to_be_redone flag
static inline bool redo_take(void) {
    const bool r = z80_redo;
    z80_redo = false;
    return r;
}

// ---- time ----------------------------------------------------------------------------------
static inline void tap_time(uint64_t *secs, uint64_t *attos) {
    sched_time_t t = sched_now();
    int64_t s = sched_epoch();
    while (t >= SCHED_SEC) { t -= SCHED_SEC; s++; }
    while (t < 0) { t += SCHED_SEC; s--; }
    *secs = (uint64_t)s;
    *attos = (uint64_t)t;
}

uint64_t mb_event_now(void) { return sched_ticks(sched_now(), MB_EV_HZ); }

static inline void event(uint8_t what, uint8_t v) {
    mb_event_t *e = &mb_ev[mb_ev_head % MB_EVENTS];
    e->t = (uint32_t)mb_event_now();
    e->what = what;
    e->v = v;
    mb_ev_head++;
}

// ---- the latches (generic_latch_8: a write lands through synchronize) ----------------------
static void latch0_cb(int v) { mb.latch[0] = (uint8_t)v; }
static void latch1_cb(int v) { mb.latch[1] = (uint8_t)v; }
#ifdef MB_EXACT_SYNC
static void latch2_cb(int v) { mb.latch[2] = (uint8_t)v; }
#endif
static void latch3_cb(int v) { mb.latch[3] = (uint8_t)v; }
static void nop_cb(int v) { (void)v; }

// ---- the netlist's inputs: a change lands through synchronize --------------------------------
static void snd_cb(int p) {
    const int n = p >> 8, v = p & 1;
    mb.snd[n] = (uint8_t)v;
    event((uint8_t)(MB_EV_SND0 + n), (uint8_t)v);
}
static inline void snd_write(int n, int v) {
    if (v != mb.snd[n]) sched_synchronize(snd_cb, n << 8 | v);
}
static void dac_cb(int v) {
    mb.dac = (uint8_t)v;
    event(MB_EV_DAC, (uint8_t)v);
}

// walk_off: WR is asserted for 3 cycles
static int tm_walk[2];
static void walk_off(int n) { snd_write(n & 1, 1); }

// ---- the Z80 DMA (z80dma.cpp, the parts a transfer uses) ------------------------------------
#define DMA_WR(m) dma.regs[(m) << 3]
#define DMA_REG(m, s) dma.regs[((m) << 3) + (s)]
#define PORTA_ADDRESS ((DMA_REG(0, 2) << 8) | DMA_REG(0, 1))
#define PORTB_ADDRESS ((DMA_REG(4, 2) << 8) | DMA_REG(4, 1))
#define BLOCKLEN ((DMA_REG(0, 4) << 8) | DMA_REG(0, 3))
#define PORTA_TIMING DMA_REG(1, 1)
#define PORTB_TIMING DMA_REG(2, 1)
#define INTERRUPT_CTRL DMA_REG(4, 3)
#define READ_MASK DMA_REG(6, 1)
#define PORTA_INC (DMA_WR(1) & 0x10)
#define PORTB_INC (DMA_WR(2) & 0x10)
#define PORTA_FIXED (((DMA_WR(1) >> 4) & 0x02) == 0x02)
#define PORTB_FIXED (((DMA_WR(2) >> 4) & 0x02) == 0x02)
#define PORTA_IS_SOURCE ((DMA_WR(0) >> 2) & 0x01)
#define TRANSFER_MODE (DMA_WR(0) & 0x03)
#define OPERATING_MODE ((DMA_WR(4) >> 5) & 0x03)
#define READY_ACTIVE_HIGH ((DMA_WR(5) >> 3) & 0x01)
#define AUTO_RESTART ((DMA_WR(5) >> 5) & 0x01)
#define PULSE_GENERATED (INTERRUPT_CTRL & 0x04)
enum { SEQ_WAIT_READY, SEQ_REQUEST_BUS, SEQ_WAITING_ACK, SEQ_TRANS1_INC_DEC_SOURCE_ADDRESS, SEQ_TRANS1_READ_SOURCE,
       SEQ_TRANS1_INC_DEC_DEST_ADDRESS, SEQ_TRANS1_WRITE_DEST, SEQ_TRANS1_BYTE_MATCH, SEQ_TRANS1_INC_BYTE_COUNTER,
       SEQ_TRANS1_SET_FLAGS, SEQ_FINISH, SEQ_NONE = 0xff };
static struct {
    uint16_t regs[(6 << 3) + 2];
    uint8_t regs_follow[5], num_follow, cur_follow, read_cur_follow, reset_pointer;
    uint8_t status, dma_seq, rdy, force_ready, busrq, busrq_ack;
    uint16_t addr_a, addr_b, count, byte_counter;
    uint8_t latch;
} dma;
static int tm_dma;
#define DMA_TICK ((sched_time_t)(SCHED_SEC / MB_Z80_HZ))   // clocks_to_attotime(1) at 4 MHz: 250 ns exactly

static uint8_t mem_rd(uint16_t a);
static void mem_wr(uint16_t a, uint8_t d);

static inline bool dma_ready(void) { return dma.force_ready || dma.rdy == READY_ACTIVE_HIGH; }
static void dma_set_busrq(int state) {
    dma.busrq = (uint8_t)state;
    sched_set_input(IN_BUSREQ, state);
}
static void dma_enable(void) {
    const sched_time_t now = sched_now();
    // from_ticks(curtime.as_ticks(clock()) + 1, clock()) - curtime: the next tick strictly after now
    const sched_time_t next = (sched_time_t)((now >= 0 ? now / DMA_TICK : (now - DMA_TICK + 1) / DMA_TICK) + 1) * DMA_TICK;
    sched_timer_adjust(tm_dma, next - now, 0, DMA_TICK);
    dma.dma_seq = SEQ_WAIT_READY;
}
static void dma_disable(void) {
    sched_timer_adjust(tm_dma, SCHED_NEVER, 0, SCHED_NEVER);
    if (dma.busrq_ack == 1) dma_set_busrq(0);
}
static void dma_do_read(void) {
    // memory to memory only: the board's DMA never reaches I/O
    dma.latch = mem_rd(PORTA_IS_SOURCE ? dma.addr_a : dma.addr_b);
}
static void dma_do_write(void) {
    if (TRANSFER_MODE == 1 || TRANSFER_MODE == 3) mem_wr(PORTA_IS_SOURCE ? dma.addr_b : dma.addr_a, dma.latch);
    dma.addr_a += PORTA_FIXED ? 0 : PORTA_INC ? 1 : -1;
    dma.addr_b += PORTB_FIXED ? 0 : PORTB_INC ? 1 : -1;
    dma.byte_counter++;
}
MB_HOT static void dma_clock(int param) {
    (void)param;
    switch (dma.dma_seq) {
    case SEQ_WAIT_READY:
        if (dma_ready()) dma.dma_seq = (OPERATING_MODE != 1 || dma.byte_counter == 0) ? SEQ_REQUEST_BUS : SEQ_TRANS1_INC_DEC_SOURCE_ADDRESS;
        break;
    case SEQ_REQUEST_BUS:
        if (dma.busrq_ack == 0) dma_set_busrq(1);
        dma.dma_seq = SEQ_WAITING_ACK;
        break;
    case SEQ_WAITING_ACK:
        if (dma.busrq_ack == 1) {
            dma.dma_seq = SEQ_TRANS1_INC_DEC_SOURCE_ADDRESS;
#ifndef MB_DMA_STEPS
            // The whole block at once (not MAME's way, the same result): with
            // the Z80 off the bus, nothing else reaches the memory or the
            // DMA's RDY until the block is done, so the bytes can be copied
            // now and the timer set for the tick MAME's FINISH step runs at.
            // Each byte: INC_SRC, READ (3 - timing ticks on), INC_DEST, WRITE.
            const int ta = (PORTA_IS_SOURCE ? PORTA_TIMING : PORTB_TIMING) & 3;
            const int tb = (PORTA_IS_SOURCE ? PORTB_TIMING : PORTA_TIMING) & 3;
            if (OPERATING_MODE == 1 && TRANSFER_MODE == 1 && dma.count && dma.byte_counter <= dma.count && dma_ready()) {
                const uint32_t n = (uint32_t)dma.count - dma.byte_counter + 1, per = (uint32_t)(8 - ta - tb);
                for (uint32_t i = 0; i < n; i++) {
                    dma_do_read();
                    dma_do_write();
                }
                dma.dma_seq = SEQ_FINISH;
                sched_timer_adjust(tm_dma, DMA_TICK * (sched_time_t)(1 + n * per), 0, DMA_TICK);
            }
#endif
        }
        break;
    case SEQ_TRANS1_INC_DEC_SOURCE_ADDRESS:
        sched_timer_adjust(tm_dma, DMA_TICK * (3 - ((PORTA_IS_SOURCE ? PORTA_TIMING : PORTB_TIMING) & 3)), 0, DMA_TICK);
        dma.dma_seq = SEQ_TRANS1_READ_SOURCE;
        break;
    case SEQ_TRANS1_READ_SOURCE:
        dma_do_read();
        dma.dma_seq = SEQ_TRANS1_INC_DEC_DEST_ADDRESS;
        break;
    case SEQ_TRANS1_INC_DEC_DEST_ADDRESS:
        sched_timer_adjust(tm_dma, DMA_TICK * (3 - ((PORTA_IS_SOURCE ? PORTB_TIMING : PORTA_TIMING) & 3)), 0, DMA_TICK);
        dma.dma_seq = SEQ_TRANS1_WRITE_DEST;
        break;
    case SEQ_TRANS1_WRITE_DEST: {
        const bool is_final = dma.count && dma.byte_counter == dma.count;
        dma_do_write();
        switch (is_final ? 3 : OPERATING_MODE) {
        case 0:
            dma_set_busrq(0);
            dma.dma_seq = SEQ_WAIT_READY;
            break;
        case 2:
            if (dma_ready()) dma.dma_seq = SEQ_TRANS1_INC_DEC_SOURCE_ADDRESS;
            else {
                dma_set_busrq(0);
                dma.dma_seq = SEQ_WAIT_READY;
            }
            break;
        case 1:
            dma.dma_seq = dma_ready() ? SEQ_TRANS1_INC_DEC_SOURCE_ADDRESS : SEQ_WAIT_READY;
            break;
        default:
            dma.dma_seq = SEQ_FINISH;
            break;
        }
        break;
    }
    case SEQ_TRANS1_BYTE_MATCH:
    case SEQ_TRANS1_INC_BYTE_COUNTER:
    case SEQ_TRANS1_SET_FLAGS:
    case SEQ_FINISH:
        dma_disable();
        dma.status = 0x09;
        dma.status |= !dma_ready() << 1;
        if (TRANSFER_MODE == 1) dma.status |= 0x10;
        if (AUTO_RESTART) {
            dma.addr_a = PORTA_ADDRESS;
            dma.addr_b = PORTB_ADDRESS;
            dma.count = BLOCKLEN;
            dma.byte_counter = 0;
            dma.status |= 0x30;
            dma_enable();
        }
        break;
    default:
        break;
    }
}
static void dma_setup_next_read(int rr) {
    if (!READ_MASK) return;
    while (!((READ_MASK >> rr) & 1)) rr = (rr + 1) & 7;
    dma.read_cur_follow = (uint8_t)rr;
}
static uint8_t dma_read(void) {
    uint8_t res = 0;
    switch (dma.read_cur_follow) {
    case 0: res = dma.status; break;
    case 1: res = (uint8_t)dma.byte_counter; break;
    case 2: res = (uint8_t)(dma.byte_counter >> 8); break;
    case 3: res = (uint8_t)dma.addr_a; break;
    case 4: res = (uint8_t)(dma.addr_a >> 8); break;
    case 5: res = (uint8_t)dma.addr_b; break;
    case 6: res = (uint8_t)(dma.addr_b >> 8); break;
    }
    if ((READ_MASK & (READ_MASK - 1)) != 0) dma_setup_next_read((dma.read_cur_follow + 1) & 7);
    return res;
}
#define FOLLOW(m, s) (dma.regs_follow[dma.num_follow++] = (uint8_t)(((m) << 3) + (s)))
static void dma_write(uint8_t data) {
    if (dma.num_follow == 0) {
        dma.reset_pointer = 0;
        if ((data & 0x87) == 0) {                   // WR2
            DMA_WR(2) = data;
            if (data & 0x40) FOLLOW(2, 1);
        } else if ((data & 0x87) == 0x04) {         // WR1
            DMA_WR(1) = data;
            if (data & 0x40) FOLLOW(1, 1);
        } else if ((data & 0x80) == 0) {            // WR0
            DMA_WR(0) = data;
            if (data & 0x08) FOLLOW(0, 1);
            if (data & 0x10) FOLLOW(0, 2);
            if (data & 0x20) FOLLOW(0, 3);
            if (data & 0x40) FOLLOW(0, 4);
        } else if ((data & 0x83) == 0x80) {         // WR3
            DMA_WR(3) = data;
            if (data & 0x08) FOLLOW(3, 1);
            if (data & 0x10) FOLLOW(3, 2);
            if (data & 0x40) dma_enable();
        } else if ((data & 0x83) == 0x81) {         // WR4
            DMA_WR(4) = data;
            if (data & 0x04) FOLLOW(4, 1);
            if (data & 0x08) FOLLOW(4, 2);
            if (data & 0x10) FOLLOW(4, 3);
        } else if ((data & 0xc7) == 0x82) {         // WR5
            DMA_WR(5) = data;
        } else if ((data & 0x83) == 0x83) {         // WR6
            DMA_WR(6) = data;
            switch (data) {
            case 0xbf: READ_MASK = 1; dma.read_cur_follow = 0; break;            // read status byte
            case 0xa3: DMA_WR(3) &= ~0x20; dma.force_ready = 0; dma.status |= 0x08; break;   // reset and disable interrupts
            case 0xa7: dma_setup_next_read(0); break;                            // initiate read sequence
            case 0xc3:                                                           // reset
                dma_disable();
                dma.force_ready = 0;
                for (int w = 0; w < 7; w++) DMA_REG(w, dma.reset_pointer) = 0;
                if (++dma.reset_pointer >= 6) dma.reset_pointer = 0;
                dma.status = 0x38;
                break;
            case 0xcf:                                                           // load
                dma.force_ready = 0;
                dma.addr_a = (uint16_t)PORTA_ADDRESS;
                dma.addr_b = (uint16_t)PORTB_ADDRESS;
                dma.count = (uint16_t)BLOCKLEN;
                dma.byte_counter = 0;
                dma.status |= 0x30;
                break;
            case 0x83: dma_disable(); break;                                     // disable
            case 0x87: dma_enable(); break;                                      // enable
            case 0xbb: FOLLOW(6, 1); break;                                      // read mask follows
            case 0xd3: dma.count = (uint16_t)BLOCKLEN; dma.byte_counter = 0; dma.status |= 0x30; break;   // continue
            case 0xc7: PORTA_TIMING = 0; break;
            case 0xcb: PORTB_TIMING = 0; break;
            case 0xb3: dma.force_ready = 1; break;
            case 0xab: DMA_WR(3) |= 0x20; break;
            case 0xaf: DMA_WR(3) &= ~0x20; break;
            case 0x8b: dma.status |= 0x30; break;
            default: break;
            }
        }
        dma.cur_follow = 0;
    } else {
        const int nreg = dma.regs_follow[dma.cur_follow];
        dma.regs[nreg] = data;
        dma.cur_follow++;
        if (dma.cur_follow >= dma.num_follow) dma.num_follow = 0;
        if (nreg == ((4 << 3) + 3)) {
            dma.num_follow = 0;
            if (data & 0x08) FOLLOW(4, 5);
            if (data & 0x10) FOLLOW(4, 4);
            dma.cur_follow = 0;
        } else if (dma.regs_follow[dma.num_follow] == ((6 << 3) + 1)) {
            dma_setup_next_read(0);
        }
        if (++dma.reset_pointer >= 6) dma.reset_pointer = 0;
    }
}
static void dma_rdy_cb(int state) {
    dma.rdy = (uint8_t)state;
    dma.status = (uint8_t)((dma.status & 0xfd) | (!dma_ready() << 1));
}
static void dma_reset(void) {
    sched_timer_adjust(tm_dma, SCHED_NEVER, 0, SCHED_NEVER);
    memset(&dma, 0, sizeof dma);
    dma.dma_seq = SEQ_NONE;
    dma_set_busrq(0);
}

// ---- the main board's I/O ---------------------------------------------------------------------
static void nmi_mask_w(int state) {
    mb.nmi_mask = (uint8_t)state;
    if (!state) sched_set_input(IN_NMI, SCHED_CLEAR_LINE);
}
static void latch259_w(int offset, uint8_t data) {         // ls259 write_d0
    const int bit = data & 1;
    if (((mb.latch259 >> offset) & 1) == bit) return;
    mb.latch259 = (uint8_t)((mb.latch259 & ~(1 << offset)) | (bit << offset));
    switch (offset) {
    case 0: mb.gfx_bank = (uint8_t)bit; break;
    case 2: mb.flip = (uint8_t)bit; break;
    case 3: mb.pal_bank = (uint8_t)bit; break;
    case 4: nmi_mask_w(bit); break;
    case 5: sched_synchronize(dma_rdy_cb, bit); break;
    default: break;                                         // 2 PSL, the coin counters
    }
}
static void samples_w(int offset, uint8_t data) {
    data &= 1;
    switch (offset) {
    case 0:                                                 // death: the MCU's IRQ
        sched_set_input(IN_SND_IRQ, data ? SCHED_ASSERT_LINE : SCHED_CLEAR_LINE);
        break;
    case 1: case 2: {                                       // get coin, ice: T0, T1
        const uint8_t mask = (uint8_t)(1 << (offset - 1));
        sched_synchronize(latch3_cb, (mb.latch[3] & ~mask) | (data ? mask : 0));
        break;
    }
    case 3: case 4: case 5: case 6: {                       // crab, turtle, fly, coin: P1
        const uint8_t mask = (uint8_t)(1 << (offset - 3));
        sched_synchronize(latch1_cb, (mb.latch[1] & ~mask) | (data ? mask : 0));
        break;
    }
    case 7:                                                 // skid
        snd_write(2, data ^ 1);
        break;
    }
}
static void walk_w(int n) {
    snd_write(n, 0);
    sched_timer_adjust(tm_walk[n], 3 * DMA_TICK, n, SCHED_NEVER);
}

static uint8_t io_rd(uint16_t a) {
    switch (a) {
    case 0x7c00: return mb_in0;
    case 0x7c80: return mb_in1;
    case 0x7f80: return mb_dsw;
    default: return 0;                                      // unmapped
    }
}
static void io_wr(uint16_t a, uint8_t d) {
    if (a < 0x7c00) return;                                 // ROM, unmapped
    if (mb_tap_hook && a < 0x8000) {
        uint64_t s, as;
        tap_time(&s, &as);
        mb_tap_hook(MB_TAP_IO, a, d, s, as);
    }
    if (a == 0x7c00) walk_w(0);
    else if (a == 0x7c80) walk_w(1);
    else if (a == 0x7d00) mb.scroll = d;
    else if (a == 0x7e00) sched_synchronize(latch0_cb, d);
    else if (a >= 0x7e80 && a <= 0x7e87) latch259_w(a & 7, d);
    else if (a >= 0x7f00 && a <= 0x7f07) samples_w(a & 7, d);
}
// the program space as the DMA reaches it (memory_read_byte, memory_write_byte)
static uint8_t mem_rd(uint16_t a) {
    if (a < 0x6000) return mb_rom->main[a];
    if (a < 0x7800) return mb_ram[a - 0x6000];
    if (a >= 0xf000) return mb_rom->main[0x6000 + (a - 0xf000)];
    return io_rd(a);
}
static void mem_wr(uint16_t a, uint8_t d) {
    if (a >= 0x6000 && a < 0x7800) mb_ram[a - 0x6000] = d;
    else io_wr(a, d);
}

#define Z80_CPUS 1
#define Z80_RD(cpu, a) io_rd(a)
#define Z80_WR(cpu, a, d) io_wr(a, d)
#define Z80_IN(cpu, port) (((port) & 0xff) == 0 ? dma_read() : 0)
#define Z80_OUT(cpu, port, d) do { if (((port) & 0xff) == 0) dma_write(d); } while (0)
#define Z80_BUSACK(cpu, state) (dma.busrq_ack = (uint8_t)(state))
#define Z80_REDO(cpu) redo_take()
#ifdef MB_PCHIST
uint32_t mb_pchist[0x10000];
#define Z80_IDLE(cpu, pc) (mb_pchist[pc]++)
#else
// the game's wait for the NMI (01CB: LD A,($6010) / AND A / JR NZ / JR back,
// 36 cycles a turn), taken a slice at a time (lib/z80's README, "Wait loops")
#define MB_IDLE_PC 0x01cb
static void mb_idle(void);
#define Z80_IDLE_IF(cpu, pc) ((pc) == MB_IDLE_PC)
#define Z80_IDLE(cpu, pc) mb_idle()
#endif
#include "z80redo/z80.c"
#ifndef MB_PCHIST
static z80_wait_t idle_loop;
static void mb_idle(void) { z80_idle_wait(0, &idle_loop); }
#endif

// ---- the sound MCU ---------------------------------------------------------------------------
static void ea_set(int state) { snd_ea = state != 0; }
static void snd_irq(int state) { mcs48_set_irq(&snd, state); }

static uint8_t tune_r(uint8_t offset) {
    // retry_access(): the Z80 isn't running (its abort does nothing), but
    // the next access its slice ends at is done again
    if (!z80_sync) z80_redo = true;
    z80_sync = !z80_sync;
    const uint8_t p2 = mb.latch[2];
    if (p2 & 0x80) return mb.latch[0];
    return mb_rom->sound[(p2 & 0x0f) << 8 | offset];
}
static void dac_w(uint8_t a, uint8_t d) {
    if (mb_tap_hook) {
        uint64_t s, as;
        tap_time(&s, &as);
        mb_tap_hook(MB_TAP_DAC, a, d, s, as);
    }
    if (d == mb.dac) return;
#ifdef MB_EXACT_SYNC
    sched_synchronize(dac_cb, d);
#else
    dac_cb(d);                              // (see p2_w)
#endif
}
static void p2_w(uint8_t d) {
#ifdef MB_EXACT_SYNC
    sched_synchronize(latch2_cb, d);
    sched_set_input(IN_SND_EA, (d & 0x20) ? SCHED_CLEAR_LINE : SCHED_ASSERT_LINE);
#else
    // MAME lands P2's latch, its EA line and the DAC through synchronize(),
    // 220 times a frame here. Only the MCU reads them, and it stops after
    // this instruction until they land (the sync aborts its slice), so
    // they're the same applied now, at a sixth of the cost on the cart.
    mb.latch[2] = d;
    snd_ea = !(d & 0x20);
#endif
}

#define MCS48_ROM (snd_ea ? mb_rom->sound : snd_int)
#define MCS48_ROM_MASK 0xfff
#define MCS48_RAM_MASK 0x7f
#define MCS48_P1_R() mb.latch[1]
#define MCS48_P2_R() (mb.latch[2] & 0xef)
#define MCS48_P2_W(d) p2_w(d)
#define MCS48_T0() (mb.latch[3] & 1)
#define MCS48_T1() ((mb.latch[3] >> 1) & 1)
#define MCS48_EXT_R(a) tune_r(a)
#define MCS48_EXT_W(a, d) dac_w(a, d)
#define MCS48_NAME(x) snd48_##x
#ifdef MB_PCHIST
uint32_t mb_mcuhist[0x1000];
#define MCS48_HOOK(m) (mb_mcuhist[(m)->pc & 0xfff]++, 0)
#endif
#define MCS48_API static
#include "mcs48/mcs48.c"

// ---- the scheduler ---------------------------------------------------------------------------
#define SCHED_CPUS D_N
#define SCHED_RUN(d, n) ((d) == D_MAIN ? z80_run(0, n) : snd48_run(&snd, n))
#define SCHED_ABORT(d) do { if ((d) == D_MAIN) z80_abort(0); else mcs48_abort(&snd); } while (0)
#define SCHED_DONE(d) ((d) == D_MAIN ? z80_done(0) : mcs48_done(&snd))
#include "sched/sched.c"

static void nmi_set(int state) { z80_set_nmi(0, state); }
static void busreq_set(int state) { z80_set_busreq(0, state); }

// ---- the screen: 6 MHz pixels, 384 x 264, visible lines 16-239 --------------------------------
#define FRAME_PERIOD ((sched_time_t)(SCHED_SEC / 6000000) * 384 * 264)   // HZ_TO_ATTOSECONDS(6 MHz) * 384 * 264
#define SCANTIME (FRAME_PERIOD / 264)
#define VBLANK_PERIOD (SCANTIME * (264 - 224))
static int tm_vblank_begin, tm_vblank_end, tm_scanline0, tm_sound;
static sched_time_t vblank_start_time;

static void vblank_begin(int param) {
    (void)param;
    vblank_start_time = sched_now();
    mb.frames++;
    if (mb_vblank_hook) mb_vblank_hook();                   // frame_update: the picture, frame_done
    if (mb.nmi_mask) sched_set_input(IN_NMI, SCHED_ASSERT_LINE);   // m_screen_vblank(1): vblank_irq
    sched_timer_adjust(tm_vblank_begin, FRAME_PERIOD, 0, SCHED_NEVER);
    sched_timer_adjust(tm_vblank_end, VBLANK_PERIOD, 0, SCHED_NEVER);
}
static void vblank_end(int param) { (void)param; }
static void scanline0(int param) {
    (void)param;
    sched_timer_adjust(tm_scanline0, FRAME_PERIOD, 0, SCHED_NEVER);
}

// ---- power on ----------------------------------------------------------------------------------
void mb_power_on(const mb_roms_t *roms) {
    mb_rom = roms;
    memset(mb_ram, 0, sizeof mb_ram);
    memset(&mb, 0, sizeof mb);
    mb_ev_head = 0;
    z80_sync = false;
    z80_redo = false;
    mb.snd[0] = mb.snd[1] = mb.snd[2] = 1;                  // TTL_INPUT(SOUNDn, 1)

    // the MCU's program with EA low: its internal ROM (not dumped: MAME's
    // bootstrap, SEL MB1 and JMP 0) below 800, the 6K ROM above
    memset(snd_int, 0, sizeof snd_int);
    snd_int[0] = 0xf5;
    snd_int[1] = 0x04;
    snd_int[2] = 0x00;
    memcpy(snd_int + 0x800, roms->sound + 0x800, 0x800);
    snd_ea = 0;

    // the Z80's pages: ROM, RAM, ROM at F000
    for (int p = 0; p < 256; p++) z80_rd_page[0][p] = NULL, z80_wr_page[0][p] = NULL;
    for (int p = 0x00; p < 0x60; p++) z80_rd_page[0][p] = roms->main + (p << 8);
    for (int p = 0x60; p < 0x78; p++) z80_rd_page[0][p] = z80_wr_page[0][p] = mb_ram + ((p - 0x60) << 8);
    for (int p = 0xf0; p < 0x100; p++) z80_rd_page[0][p] = roms->main + 0x6000 + ((p - 0xf0) << 8);

#ifndef MB_PCHIST
    static const uint8_t idle_code[8] = {0x3a, 0x10, 0x60, 0xa7, 0x20, 0xbe, 0x18, 0xf8};
    idle_loop = (z80_wait_t){0};
    if (!memcmp(roms->main + MB_IDLE_PC, idle_code, sizeof idle_code))
        idle_loop = (z80_wait_t){.turn = 36, .r = 4, .reads = Z80_WAIT_READS_NN, .into_a = 1, .mask = 0xff, .cmp = 0,
                                 .round_if_z = 1, .addr = 0x6010, .at = (uint64_t)1 << 63};
#endif

    sched_init();
    sched_cpu(D_MAIN, MB_Z80_HZ, 1, 1);
    sched_cpu(D_SND, MB_MCU_HZ, 15, 1);
    sched_line(IN_NMI, D_MAIN, SCHED_LINE_NORMAL, 0xff, nmi_set);
    sched_line(IN_BUSREQ, D_MAIN, SCHED_LINE_NORMAL, 0xff, busreq_set);
    sched_line(IN_SND_IRQ, D_SND, SCHED_LINE_NORMAL, 0, snd_irq);
    sched_line(IN_SND_EA, D_SND, SCHED_LINE_NORMAL, 0, ea_set);

    // device_start, in MAME's device order: the Z80, the DMA's timer, the
    // screen's timers, the MCU, the four latches' first synchronize, the
    // walk timers (sound_start), and the sound manager's 50 Hz update
    z80_start(0);
    tm_dma = sched_timer_alloc(dma_clock);
    tm_vblank_begin = sched_timer_alloc(vblank_begin);
    tm_vblank_end = sched_timer_alloc(vblank_end);
    tm_scanline0 = sched_timer_alloc(scanline0);
    vblank_start_time = 0;
    sched_timer_adjust(tm_vblank_begin, FRAME_PERIOD, 0, SCHED_NEVER);      // time_until_vblank_start()
    sched_timer_adjust(tm_scanline0, 24 * SCANTIME, 0, SCHED_NEVER);        // time_until_pos(0)
    mcs48_init(&snd);
    for (int i = 0; i < 4; i++) sched_synchronize(nop_cb, 0);
    tm_walk[0] = sched_timer_alloc(walk_off);
    tm_walk[1] = sched_timer_alloc(walk_off);
    tm_sound = sched_timer_alloc(nop_cb);
    sched_timer_adjust(tm_sound, SCHED_SEC / 50, 0, SCHED_SEC / 50);

    // the machine's reset: the Z80, the DMA, the MCU (its ports to FF),
    // then the driver's sound_reset
    sched_reset_cpu(D_MAIN);
    z80_reset(0);
    dma_reset();
    sched_reset_cpu(D_SND);
    snd48_reset(&snd);
    mb.latch[0] = mb.latch[1] = mb.latch[3] = 0;
}

void mb_run_to(uint64_t tick) { sched_run_to(tick, MB_Z80_HZ); }
uint64_t mb_now(void) { return sched_ticks(sched_base(), MB_Z80_HZ); }

void mb_video(mb_video_t *v) {
    memcpy(v->vram, mb_ram + 0x1400, 0x400);
    memcpy(v->spr, mb_ram + 0x1000, 0x400);
    v->gfx_bank = mb.gfx_bank;
    v->pal_bank = mb.pal_bank;
    v->flip = mb.flip;
    v->scroll = mb.scroll;
}

void mb_z80_regs(mb_z80_regs_t *r) {
    z80_regs_t z;
    z80_regs(0, &z);
    r->pc = z.pc; r->sp = z.sp; r->af = z.af; r->bc = z.bc; r->de = z.de; r->hl = z.hl; r->ix = z.ix; r->iy = z.iy;
}
void mb_mcu_regs(mb_mcu_regs_t *r) {
    r->pc = snd.pc;
    r->a = snd.a;
    r->p1 = snd.p1;
    r->p2 = snd.p2;
    r->timer = snd.timer;
    r->ea = snd_ea;
    r->ram = snd.ram;
}

// ---- the palette: compute_res_net_all (src/emu/video/resnet.cpp) for the
// Nintendo monitor, then palette_t::normalize_range(0, 255) --------------------------------
static int res_net(int inputs, int amp_darlington, double rbias, int num, const double *R) {
    const double vcc = 5.0, vBias = 5.0, vOL = 0.05, vOH = 4.0, ttlHRes = 50;
    const double minout = amp_darlington ? 0.7 : 0.0, cut = amp_darlington ? 0.0 : 0.7;
    double rTotal = 0.0, v = 0.0;
    int OpenCol = 0;
    for (int i = 0; i < num; i++)
        if (!((inputs >> i) & 1)) {
            rTotal += 1.0 / R[i];
            v += vOL / R[i];
        }
    rTotal += 1.0 / rbias;
    v += vBias / rbias;
    if (v / rTotal > vOH) OpenCol = 1;
    for (int i = 0; i < num; i++)
        if (((inputs >> i) & 1) && !OpenCol) {
            rTotal += 1.0 / (R[i] + ttlHRes);
            v += vOH / (R[i] + ttlHRes);
        }
    rTotal = 1.0 / rTotal;
    v *= rTotal;
    v = v - cut > minout ? v - cut : minout;
    // RES_NET_MONITOR_SANYO_EZV20
    v = vcc - v;
    v = v - 0.7 > 0 ? v - 0.7 : 0;
    v = v < vcc - 2 * 0.7 ? v : vcc - 2 * 0.7;
    v = v / (vcc - 1.4);
    v = v * vcc;
    return (int)(v * 255 / vcc + 0.4);
}

static inline uint8_t clamp8(int32_t v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

void mb_palette(const uint8_t *prom, uint32_t rgb[256]) {
    static const double rg[3] = {1000, 470, 220}, b[2] = {470, 220};
    uint8_t c[256][3];
    for (int i = 0; i < 256; i++) {
        const uint8_t p = prom[i];
        c[i][0] = (uint8_t)res_net((p >> 5) & 7, 1, 470, 3, rg);
        c[i][1] = (uint8_t)res_net((p >> 2) & 7, 1, 470, 3, rg);
        c[i][2] = (uint8_t)res_net(p & 3, 0, 680, 2, b);
    }
    int32_t ymin = 1000 * 255, ymax = 0;
    for (int i = 0; i < 256; i++) {
        const int32_t y = 299 * c[i][0] + 587 * c[i][1] + 114 * c[i][2];
        if (y < ymin) ymin = y;
        if (y > ymax) ymax = y;
    }
    const int32_t tmin = 0, tmax = 255;
    for (int i = 0; i < 256; i++) {
        const int32_t y = 299 * c[i][0] + 587 * c[i][1] + 114 * c[i][2];
        const int32_t u = ((int32_t)c[i][2] - y / 1000) * 492 / 1000;
        const int32_t v = ((int32_t)c[i][0] - y / 1000) * 877 / 1000;
        const int32_t target = tmin + ((y - ymin) * (tmax - tmin + 1)) / (ymax - ymin);
        const uint8_t r = clamp8(target + 1140 * v / 1000);
        const uint8_t g = clamp8(target - 395 * u / 1000 - 581 * v / 1000);
        const uint8_t bb = clamp8(target + 2032 * u / 1000);
        rgb[i] = (uint32_t)r << 16 | (uint32_t)g << 8 | bb;
    }
}

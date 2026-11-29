// SPDX-License-Identifier: BSD-3-Clause
// test/bench.c -- the Mario Bros. board for tools/armcount: a list's work
// a mark (tools/armcount/bench.c's template).
//
//   tools/armcount/build.sh /tmp/mb.elf test/bench.c src/mbroms.c lib/arcade/arcroms.c \
//       sdk/firmware/revc/sdk/swzip.c --hot src/mb.c -- -Isrc -Ilib -Ilib/arcade
//   ~/armcount-venv/bin/python3 tools/armcount/armcount.py /tmp/mb.elf \
//       --load bench_data=mario.zip --load bench_script=test/mario/play1.script --lists 1800 --from 400
#include <stdint.h>
#include <string.h>

#include "arclist.h"
#include "arcrun.h"
#include "benchclock.h"
#include "mb.h"
#include "mbroms.h"

uint8_t bench_data[96 * 1024];
char bench_script[16 * 1024];           // test/mario/*.script, as text

static mb_roms_t roms;
static arc_run_t run;
static uint32_t frame_no;
static const char *sp;

// the script's events up to the board's frame (as the Mac host applies them)
static unsigned held0, held1;
static void vblank(void) {
    frame_no = mb.frames;
    for (;;) {
        while (*sp == '#' || *sp == '\n') { while (*sp && *sp != '\n') sp++; if (*sp) sp++; }
        if (!*sp) break;
        const char *p = sp;
        unsigned f = 0, v = 0;
        while (*p >= '0' && *p <= '9') f = f * 10 + (unsigned)(*p++ - '0');
        if (f > frame_no) break;
        while (*p == ' ') p++;
        const int p1 = p[2] == '1';
        p += 3;
        while (*p == ' ') p++;
        for (;; p++) {
            const int c = *p;
            if (c >= '0' && c <= '9') v = v * 16 + (unsigned)(c - '0');
            else if (c >= 'a' && c <= 'f') v = v * 16 + (unsigned)(c - 'a' + 10);
            else break;
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
        sp = p;
        if (p1) held1 = v; else held0 = v;
    }
    mb_in0 = (uint8_t)held0;
    mb_in1 = (uint8_t)held1;
}

static void bench_list(void) {
    mb_run_to(arc_run_next(&run));
}

#ifdef BENCH_HOST
#include <stdio.h>
#include <stdlib.h>
void bench_mark(void) {
    static uint32_t lists, limit, t0;
    if (!limit) {
        const char *n = getenv("BENCH_LISTS");
        limit = n && atoi(n) > 0 ? (uint32_t)atoi(n) : 600;
        t0 = bench_us();
    }
    if (++lists >= limit) {
        printf("%u lists in %u ms on this computer, frame %u\n", (unsigned)lists, (unsigned)((bench_us() - t0) / 1000), (unsigned)frame_no);
        exit(0);
    }
}
#else
void __attribute__((noinline)) bench_mark(void) { __asm volatile("" ::: "memory"); }
#endif

// arcroms' card reader, not used here
#include "cvsd.h"
int fs_open(fs_t *fs, const fs_file_t *f) { (void)fs; (void)f; return 0; }
int fs_dir_next(fs_t *fs, fs_dir_t *d, fs_file_t *e) { (void)fs; (void)d; (void)e; return 0; }
int fs_find(fs_t *fs, const char *path, fs_file_t *e) { (void)fs; (void)path; (void)e; return 0; }
int fs_dir_open_path(fs_t *fs, fs_dir_t *d, const char *path) { (void)fs; (void)d; (void)path; return 0; }
uint32_t fs_lba(fs_t *fs, uint32_t sec) { (void)fs; (void)sec; return 0; }

int main(void) {
    static uint8_t scratch[0x6000];
    arc_rom_t list[MB_NROMS];
    mb_rom_list(&roms, list);
    const uint32_t size = arc_zip_size(bench_data, sizeof bench_data);
    if (arc_roms_take_mem(bench_data, size, list, MB_NROMS, 0, scratch, sizeof scratch) != ARC_ROMS_ALL(MB_NROMS)) for (;;) {}
    sp = bench_script;
    mb_vblank_hook = vblank;
    mb_power_on(&roms);
    arc_run_start(&run, mb_now(), ARC_CYCLES_Q16(MB_Z80_HZ), 2600, 4);
    for (;;) {
        bench_list();
        bench_mark();
    }
}

#ifndef BENCH_HOST
extern uint32_t __stack_top;
void __attribute__((naked, noreturn)) _start(void) {
    __asm volatile("ldr sp, =__stack_top\n bl main\n b .");
}
void *_sbrk(int n) { (void)n; return (void *)-1; }
#endif

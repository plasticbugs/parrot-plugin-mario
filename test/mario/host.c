// SPDX-License-Identifier: BSD-3-Clause
// test/mario/host.c -- the board model (src/mb.c) on the Mac, writing the
// records test/mario/mario.desc describes, for tools/mame-compare.
//
//   host -roms mario.zip -frames N [-dump F] [-pix F -pixevery N] [-taps F]
//        [-script F] [-events F] [-png-at N F]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mame_compare.h"
#include "mb.h"
#include "mbroms.h"
#include "mbvideo.h"
#include "mbsound.h"
#include "arclist.h"
#include "arcrun.h"

// arcroms' card reader, not used here (the zip is read into memory)
int fs_open(fs_t *fs, const fs_file_t *f) { (void)fs; (void)f; return 0; }
int fs_dir_next(fs_t *fs, fs_dir_t *d, fs_file_t *e) { (void)fs; (void)d; (void)e; return 0; }
int fs_find(fs_t *fs, const char *path, fs_file_t *e) { (void)fs; (void)path; (void)e; return 0; }
int fs_dir_open_path(fs_t *fs, fs_dir_t *d, const char *path) { (void)fs; (void)d; (void)path; return 0; }
uint32_t fs_lba(fs_t *fs, uint32_t sec) { (void)fs; (void)sec; return 0; }

static mb_roms_t roms;
static uint32_t pal[256];
static uint8_t pens[MBV_W * MBV_H];
static uint32_t rgb[MBV_W * MBV_H];
static FILE *dump, *pixf, *taps, *evf;
static uint32_t pixevery, nframes;
static mc_script_t script;
static int script_at;
static unsigned held0, held1;

static void tap(int which, uint16_t addr, uint8_t data, uint64_t secs, uint64_t attos) {
    if (!taps || mb.frames >= nframes) return;
    mc_tap_at(taps, which == MB_TAP_IO ? "io" : "dac", mb.frames, addr, data, (int64_t)secs, (int64_t)attos);
}

static void vblank(void) {
    const uint32_t n = mb.frames;
    if (n > nframes) return;
    // frame_done sees the picture drawn at the VBLANK before
    if (pixf && pixevery && n % pixevery == 0) {
        for (int i = 0; i < MBV_W * MBV_H; i++) rgb[i] = pal[pens[i]];
        mc_pix(pixf, n, MBV_W, MBV_H, rgb);
    }
    mb_video_t v;
    mb_video(&v);
    mbv_draw(&v, roms.gfx1, roms.gfx2, pens);
    if (dump) {
        mb_z80_regs_t z;
        mb_mcu_regs_t s;
        mb_z80_regs(&z);
        mb_mcu_regs(&s);
        mc_begin(dump, "MBFR", n);
        mc_bytes(dump, mb_ram, 0x1000);
        mc_bytes(dump, mb_ram + 0x1000, 0x400);
        mc_bytes(dump, mb_ram + 0x1400, 0x400);
        mc_u16(dump, z.pc); mc_u16(dump, z.sp); mc_u16(dump, z.af); mc_u16(dump, z.bc);
        mc_u16(dump, z.de); mc_u16(dump, z.hl); mc_u16(dump, z.ix); mc_u16(dump, z.iy);
        mc_u16(dump, s.pc); mc_u8(dump, s.a); mc_u8(dump, s.p1); mc_u8(dump, s.p2); mc_u8(dump, s.timer); mc_u8(dump, s.ea);
        mc_bytes(dump, s.ram, 0x80);
        mc_u8(dump, mb.gfx_bank);
        mc_u8(dump, mb.pal_bank);
        mc_u8(dump, mb.nmi_mask);
    }
    // this frame's inputs: the game reads them from the next frame on
    while (script_at < script.n && script.ev[script_at].frame <= n) {
        const mc_event_t *e = &script.ev[script_at++];
        if (!strcmp(e->name, "in0")) held0 = mc_apply(held0, 0x73, e->value);
        else if (!strcmp(e->name, "in1")) held1 = mc_apply(held1, 0x73, e->value);
        else if (!strcmp(e->name, ":IN0")) held0 = e->value;
        else if (!strcmp(e->name, ":IN1")) held1 = e->value;
        else if (!strcmp(e->name, ":DSW")) mb_dsw = (uint8_t)e->value;
    }
    mb_in0 = (uint8_t)held0;
    mb_in1 = (uint8_t)held1;
}

int main(int argc, char **argv) {
    const char *zip = NULL, *dpath = NULL, *ppath = NULL, *tpath = NULL, *spath = NULL, *epath = NULL, *s16path = NULL;
    nframes = 600;
    for (int i = 1; i < argc; i += 2) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!v) { fprintf(stderr, "host: %s needs a value\n", a); return 2; }
        if (!strcmp(a, "-roms")) zip = v;
        else if (!strcmp(a, "-frames")) nframes = (uint32_t)atoi(v);
        else if (!strcmp(a, "-dump")) dpath = v;
        else if (!strcmp(a, "-pix")) ppath = v;
        else if (!strcmp(a, "-pixevery")) pixevery = (uint32_t)atoi(v);
        else if (!strcmp(a, "-taps")) tpath = v;
        else if (!strcmp(a, "-script")) spath = v;
        else if (!strcmp(a, "-events")) epath = v;
        else if (!strcmp(a, "-s16")) s16path = v;
        else { fprintf(stderr, "host: %s?\n", a); return 2; }
    }
    if (!zip) { fprintf(stderr, "host: -roms mario.zip\n"); return 2; }
    FILE *zf = fopen(zip, "rb");
    if (!zf) { perror(zip); return 1; }
    fseek(zf, 0, SEEK_END);
    const long zsize = ftell(zf);
    fseek(zf, 0, SEEK_SET);
    uint8_t *zbuf = malloc((size_t)zsize);
    if (fread(zbuf, 1, (size_t)zsize, zf) != (size_t)zsize) { perror(zip); return 1; }
    fclose(zf);
    arc_rom_t list[MB_NROMS];
    mb_rom_list(&roms, list);
    static uint8_t scratch[0x10000];
    const uint32_t found = arc_roms_take_mem(zbuf, (uint32_t)zsize, list, MB_NROMS, 0, scratch, sizeof scratch);
    if (found != ARC_ROMS_ALL(MB_NROMS)) {
        const char *first;
        fprintf(stderr, "host: %d ROMs missing, first %s\n", arc_roms_missing(list, MB_NROMS, found, &first), first);
        return 1;
    }
    free(zbuf);
    mb_palette(roms.prom, pal);
    if (mc_script_load(spath, &script) != 0) { perror(spath); return 1; }
    if (dpath && !(dump = fopen(dpath, "wb"))) { perror(dpath); return 1; }
    if (ppath && !(pixf = fopen(ppath, "wb"))) { perror(ppath); return 1; }
    if (ppath) mc_pix_rot(ppath, 0, 0, 0);
    if (tpath && !(taps = fopen(tpath, "w"))) { perror(tpath); return 1; }
    if (epath && !(evf = fopen(epath, "wb"))) { perror(epath); return 1; }
    mb_vblank_hook = vblank;
    mb_tap_hook = tap;
    mb_power_on(&roms);
    FILE *s16 = NULL;
    if (s16path && !(s16 = fopen(s16path, "wb"))) { perror(s16path); return 1; }
    // a list at a time, as the cart runs it (lib/arcade's arcrun.h): the
    // board to the list's end, then its samples, `lead` behind
    mbs_init();
    arc_run_t run;
    arc_run_start(&run, mb_now(), ARC_CYCLES_Q16(MB_Z80_HZ), 2600, 4);
    const uint64_t t0_q16 = (run.start * (MB_EV_HZ / MB_Z80_HZ)) << 16;
    uint32_t ev_done = 0;
    while (mb.frames < nframes) {
        mb_run_to(arc_run_next(&run));
        int16_t pcm[ARC_PCM_N];
        mbs_render(pcm, ARC_PCM_N, t0_q16 + (uint64_t)run.lists * run.cycles_q16 * (MB_EV_HZ / MB_Z80_HZ));
        if (s16) fwrite(pcm, 2, ARC_PCM_N, s16);
        if (evf) {
            for (; ev_done < mb_ev_head; ev_done++) {
                const mb_event_t *e = &mb_ev[ev_done % MB_EVENTS];
                fwrite(&e->t, 8, 1, evf);
                fputc(e->what, evf);
                fputc(e->v, evf);
            }
        }
    }
    if (dump) fclose(dump);
    if (pixf) fclose(pixf);
    if (taps) fclose(taps);
    if (evf) fclose(evf);
    if (s16) fclose(s16);
    return 0;
}

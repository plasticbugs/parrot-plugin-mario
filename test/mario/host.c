// SPDX-License-Identifier: BSD-3-Clause
// test/mario/host.c -- the board model (src/mb.c) on the Mac, writing the
// records test/mario/mario.desc describes, for tools/mame-compare.
//
//   host -roms mario.zip -frames N [-dump F] [-pix F -pixevery N] [-taps F]
//        [-script F] [-events F] [-s16 F] [-tms F] [-nvram F] [-nvout F]
//
// -tms F: the console's picture (src/mbtms.c) every -pixevery frames, as a
// .pix of 256 x 192, and a check that its pens are mbvideo.c's.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mame_compare.h"
#include "mb.h"
#include "mbroms.h"
#include "mbvideo.h"
#include "mbsound.h"
#include "mbtms.h"
#include "arcscreen.h"
#include "scfit.h"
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
static FILE *dump, *pixf, *taps, *evf, *tmsf;
static arc_screen_t screen;
static uint8_t tms_px[ARC_W * ARC_H];
static uint32_t tms_rgb[ARC_W * ARC_H];
static int tms_first = 1;
// the check: every output line as the whole picture gives it, and the lines mbtms.c made
static uint8_t ref_out[ARC_H][MBV_W], got_out[ARC_H][MBV_W], made[ARC_H];
static scfit_squeeze_t ref_q;
static int16_t ref_hud[MBV_W];
static void line_hook(int r, const uint8_t *line) {
    memcpy(got_out[r], line, MBV_W);
    made[r] = 1;
}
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
    if (tmsf) {
        // mbtms.c's lines, made only where the picture changed, against the
        // whole picture (mbvideo.c's) squeezed the same way: a line made must
        // be the whole picture's, and a line not made must be the same as before
        memset(made, 0, sizeof made);
        mbt_draw(&screen, &v, tms_first);
        tms_first = 0;
        for (int r = 0; r < ARC_H; r++) {
            uint8_t want[MBV_W];
            if (r < MBT_KEEP_TOP) {
                for (int x = 0; x < MBV_W; x++) want[x] = ref_hud[x] < 0 ? 0 : pens[r * MBV_W + ref_hud[x]];
            } else {
                scfit_squeeze_row(&ref_q, pens, MBV_W, MBV_W, r, want);
            }
            if (made[r] ? memcmp(got_out[r], want, MBV_W) != 0 : memcmp(ref_out[r], want, MBV_W) != 0) {
                fprintf(stderr, "host: frame %u: output line %d %s\n", n, r, made[r] ? "made wrong" : "changed but not made");
                exit(1);
            }
            memcpy(ref_out[r], want, MBV_W);
        }
        if (getenv("MB_PENS") && n == (uint32_t)atoi(getenv("MB_PENS"))) {
            static unsigned cnt[256];
            for (int i = 0; i < MBV_W * MBV_H; i++) cnt[pens[i]]++;
            for (int i = 0; i < 256; i++)
                if (cnt[i]) printf("pen %3d  %06x  tms %2d  %u px\n", i, (unsigned)pal[i], mbt_colour[i], cnt[i]);
        }
        if (pixevery && n % pixevery == 0) {
            arc_screen_wanted(&screen, tms_px);
            for (int i = 0; i < ARC_W * ARC_H; i++) tms_rgb[i] = arc_tms_rgb[tms_px[i]];
            mc_pix(tmsf, n, ARC_W, ARC_H, tms_rgb);
        }
    }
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
    const char *zip = NULL, *dpath = NULL, *ppath = NULL, *tpath = NULL, *spath = NULL, *epath = NULL, *s16path = NULL, *tpath2 = NULL, *nvin = NULL, *nvout = NULL;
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
        else if (!strcmp(a, "-tms")) tpath2 = v;
        else if (!strcmp(a, "-nvram")) nvin = v;
        else if (!strcmp(a, "-nvout")) nvout = v;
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
    if (tpath2) {
        if (!(tmsf = fopen(tpath2, "wb"))) { perror(tpath2); return 1; }
        mc_pix_rot(tpath2, 0, 0, 0);
        arc_screen_init(&screen);
        mbt_init(pal, &roms);
        mbt_line_hook = line_hook;
        scfit_squeeze_init(&ref_q, MBV_H, ARC_H, MBT_KEEP_TOP, 0);
        static const scfit_span_t groups[] = {{0, 80}, {90, 78}, {178, 78}};
        scfit_hud_map(ref_hud, MBV_W, groups, 3, 6);
    }
    mb_vblank_hook = vblank;
    mb_tap_hook = tap;
    mb_power_on(&roms);
    if (nvin) {                             // MAME's nvram file: 6800-6FFF
        FILE *f = fopen(nvin, "rb");
        if (!f || fread(mb_ram + 0x800, 1, 0x800, f) != 0x800) { perror(nvin); return 1; }
        fclose(f);
    }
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
                const uint64_t t = mb_event_time(e, mb_event_now());
                fwrite(&t, 8, 1, evf);
                fputc(e->what, evf);
                fputc(e->v, evf);
            }
        }
    }
    fprintf(stderr, "host: at most %u sound events waiting (room for %u)\n", mbs_most_pending, MB_EVENTS);
    if (dump) fclose(dump);
    if (pixf) fclose(pixf);
    if (taps) fclose(taps);
    if (evf) fclose(evf);
    if (s16) fclose(s16);
    if (tmsf) {
        fclose(tmsf);
        fprintf(stderr, "host: %u pictures, %u bands made (%.1f a picture), %u whole\n", mbt_stat_pictures,
                mbt_stat_bands, (double)mbt_stat_bands / mbt_stat_pictures, mbt_stat_full);
    }
    if (nvout) {
        FILE *f = fopen(nvout, "wb");
        if (!f || fwrite(mb_ram + 0x800, 1, 0x800, f) != 0x800) { perror(nvout); return 1; }
        fclose(f);
    }
    return 0;
}

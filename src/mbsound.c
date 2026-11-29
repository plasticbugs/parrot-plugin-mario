// SPDX-License-Identifier: BSD-3-Clause
// mbsound.c -- Mario Bros.' sound board, after MAME 0.288's netlist
// (src/mame/nintendo/nl_mario.cpp, copyright-holders Couriersud) and its
// parts' models (src/lib/netlist/devices: nld_74123, nld_74ls629,
// nld_4020, nld_r2r_dac). BSD-3-Clause, as MAME's.
//
// MAME solves the whole circuit. Here each part is the closed form of
// what the circuit does with it, worked a sub-sample at a time:
//
//   - the DAC (R2R, 3.4 V over 256) into the LM3900 stages: a gain of
//     -R35/R34, then the multiple-feedback low-pass R37 R38 R39 C18 C30
//     (3.06 kHz, Q 0.35), as a bilinear biquad;
//   - each walk sound: SOUNDn's rising edge fires a 74123 (retriggered by
//     the next), whose output gates the XOR of two 74LS629s and, through an
//     inverter, charges the RC their control voltage comes from; the VCOs'
//     frequency is MAME's fitted polynomial of that voltage;
//   - the skid sound: the same with one VCO, XORed with Q4 of a CD4020
//     counting a second VCO, whose control voltage follows the counter's
//     Q12 (a slow wobble);
//   - the mix: the four outputs through R40 R20 R19 R41 to C31, loaded by
//     the emitter follower (Q10), and its coupling capacitors.
//
// Logic levels are the netlist's 74XX family: 0.1 V low, 4.0 V high.
#include "mbsound.h"

#include <math.h>
#include <string.h>

#include "mb.h"

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define MBS_HOT __attribute__((section(".time_critical.mbs")))
#else
#define MBS_HOT
#endif

#define SUB 2                               // sub-steps a sample
#define VLO 0.1f
#define VHI 4.0f
#ifndef MB_TW_K
#define MB_TW_K 0.1575f
#endif
#define VE_REST 0.40f                       // Q10's emitter at rest
#define VE_SAT 0.614f                       // and at most

// ---- the 74LS629: frequency (Hz) at FC volts, RNG at 5 V, 0.1 uF; scaled by 0.1 uF / C
static float vco_hz(float v) {
    const float k1 = 1.9904769024796283E+03f, k2 = 1.2070059213983407E+03f, k3 = 1.3266985579561108E+03f,
                k4 = -1.5500979825922698E+02f, k5 = 2.8184536266938172E+00f, k6 = -2.3503421582744556E+02f,
                k7 = -3.3836786704527788E+02f, k8 = -1.3569136703258670E+02f, k9 = 2.9914575453819188E+00f,
                k10 = 1.6855569086173170E+00f, r = 5.0f;
    const float v2 = v * v, v3 = v2 * v, v4 = v3 * v;
    return k1 + k2 * v + k3 * v2 + k4 * v3 + k5 * v4 + r * (k6 + k7 * v + k8 * v2 + k9 * v3 + k10 * v4);
}

// two square waves as phases in half-periods (level: the half's parity),
// rates in half-periods a second: the time their XOR is high over dt
static MBS_HOT float xor_high(float *h1, float r1, float *h2, float r2, float dt) {
    float a = *h1, b = *h2, high = 0.0f;
    int la = (int)a, lb = (int)b;
    while (dt > 0.0f) {
        const float ta = ((float)(la + 1) - a) / r1, tb = ((float)(lb + 1) - b) / r2;
        float step;
        if (ta <= tb && ta <= dt) {
            step = ta;
            a = (float)(la + 1);
            b += step * r2;
        } else if (tb < ta && tb <= dt) {
            step = tb;
            b = (float)(lb + 1);
            a += step * r1;
        } else {
            step = dt;
            a += step * r1;
            b += step * r2;
        }
        if ((la ^ lb) & 1) high += step;
        dt -= step;
        if (a >= 2.0f) a -= 2.0f;
        if (b >= 2.0f) b -= 2.0f;
        la = (int)a;
        lb = (int)b;
    }
    *h1 = a;
    *h2 = b;
    return high;
}
static inline float wrap2(float h) {
    if (h >= 2.0f) h -= 2.0f * (float)(int)(h * 0.5f);
    return h;
}

// ---- a 74123 gating VCOs ----------------------------------------------------------------
typedef struct {
    float tw;                               // the pulse's length (s)
    float left;                             // what's left of it (s; 0 off)
    float v;                                // the control voltage
    float on_v, on_tau, off_v, off_tau;     // the RC's target and time constant, pulse on and off
    float s1, s2;                           // the VCOs' scale: 0.1 uF / C
    float h1, h2;                           // their phases (half-periods)
    float r1, r2;                           // their rates this sub-step
} gen_t;

static void gen_set(gen_t *g, float r_ext, float c_ext, float r_rc, float c_rc, float r_load, bool on_high, float c1,
                    float c2) {
    memset(g, 0, sizeof *g);
    // The pulse: MAME's 74123 (nld_74123.cpp) discharges C through the
    // diode until RC falls under 2.0 V, leaving C near 2.65 V, then charges
    // it through R to 3.0 V: about 0.16 R C. 0.1575 matches MAME's
    // -wavwrite best (the skid's pulses are 35 ms). A trigger in the pulse
    // starts it again.
    g->tw = MB_TW_K * r_ext * c_ext;
    // the RC from a 74XX output (130 ohm high, 1 ohm low) loaded by the VCOs' 90 kohm
    const float hi_r = r_rc + 130.0f, lo_r = r_rc + 1.0f;
    const float hi_v = VHI * r_load / (r_load + hi_r), lo_v = VLO * r_load / (r_load + lo_r);
    const float hi_tau = c_rc * hi_r * r_load / (hi_r + r_load), lo_tau = c_rc * lo_r * r_load / (lo_r + r_load);
    g->on_v = on_high ? hi_v : lo_v;
    g->on_tau = on_high ? hi_tau : lo_tau;
    g->off_v = on_high ? lo_v : hi_v;
    g->off_tau = on_high ? lo_tau : hi_tau;
    g->v = g->off_v;
    g->s1 = 0.1e-6f / c1;
    g->s2 = c2 > 0.0f ? 0.1e-6f / c2 : 0.0f;
}
static inline void gen_rates(gen_t *g) {
    const float f = vco_hz(g->v);
    g->r1 = 2.0f * f * g->s1;
    g->r2 = 2.0f * f * g->s2;
}
// the RC over dt with the pulse on for `on` of it
static inline void gen_rc(gen_t *g, float on, float dt) {
    if (on > 0.0f) g->v += (g->on_v - g->v) * on / g->on_tau;
    if (dt > on) g->v += (g->off_v - g->v) * (dt - on) / g->off_tau;
}

static gen_t walk[2], skid;
static float skid_rb, skid_hq4, skid_vb, skid_bs;   // the skid's counter: its clock VCO's rate, Q4's phase, its control voltage

// ---- the DAC's filter and the mix ---------------------------------------------------------
static float bq_b0, bq_b1, bq_b2, bq_a1, bq_a2, bq_x1, bq_x2, bq_y1, bq_y2;
static float mix_a, mix_y, hp1_a, hp1_x, hp1_y, hp2_a, hp2_x, hp2_y;
static float mix_k, out_k;

// ---- the events and time --------------------------------------------------------------------
static uint32_t ev_rd;
static uint64_t t_q16;                      // the time rendered to (MB_EV_HZ ticks << 16)
static uint8_t dac_v, snd_v[3];
static float sec_per_tick;

void mbs_init(void) {
    ev_rd = mb_ev_head;
    t_q16 = (uint64_t)mb_event_now() << 16;
    dac_v = 0;
    snd_v[0] = snd_v[1] = snd_v[2] = 1;
    sec_per_tick = 1.0f / (float)MB_EV_HZ;
    // walk: Mario 27k 4.7u, RC 4.7k 10u, VCOs 3.9n 22n; Luigi 30k 4.7u, 4.7k 4.7u, 39n 6.8n (two VCOs: 45k)
    gen_set(&walk[0], 27e3f, 4.7e-6f, 4.7e3f, 10e-6f, 45e3f, true, 3.9e-9f, 22e-9f);
    gen_set(&walk[1], 30e3f, 4.7e-6f, 4.7e3f, 4.7e-6f, 45e3f, true, 39e-9f, 6.8e-9f);
    // skid: 47k 4.7u; 4K_A (0.022u) from C44 3.3u through R65 10k, from the inverted pulse
    gen_set(&skid, 47e3f, 4.7e-6f, 10e3f, 3.3e-6f, 90e3f, false, 0.022e-6f, 0.0f);
    skid_bs = 0.1e-6f / 0.0047e-6f;         // 4K_B, 0.0047 uF
    skid_vb = VHI * 90e3f / (90e3f + 20.13e3f);
    skid_hq4 = 0.0f;

    // the sub-step's rate
    const float fs = (float)SUB * 100.0f * 3579545.0f / 60359.0f;
    // the MFB low-pass, R37 750k R39 750k R38 360k C18 100p C30 100p, prewarped at its w0
    {
        const float r1 = 750e3f, r2 = 750e3f, r3 = 360e3f, c1 = 100e-12f, c2 = 100e-12f;
        const float w0 = 1.0f / sqrtf(r2 * r3 * c1 * c2), bw = (1.0f / c1) * (1.0f / r1 + 1.0f / r2 + 1.0f / r3);
        const float k = w0 / tanf(w0 / (2.0f * fs));      // bilinear, exact at w0
        const float g = (r2 / r1) * w0 * w0;                // the gain at DC: R2/R1
        const float a0 = k * k + bw * k + w0 * w0;
        bq_b0 = g / a0;
        bq_b1 = 2.0f * g / a0;
        bq_b2 = g / a0;
        bq_a1 = (2.0f * w0 * w0 - 2.0f * k * k) / a0;
        bq_a2 = (k * k - bw * k + w0 * w0) / a0;
    }
    bq_x1 = bq_x2 = bq_y1 = bq_y2 = 0.0f;
    // the mix: 22k 22k 22k 100k to C31 (0.022 uF), loaded by Q10's base
    // (R42 || R43 || (Bf 400 + 1) x ~145 ohm at the emitter)
    const float rt = 1.0f / (3.0f / 22e3f + 1.0f / 100e3f), rl = 19.8e3f;
    mix_k = rl / (rt + rl);
    const float tau = 0.022e-6f * rt * rl / (rt + rl);
    mix_a = 1.0f - expf(-1.0f / (fs * tau));
    mix_y = 0.0f;
    // C32 1u into the base's ~14.5k, C47 4.7u into VR1 10k
    hp1_a = expf(-1.0f / (fs * 1e-6f * 19.8e3f));
    hp2_a = expf(-1.0f / (fs * 4.7e-6f * 10e3f));
    hp1_x = hp1_y = hp2_x = hp2_y = 0.0f;
    // volts at VR1 to MAME's samples (the stream's 150000 / 32768, the route's 0.5)
    out_k = 150000.0f / 32768.0f * 0.5f * 32768.0f;
}

// the generators over a segment of dt seconds
static MBS_HOT void gens_run(float dt, float *hw0, float *hw1, float *hsk) {
    for (int i = 0; i < 2; i++) {
        gen_t *g = &walk[i];
        const float on = g->left < dt ? g->left : dt;
        if (on > 0.0f) {
            *(i ? hw1 : hw0) += xor_high(&g->h1, g->r1, &g->h2, g->r2, on);
            g->left -= on;
        }
        if (dt > on) {
            g->h1 = wrap2(g->h1 + g->r1 * (dt - on));
            g->h2 = wrap2(g->h2 + g->r2 * (dt - on));
        }
        gen_rc(g, on, dt);
    }
    // the skid: 4K_A against Q4 (4K_B / 16), the counter always counting
    gen_t *g = &skid;
    const float on = g->left < dt ? g->left : dt;
    const float rq4 = skid_rb / 8.0f;       // Q4's half-periods a second: 8 of 4K_B's cycles each
    if (on > 0.0f) {
        *hsk += xor_high(&g->h1, g->r1, &skid_hq4, rq4, on);
        g->left -= on;
    }
    if (dt > on) {
        g->h1 = wrap2(g->h1 + g->r1 * (dt - on));
        skid_hq4 += rq4 * (dt - on);
    }
    if (skid_hq4 >= 512.0f) skid_hq4 -= 512.0f;     // Q12's whole period: 4096 cycles, 512 of Q4's halves
    gen_rc(g, on, dt);
    // 4K_B's control voltage: Q12 (bit 11: Q4's half-period 256 and up) inverted, through R64 20k into C43 3.3u
    const bool q12 = skid_hq4 >= 256.0f;
    const float tb = q12 ? VLO * 90e3f / (90e3f + 20.001e3f) : VHI * 90e3f / (90e3f + 20.13e3f);
    skid_vb += (tb - skid_vb) * dt / (3.3e-6f * (20.1e3f * 90e3f / 110.1e3f));
}

static MBS_HOT void apply(const mb_event_t *e) {
    switch (e->what) {
    case MB_EV_DAC: dac_v = e->v; break;
    default: {
        const int n = e->what - MB_EV_SND0;
        // the 74123 fires on B's rising edge (A held low)
        gen_t *g = n < 2 ? &walk[n] : &skid;
        if (!snd_v[n] && e->v) g->left = g->tw;
        snd_v[n] = e->v;
        break;
    }
    }
}

uint32_t mbs_most_pending;

MBS_HOT void mbs_render(int16_t *out, int n, uint64_t t_end_q16) {
    // events not played yet: more than mb_ev holds, and the oldest are
    // gone (too many for the ring: the sound skips them)
    const uint32_t pending = mb_ev_head - ev_rd;
    if (pending > mbs_most_pending) mbs_most_pending = pending;
    if (pending > MB_EVENTS) ev_rd = mb_ev_head - MB_EVENTS;
    if (t_end_q16 <= t_q16 || n <= 0) {
        for (int i = 0; i < n; i++) out[i] = 0;
        return;
    }
    const uint64_t span = t_end_q16 - t_q16;
    const uint64_t sub_q16 = span / (uint64_t)(n * SUB);
    for (int i = 0; i < n; i++) {
        float acc = 0.0f;
        for (int s = 0; s < SUB; s++) {
            const uint64_t a = t_q16, b = (i == n - 1 && s == SUB - 1) ? t_end_q16 : t_q16 + sub_q16;
            const float dt = (float)(b - a) * (1.0f / 65536.0f) * sec_per_tick;
            gen_rates(&walk[0]);
            gen_rates(&walk[1]);
            gen_rates(&skid);
            skid_rb = 2.0f * vco_hz(skid_vb) * skid_bs;
            // the segments between events
            float dac_sum = 0.0f, hw0 = 0.0f, hw1 = 0.0f, hsk = 0.0f;
            uint64_t at = a;
            for (;;) {
                uint64_t next = b;
                const mb_event_t *e = NULL;
                if (ev_rd != mb_ev_head) {
                    e = &mb_ev[ev_rd % MB_EVENTS];
                    const uint64_t et = mb_event_time(e, at >> 16) << 16;
                    if (et < b) next = et > at ? et : at;
                    else e = NULL;
                }
                const float seg = (float)(next - at) * (1.0f / 65536.0f) * sec_per_tick;
                if (seg > 0.0f) {
                    dac_sum += (float)dac_v * seg;
                    gens_run(seg, &hw0, &hw1, &hsk);
                }
                at = next;
                if (!e) break;
                apply(e);
                ev_rd++;
            }
            t_q16 = b;
            const float inv = 1.0f / dt;
            // the DAC: volts out of the first stage (its sign undone by the second's), then the low-pass
            const float x = dac_sum * inv * (3.4f / 256.0f) * (1e6f / 2.01e6f);
            const float y = bq_b0 * x + bq_b1 * bq_x1 + bq_b2 * bq_x2 - bq_a1 * bq_y1 - bq_a2 * bq_y2;
            bq_x2 = bq_x1;
            bq_x1 = x;
            bq_y2 = bq_y1;
            bq_y1 = y;
            // the logic outputs: high for hw of dt, else low
            const float w0 = VLO + (VHI - VLO) * hw0 * inv, w1 = VLO + (VHI - VLO) * hw1 * inv;
            const float sk = VLO + (VHI - VLO) * hsk * inv;
            const float rt = 1.0f / (3.0f / 22e3f + 1.0f / 100e3f);
            const float vt = (y / 22e3f + w0 / 22e3f + w1 / 22e3f + sk / 100e3f) * rt * mix_k;
            mix_y += (vt - mix_y) * mix_a;
            // C32 to the base, then Q10's emitter: 0.40 V at rest (2SC1815,
            // Is 2.04 fA), cut off at 0 V and saturated at 0.61 V (R63 1k
            // at the collector). The walk sounds' edges reach both.
            hp1_y = hp1_a * (hp1_y + mix_y - hp1_x);
            hp1_x = mix_y;
            // saturated, the base-collector diode holds the base, and C32
            // takes the rest of the step
            if (0.97f * hp1_y > VE_SAT - VE_REST) hp1_y = (VE_SAT - VE_REST) / 0.97f;
            float ve = 0.97f * hp1_y;
            if (ve < -VE_REST) ve = -VE_REST;
            // C47 to VR1
            hp2_y = hp2_a * (hp2_y + ve - hp2_x);
            hp2_x = ve;
            acc += hp2_y;
        }
        float v = acc * (1.0f / SUB) * out_k;
        if (v > 32767.0f) v = 32767.0f;
        if (v < -32768.0f) v = -32768.0f;
        out[i] = (int16_t)v;
    }
}

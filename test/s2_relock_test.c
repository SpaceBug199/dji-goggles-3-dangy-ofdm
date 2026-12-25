/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* How long the 4-antenna radio program needs to have the signal again after a loss.
 * The real search (s2_auto_cp_acquire), front-end tick, shift detection and pilot stage of fw/ant4/hook/s2 on a made-up
 * signal: OFDM with the pilots and band of a VTX, reflections, sampling clocks that differ, noise, 8-bit samples of four
 * antennas in a ring. The loop is that of ap_ofdm.c (chunk of 32 symbols, relock rules). Not in it: the AGC (the gain is
 * at its end on a weak signal), the combining (a symbol counts as good by its pilots, as in the radio) and USB.
 * cc -O3 -std=gnu11 -Ifw/ant4/hook/s2 [-DS2_AP_RELOCK=1] -o t test/s2_relock_test.c -lm
 * ./t dB antennas trials fading_Hz gap_s noise seed Hz_after noise_only place_lost hold
 * e.g. ./t 0.5 1 4 0.5 0.05 1.56 500 0 0 1: with S2_AP_RELOCK back within about 0.1 s, without not in 3 s. It prints and
 * does not judge. Some seconds a trial: run levels side by side. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

/* ---- the radio's hardware, as far as the headers want it */
#define S2_CM7_H
#include "s2_hw.h"
static uint32_t hw_regs[4];
#undef S2_REG32
#define S2_REG32(a) (hw_regs[((a) >> 2) & 3u])
static inline void cm7_dsb(void) { }
static inline void cm7_isb(void) { }
static inline void cm7_dmb(void) { }
static inline void cm7_nop(void) { }
static inline uint32_t cm7_cycles(void) { return 0u; }
#define s2_rxdfe_write_ptr hw_write_ptr
#include "s2_rxdfe.h"
#undef s2_rxdfe_write_ptr
static uint32_t write_ptr;
static inline uint32_t s2_rxdfe_write_ptr(void) { return write_ptr; }
#include "s2_dsp.h"
#include "s2_usb_proto.h"
#undef S2_OFDM_TELEM_ADDR
static uint32_t telem[256];
#define S2_OFDM_TELEM_ADDR telem
#include "s2_auto_fe.h"
#include "s2_ofdm_demod.h"
#include "s2_restart.h"
#ifdef S2_AP_RELOCK
#include "s2_relock.h"
#endif

#define RING   65536u
#define MASK   (RING - 1u)
#define T      1056u
#define SLIP_G(d) ((float)(d) * 0.006135923151542565f)
static uint32_t ring_base;
static int8_t  *ring;                       /* RING * 4 antennas * I, Q */

typedef struct { float r, i; } cf;
static cf tw[1024];
static uint16_t rev[1024];
static void fft(cf *x, int inv) {
    for (int i = 0; i < 1024; i++) if (rev[i] > i) { cf t = x[i]; x[i] = x[rev[i]]; x[rev[i]] = t; }
    for (int h = 1; h < 1024; h <<= 1)
        for (int k = 0; k < h; k++) {
            const float c = tw[k * (512 / h)].r, s = inv ? tw[k * (512 / h)].i : -tw[k * (512 / h)].i;
            for (int i = k; i < 1024; i += 2 * h) {
                const cf a = x[i], b = { x[i + h].r * c - x[i + h].i * s, x[i + h].r * s + x[i + h].i * c };
                x[i].r = a.r + b.r; x[i].i = a.i + b.i; x[i + h].r = a.r - b.r; x[i + h].i = a.i - b.i;
            }
        }
}

/* ---- the signal */
static uint32_t rs = 1u;
static inline uint32_t rn(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static double ru(void) { return (rn() + 0.5) / 4294967296.0; }
#define NG 262144u
static float gt[NG];
static inline float gs(void) { return gt[rn() & (NG - 1u)]; }

typedef struct {
    double off_hz, ppm, fd, noise, amp[4];  /* noise: rms of an antenna's noise (complex) in int8 steps; amp: signal rms */
    double t0;                              /* the next symbol's start in samples (fractional) */
    uint64_t made;                          /* samples in the ring so far */
    int  on, ph;
    cf   tap[4][4];
    double f[4][4], a0[4][4];
    float nx[4][2 * 2048][2];               /* what is mixed but not in the ring yet */
    uint32_t nx_n;
} air_t;
static const int DEL[4] = { 0, 2, 5, 8 };
static uint8_t is_pil[889];

static void air_channel(air_t *A) {
    for (int a = 0; a < 4; a++) {
        double p = 0;
        for (int l = 0; l < 4; l++) {
            const double g = exp(-DEL[l] / 6.0), m = sqrt(-g * log(ru()));
            A->a0[a][l] = 6.283185307 * ru();
            A->f[a][l]  = A->fd * cos(6.283185307 * ru());
            A->tap[a][l] = (cf){ (float)m, 0 };
            p += m * m;
        }
        for (int l = 0; l < 4; l++) A->tap[a][l].r /= (float)sqrt(p);
    }
}
/* one more symbol */
static void air_symbol(air_t *A) {
    static cf X[1024], Y[1024];
    const uint64_t s0 = (uint64_t)floor(A->t0);
    const double frac = A->t0 - (double)s0;
    A->t0 += T * (1.0 + A->ppm * 1e-6);
    const uint32_t len = (uint32_t)((uint64_t)floor(A->t0) - s0);   /* 1055 to 1057 */
    static float out[4][1060][2];
    memset(out, 0, sizeof out);
    if (A->on) {
        memset(X, 0, sizeof X);
        static const float L[4] = { -0.9486833f, -0.3162278f, 0.3162278f, 0.9486833f };
        for (int j = 0; j < 889; j++) {
            const int k = j - 444;
            if (k >= -8 && k <= 3 && k != 0) continue;
            cf v;
            const int comb = (j % 8) == 0 && ((j / 8) & 3) == A->ph;
            if (is_pil[j] || comb) v = (cf){ ((j * 2654435761u) >> 13) & 1 ? 1.3333f : -1.3333f, 0 };
            else { const uint32_t r = rn(); v = (cf){ L[r & 3u], L[(r >> 2) & 3u] }; }
            X[(k + 1) & 1023] = v;
        }
        for (int a = 0; a < 4; a++) {
            if (A->amp[a] <= 0.0) continue;
            cf h[4];
            const double t = (double)s0 / 27e6;
            for (int l = 0; l < 4; l++) {
                const double an = A->a0[a][l] + 6.283185307 * A->f[a][l] * t;
                h[l] = (cf){ A->tap[a][l].r * (float)cos(an), A->tap[a][l].r * (float)sin(an) };
            }
            memset(Y, 0, sizeof Y);
            /* the taps and the fraction of a sample as turns from bin to bin */
            cf ro[4], st[4];
            for (int l = 0; l < 4; l++) {
                const double w = -6.283185307 * (DEL[l] + frac) / 1024.0;
                ro[l] = (cf){ (float)cos(w * -444.0), (float)sin(w * -444.0) };
                st[l] = (cf){ (float)cos(w), (float)sin(w) };
            }
            for (int j = 0; j < 889; j++) {
                float hr = 0, hi = 0;
                for (int l = 0; l < 4; l++) {
                    hr += h[l].r * ro[l].r - h[l].i * ro[l].i;
                    hi += h[l].r * ro[l].i + h[l].i * ro[l].r;
                    const cf n = { ro[l].r * st[l].r - ro[l].i * st[l].i, ro[l].r * st[l].i + ro[l].i * st[l].r };
                    ro[l] = n;
                }
                const int b = (j - 443) & 1023;
                Y[b] = (cf){ X[b].r * hr - X[b].i * hi, X[b].r * hi + X[b].i * hr };
            }
            fft(Y, 1);
            const double w = 6.283185307 * A->off_hz / 27e6;
            const double p0 = fmod(w * (double)s0, 6.283185307);
            float c = (float)cos(p0), s = (float)sin(p0);
            const float dc = (float)cos(w), ds = (float)sin(w), g = (float)(A->amp[a] / 29.63);
            for (uint32_t i = 0; i < len; i++) {
                const cf y = Y[(i + 1024u - 32u) & 1023u];
                out[a][i][0] = g * (y.r * c - y.i * s);
                out[a][i][1] = g * (y.r * s + y.i * c);
                const float nc = c * dc - s * ds; s = c * ds + s * dc; c = nc;
            }
        }
    }
    A->ph = (A->ph + 3) & 3;
    const float ns = (float)(A->noise * 0.70710678);
    for (uint32_t i = 0; i < len; i++) {
        int8_t *q = ring + ((s0 + i) & MASK) * 8u;
        for (int a = 0; a < 4; a++)
            for (int z = 0; z < 2; z++) {
                float v = floorf(out[a][i][z] + ns * gs());          /* the radio cuts towards minus */
                q[2 * a + z] = (int8_t)(v > 127.f ? 127.f : v < -128.f ? -128.f : v);
            }
    }
    A->made = s0 + len;
}

/* ---- the radio's loop */
static struct s2_ofdm_demod D;
typedef struct {
    struct s2_auto_fe fe;
    struct s2_keep kp;
#ifdef S2_AP_RELOCK
    struct s2_relock rl;
#endif
    uint64_t rd;
    uint32_t phase, step;
    int32_t  nco_q4;
    int      uploaded, slip_pend, vote_banks;
    uint32_t relock_cd, low_cp, no_good;
    uint32_t tbl_full[S2_OFDM_GATHER_PRE_FULL_N], tbl_fast[4][S2_OFDM_GATHER_PRE_FAST_N], tbl_post[S2_OFDM_GATHER_POST_N];
    uint8_t  post_half[S2_OFDM_POST_DATA_N];
    unsigned resets, shift_bad, acq_tries, acq_ok;
} radio_t;

static void nco_set(radio_t *R, int32_t q4) {
    R->nco_q4 = q4;
    R->step = (uint32_t)(int32_t)llround((double)q4 / 16.0 / 27e6 * 4294967296.0);
}
static void demod_restart(radio_t *R, int keep) {
    s2_ofdm_demod_relock(&D);
    if (!keep) R->uploaded = 0;
    R->vote_banks = 0;
}
static void stream_restart(radio_t *R) {
    int32_t lo, hi;
    s2_auto_nco_limits(&R->fe, &lo, &hi);
    demod_restart(R, s2_keep_ok(&R->kp, R->fe.nco_hz - R->kp.nco_at, R->fe.nco_hz <= lo || R->fe.nco_hz >= hi));
}
static void spectra(const radio_t *R, uint64_t at, uint32_t phase, int16_t out[4][2048]) {
    static cf y[1024];
    for (int a = 0; a < 4; a++) {
        uint32_t p = phase;
        for (int n = 0; n < 1024; n++, p += R->step) {
            const int8_t *q = ring + ((at + (uint64_t)n) & MASK) * 8u + 2 * a;
            const float re = q[0] + 0.5f, im = q[1] + 0.5f;
            const cf w = tw[p >> 22];                           /* exp(+j); mixes down with its conjugate */
            y[n] = (cf){ re * w.r + im * w.i, im * w.r - re * w.i };
        }
        fft(y, 0);
        for (int n = 0; n < 1024; n++) {
            const float r = y[n].r * 4.f, i = y[n].i * 4.f;
            out[a][2 * n]     = (int16_t)(r > 32767.f ? 32767.f : r < -32768.f ? -32768.f : r);
            out[a][2 * n + 1] = (int16_t)(i > 32767.f ? 32767.f : i < -32768.f ? -32768.f : i);
        }
    }
}

/* one chunk (32 symbols, 1.25 ms); the ones of them that are good and really from the place and carriers of the signal */
static uint32_t chunk(radio_t *R, air_t *A, int true_sh) {
    static int16_t Y[4][4][2048];
    struct s2_auto_fe *fe = &R->fe;
    uint32_t good_k = 0, right_k = 0;
    while (A->made < R->rd + 36u * T) air_symbol(A);
    const uint64_t start = R->rd;
    for (int b = 0; b < 8; b++) {
        const int s_tot = R->slip_pend & ~1;
        R->slip_pend = 0;
        if (s_tot) {
            R->rd += (uint64_t)(int64_t)s_tot; R->phase += (uint32_t)s_tot * R->step;
            D.last_g += SLIP_G(s_tot);
            if (D.g_filt_valid) D.g_filt += SLIP_G(s_tot);
        }
        for (uint32_t f = 0; f < 4u; f++)
            spectra(R, R->rd + f * T + 24u, R->phase + (f * T + 24u) * R->step, Y[f]);
        /* the pilots alone cannot tell: they are the same in every symbol */
        double e = fmod((double)R->rd - A->t0, T);
        if (e > T / 2) e -= T;
        if (e < -(int)T / 2) e += T;
        const int in_time = e >= -18.0 && e <= 10.0;
        R->rd += 4u * T; R->phase += 4u * T * R->step;
        if (!R->uploaded) {
            static int16_t all[16 * 2048];
#ifdef S2_AP_RELOCK
            g_s2_shift_hint = s2_relock_shift(&R->rl, fe);
#endif
            {
                memcpy(all, Y, sizeof all);
                (void)s2_ofdm_demod_detect_shift_ex(&D, all, 8u, 1, 0);
                (void)s2_ofdm_demod_detect_shift_ex(&D, all + 8 * 2048, 8u, 0, 1);
            }
            s2_ofdm_demod_build_gather_tables(&D, R->tbl_full, R->tbl_fast, R->tbl_post, R->post_half);
            R->uploaded = 1;
            s2_keep_detected(&R->kp, fe->nco_hz);
            if (A->on && D.sh != true_sh) R->shift_bad++;
            for (int f = 0; f < 4; f++) { /* as predicted for the first ones: full */ }
        }
        for (uint32_t f = 0; f < 4u; f++) {
            int16_t g[4][2 * S2_OFDM_GATHER_PRE_FULL_N] __attribute__((aligned(8)));
            const int16_t *gp[4] = { g[0], g[1], g[2], g[3] };
            int full, good, need, slip = 0;
            uint8_t pred, ph;
            float c, gg, bp;
            uint32_t idx;
            s2_ofdm_demod_predict_gather(&D, 0u, &full, &pred);
            const uint32_t *tb = full ? R->tbl_full : R->tbl_fast[pred];
            const unsigned n = full ? S2_OFDM_GATHER_PRE_FULL_N : S2_OFDM_GATHER_PRE_FAST_N;
            for (int a = 0; a < 4; a++)
                for (unsigned i = 0; i < n; i++) memcpy(&g[a][2 * i], &Y[f][a][tb[i] / 2u], 4);
            s2_ofdm_demod_pre_mrc_gathered_n(&D, gp, full, pred, 1, &c, &gg, &good, &ph, &bp, &need, &slip, &idx);
            R->slip_pend += slip;
            good_k += good != 0;
            right_k += good && in_time && D.sh == true_sh;
            /* the symbol's error: as the noise has it, or all of it */
            double s = 0;
            for (int a = 0; a < 4; a++) s += A->on ? A->amp[a] * A->amp[a] / (A->noise * A->noise) : 0.0;
            const float err = good && in_time && D.sh == true_sh && s > 0 ? (float)(1.0 / s < 1.0 ? 1.0 / s : 1.0) : 1.0f;
            if (D.weights_valid) D.evm_avg = D.evm_avg < 0.f ? err : D.evm_avg + (err - D.evm_avg) / 256.f;
        }
        /* the CP's first weights come some 1.8 ms after a restart */
        if (!D.weights_valid && ++R->vote_banks >= 12) D.weights_valid = 1u;
    }

    /* ---- after the chunk, as ap_ofdm.c */
    static uint32_t k;
    k++;
    const uint32_t ws = (uint32_t)((A->made - 333u - (k * 97u) % 1056u) & MASK);
    write_ptr = ring_base + (ws << 3);
    const uint32_t acq_thr = s2_cp_coh_acq_thr(4), lock_thr = s2_cp_coh_lock_thr(4);
    const int shift_wrong = s2_keep_chunk(&R->kp, good_k, fe->cp_coh_q10 >= lock_thr);
    if (good_k >= 4u) R->no_good = 0; else if (R->no_good < 60000u) R->no_good++;
#ifdef S2_AP_RELOCK
    s2_relock_note(&R->rl, good_k, fe->cp_coh_q10 >= lock_thr && D.evm_avg < 0.30f, D.sh, fe);
    const int found = s2_relock_chunk(&R->rl, fe, ring_base, MASK, ws, (uint32_t)(R->rd & MASK), &R->low_cp, R->no_good,
                                      D.evm_avg, D.locked);
#else
    const int found = 0;
#endif
    int restarted = 0;
    if (R->relock_cd) R->relock_cd--;
    if (D.locked && D.bad_streak == 0u && good_k >= 4u && D.sym_in >= 32u && fe->cp_coh_q10 >= lock_thr) {
        const float cfo = D.cfo_hz;
        if (fabsf(cfo) >= 8.f && fabsf(cfo) <= 12000.f) {
            int32_t dq = (int32_t)(cfo * 1.28f);
            if (!dq) dq = cfo > 0.f ? 1 : -1;
            nco_set(R, R->nco_q4 + dq);
        }
        fe->nco_hz = fe->hw_nco_hz - (R->nco_q4 >> 4);
    }
    int jump = 0;
    if (D.timing_jump_req) {
        D.timing_jump_req = 0;
        if (!R->relock_cd) { fe->state = 1; fe->acq_cd = 0; R->low_cp = 80; jump = 1; }
    }
    if (found || jump || (k & 3u) == 0u) {
        const uint32_t max_no_good = (D.weights_valid && D.sym_in >= 2048u) ? 400u : 24u;
        const int severe = D.evm_avg > 0.35f || (D.evm_avg > 0.25f && R->no_good >= 8u);
        const uint32_t max_low = (D.weights_valid && D.sym_in >= 2048u) ? (severe ? 32u : 400u) : 24u;
        uint32_t dummy = (uint32_t)(R->rd & MASK);
        fe->allow_acq = 0;
        if (!found && !jump && D.locked && R->no_good < max_no_good && R->low_cp < max_low) {
            s2_auto_fe_tick(fe, ring_base, MASK, (uint32_t)(start & MASK), &dummy, ws, 0, 0, 0);
            if (fe->cp_coh_q10 < lock_thr) R->low_cp += 4u; else R->low_cp = R->low_cp > 8u ? R->low_cp - 8u : 0u;
        } else {
            const uint32_t tick = ((ws - 34u * T) & MASK) & ~3u, base = ((ws - 18u * T) & MASK) & ~3u;
            s2_auto_fe_tick(fe, ring_base, MASK, tick, &dummy, ws, 0, 0, 0);
            int ok = 0;
            uint32_t rd32 = (uint32_t)(R->rd & MASK);
#ifdef S2_AP_RELOCK
            if (found) {
                rd32 = R->rl.at; ok = 1; R->relock_cd = 0;
                fe->nco_hz = fe->nco_init_hz - R->rl.cfo_hz;
                fe->cp_coh_q10 = acq_thr; fe->state = 2; fe->acq_cd = 64;
            } else
#endif
            if (!R->relock_cd && (jump || fe->acq_cd == 0u)) {
                fe->state = 1;
                R->acq_tries++;
                ok = s2_auto_cp_acquire(fe, ring_base, MASK, base, &rd32, ws);
                fe->acq_cd = 64;
            }
            if (ok && fe->cp_coh_q10 >= acq_thr && !R->relock_cd) {
                R->acq_ok++;
                demod_restart(R, 0);
                R->kp.verified = R->kp.pending = 0;
                restarted = 1;
                nco_set(R, (fe->hw_nco_hz - fe->nco_hz) << 4);
                R->phase = 0;
                R->slip_pend = 0;
                R->rd = A->made - (((uint32_t)(A->made & MASK) - rd32) & MASK);
                R->relock_cd = 120;
                R->low_cp = R->no_good = 0;
                R->resets++;
            }
        }
    }
    if (D.lost_ref && D.bad_streak == 0u && good_k >= 16u && !restarted) { stream_restart(R); restarted = 1; }
    if (shift_wrong && !restarted) stream_restart(R);
    return right_k;
}

typedef struct { double back_ms; unsigned resets, shift_bad, moved, held; double early; } res_t;
static int hold;                            /* do not stop when it is back: the share of good symbols over all the time */

/* loud for `lead` s, gone for `gap` s, back at `db` (all antennas' signal over one's noise): ms until 100 ms are 80 % good */
static res_t trial(uint32_t seed, double db, const double share[4], double fd, double noise, double lead, double gap,
                   double max_s, double off_hz, double off2_hz, int only_noise, int cold) {
    static air_t A;
    static radio_t R;
    rs = seed * 2654435761u + 77u;
    (void)only_noise;
    memset(&A, 0, sizeof A);
    memset(&R, 0, sizeof R);
    A.off_hz = off_hz; A.ppm = (seed & 1u) ? 0.35 : -0.35; A.fd = fd; A.noise = noise; A.ph = 0;
    air_channel(&A);
    for (int i = 0; i < 40; i++) air_symbol(&A);
    s2_ofdm_demod_init(&D, 4);
    D.slip = 1; D.level = 1; D.track = 15;
    s2_ofdm_demod_relock(&D);
    struct s2_auto_fe *fe = &R.fe;
    fe->ant_mask = 0x0f; fe->fmt_4x8b = 1; fe->use_dsp_nco = 1; fe->tick_stride = 4; fe->state = 1; fe->gain_hold = 1;
    fe->fs_hz = 27000000u; fe->gain_hold_db = 45;
    R.kp.on = 1;
#ifdef S2_AP_RELOCK
    R.rl.on = 1;
#endif
    R.low_cp = 400;
    R.rd = A.made - 2u * T;
    const int lead_n = (int)(lead / 0.00125144), gap_n = (int)(gap / 0.00125144), max_n = (int)(max_s / 0.00125144);
    for (int a = 0; a < 4; a++) A.amp[a] = noise * sqrt(share[a] * 100.0);     /* 20 dB */
    A.on = !only_noise;
    int sh1 = (int)lround(off_hz / 26367.1875), sh2 = (int)lround(off2_hz / 26367.1875);
    for (int i = 0; i < lead_n; i++) (void)chunk(&R, &A, sh1);
    A.on = 0;
    for (int i = 0; i < gap_n; i++) (void)chunk(&R, &A, sh1);
    if (cold) R.rd += 200u + (rn() % 640u & ~3u);          /* the symbol's place is not known any more */
    R.resets = R.shift_bad = 0;
    A.off_hz = off2_hz;
    air_channel(&A);
    for (int a = 0; a < 4; a++) A.amp[a] = noise * sqrt(share[a] * pow(10.0, db / 10.0));
    A.on = !only_noise;
    res_t r = { max_s * 1000.0, 0, 0, 0, 0, 0 };
    static uint8_t win[80];
    memset(win, 0, sizeof win);
    unsigned sum = 0;
    long early = 0;
    int n = 0;
    for (int i = 0; i < max_n; i++) {
        const uint32_t g = chunk(&R, &A, sh2);
        sum += g - win[i % 80];
        win[i % 80] = (uint8_t)g;
        early += g; n++;
        if (!hold && i >= 79 && sum >= 80u * 32u * 8u / 10u) { r.back_ms = (i + 1 - 80) * 1.25144; break; }
    }
    r.early = n ? (double)early / n / 32.0 : 0;
    r.resets = R.resets; r.shift_bad = R.shift_bad;
#ifdef S2_AP_RELOCK
    r.moved = R.rl.moved; r.held = R.rl.held;
#endif
    return r;
}

static int cmp(const void *a, const void *b) { const double d = *(const double *)a - *(const double *)b; return (d > 0) - (d < 0); }

int main(int argc, char **argv) {
#ifdef _WIN32
    ring = (int8_t *)VirtualAlloc((void *)(uintptr_t)0x20000000u, RING * 8u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    ring = (int8_t *)mmap((void *)(uintptr_t)0x20000000u, RING * 8u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
#endif
    if (!ring || (uintptr_t)ring > 0xfff00000u) { printf("no memory below 4 GB\n"); return 2; }
    ring_base = (uint32_t)(uintptr_t)ring;
    for (int i = 0; i < 1024; i++) {
        tw[i] = (cf){ (float)cos(6.283185307179586 * i / 1024), (float)sin(6.283185307179586 * i / 1024) };
        for (int b = 0; b < 10; b++) rev[i] |= (uint16_t)(((i >> b) & 1) << (9 - b));
    }
    srand(5);
    for (unsigned i = 0; i < NG; i++) gt[i] = (float)(sqrt(-2.0 * log(ru())) * cos(6.283185307 * ru()));
    for (int i = 0; i < 24; i++) is_pil[k_s2_ofdm_pilots[i] + 444] = 1;

    /* one line: db, antennas (1, 2 or 4) with the signal, trials, Hz of fading, gap s, noise, first seed, offset after */
    const double db = argc > 1 ? atof(argv[1]) : 4.0;
    const int ants = argc > 2 ? atoi(argv[2]) : 1, n = argc > 3 ? atoi(argv[3]) : 4;
    const double fd = argc > 4 ? atof(argv[4]) : 3.0, gap = argc > 5 ? atof(argv[5]) : 0.4, noise = argc > 6 ? atof(argv[6]) : 1.56;
    const int seed = argc > 7 ? atoi(argv[7]) : 1;
    const double off = -26367.1875 + 2000.0, off2 = argc > 8 ? atof(argv[8]) : off;
    const int only_noise = argc > 9 && atoi(argv[9]), cold = argc > 10 && atoi(argv[10]);
    double share[4] = { 0 }, ms[256], sum_r = 0, sum_s = 0, sum_g = 0;
    for (int a = 0; a < ants; a++) share[a] = 1.0 / ants;
    int never = 0;
    unsigned moved = 0, held = 0;
    hold = argc > 11 && atoi(argv[11]);
    for (int i = 0; i < n && i < 256; i++) {
        const res_t r = trial((uint32_t)(seed + i), db, share, fd, noise, 0.3, gap, 3.0, off, off2 != 0.0 ? off2 : off, only_noise, cold);
        ms[i] = r.back_ms; sum_r += r.resets; sum_s += r.shift_bad; sum_g += r.early; moved += r.moved; held += r.held;
        never += r.back_ms >= 2999.0;
        if (getenv("EACH") && r.back_ms > 200.0) printf("  seed %d: %.0f ms, relocks %u, wrong step %u, good %.0f %%\n", seed + i, r.back_ms, r.resets, r.shift_bad, 100.0 * r.early);
    }
    qsort(ms, (size_t)n, sizeof ms[0], cmp);
    double mean = 0;
    for (int i = 0; i < n; i++) mean += ms[i] / n;
    printf("%5.1f dB on %d ant: mean %5.0f ms, middle %5.0f, worst %5.0f, not in 3 s %d/%d; relocks %.1f, wrong step %.1f, good %.1f %%, search: moved %u held %u\n",
           db, ants, mean, ms[n / 2], ms[n - 1], never, n, sum_r / n, sum_s / n, 100.0 * sum_g / n, moved, held);
    return 0;
}

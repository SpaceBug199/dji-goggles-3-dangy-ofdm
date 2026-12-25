/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* The way from the air to the panel, simulated with the real beam.h and genlock.h:
 *   cc -O2 -Iview test/genlock_test.c -lm -o genlock_test && ./genlock_test
 * Rows come as measured in a recording (first row 256 us after the beginning, 177.85 us each), in USB blocks of 783 us;
 * decoding 122 us a row (11 ms a picture in the goggles' log), now and then held up. Wait: from a row complete on the air
 * to the panel's first pass over it.
 *
 * With `follow` the panel has a clock that can be moved, and its thread runs as view.c's does: every 50 ms or a little later, and it
 * knows only the syncs that were seen until then. Where the sync really is against where it is wanted is taken from the
 * simulation (true_x), not from what genlock.h believes. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "genlock.h"

#define MAX_ROWS 135
/* what differs between the modes: rows, panel lines a row, refreshes a picture, where the picture begins and how many
 * symbols a row takes, a symbol, the time to decode a row, a picture */
typedef struct { int rows, lines, every; double from, row, sym, dec, pic; } mode_t_;
static const mode_t_ P720 = { 90, 12, 1, 17, 4.544, 39.11, 122, 2983.0 * 1056 / 27 / 7 };
static const mode_t_ P1080_30 = { 135, 8, 2, 34, 6.06, 39.11, 150, 3409.0 * 1056 / 27 / 4 };
static const mode_t_ P540_60 = { 67, 16, 1, 38, 3.43, 61.87, 150, 808.1 * 1056 / 17.06667 / 3 };
static const mode_t_ P540_90 = { 67, 16, 1, 38, 3.672, 39.11, 150, 3125.0 * 1056 / 27 / 11 };     /* 90.00 pictures a second */
static const mode_t_ *M = &P720;
#define ROWS     (M->rows)
#define PIC_US   (M->pic)
#define ROW_US   (M->row * M->sym)
static unsigned long long rs = 1;
static double rnd(void) { rs = rs * 6364136223846793005ULL + 1442695040888963407ULL; return (double)(rs >> 33) / 2147483648.0; }
static double ex(double m) { return -m * log(1.0 - rnd() * 0.999999); }
static int fails;
static int direct;                /* rows go into the picture on the panel */
static int pll_lock;              /* closed-loop media0_pll pixel-clock tracking */
static double away = 10;          /* seconds without pictures at `cut` */
static double jump = 8000;        /* where the camera's pictures begin after it was off; 0: it was only out of reach */
static double ppm2 = 1e9;         /* the camera that comes back is another one, of this rate */
static int ground = 1;            /* its OSD: gl_panel; 0: from second 60 on */
static double lands = 1e9;        /* second from which on it says disarmed again */
static double stored = 1e9;       /* ppm, the rate from an earlier run; 1e9: none */
static double often = 0.0003;     /* hold-ups a row */
static double jam = 0, jam_s = 0; /* us of samples that wait at the start, and the seconds that they take to be worked off */
static double arms = 60;          /* with ground 0: from this second on */
static int small;                 /* Picture: Native: one line to one, in the panel's middle; 2: with the deadlines of a full one */
static int whole;                 /* handed over when complete, as without Early display */
static int rows_timing;           /* gl_timing_rows */
static double eq_us = 0;          /* a symbol in the equalizer: a block's rows do not come all at once */
/* With `stages`, E3T's threads one by one instead of `pipe` and `eq_us`: a block is unpacked, then each of its symbols is
 * tracked, turned and equalized on three cores, 15 (`look`) behind; a sleeping thread is woken after `batch` symbols or at the
 * block's end, the picture's thread after every `row_wake` rows. The times are estimates for the goggles' cores. */
static int stages, batch = 16, row_wake = 4, look = 15;
static double hook_us = 1000;
static int naps = 1;              /* the hook sleeps until the radio's next tick after 16 blocks without a pause (hook.c, busy) */
/* How late a block leaves the radio: it packs 7 % faster than the samples come (log: 18.7 + 2.6 of 23 cycles a sample), so
 * what a nap of up to 1 ms leaves behind takes as long as the next 16 blocks to work off */
static double nap_late(double block, double grid) {
    static double last, late; static int n;
    if (!naps) return 0;
    if (block < last) { late = 0; n = 0; last = block; }
    while (last < block - 0.5 * grid) {
        last += grid;
        late -= 0.07 * grid; if (late < 0) late = 0;
        if (++n % 17 == 0) late += rnd() * 1000;
    }
    return late;
}
#define LINES    (small ? 8 : M->lines)
#define TOP      (small ? beam_top(8 * ROWS) : 0)
/* ---- the panel's clock ---- */
static int follow;                /* it can be moved, and is */
static int flaps;                 /* one fade after the other */
static int no_lock;               /* with `follow`: the same panel and thread, but genlock.h knows of no clock */
static double gain = 1;           /* what the clock does of what it is told; 0: takes no notice, -1: the wrong way round */
static double settle = 120;       /* s: what is counted for `follow` begins then */
static double trace[128]; static int traced;                    /* true_x at every full minute */
typedef struct { double vs, base, per, row, next, seen, q[64]; int qn; double lo, hi, x, in, most, step, was; } panel_t_;

/* The syncs seen until t */
static void panel_saw(panel_t_ *p, beam_t *bm, double t) {
    int k = 0;
    for (; k < p->qn && p->q[k] <= t; k++) beam_seen(bm, (uint64_t)p->q[k]);
    memmove(p->q, p->q + k, (size_t)(p->qn -= k) * sizeof *p->q);
}
/* The clock is moved at t: what is left of this refresh goes on with the new one */
static void panel_clock(panel_t_ *p, double t, double ppm) {
    const double per = p->base / (1 + ppm * 1e-6);
    while (p->vs + p->per <= t) p->vs += p->per;
    if (p->vs <= t) p->vs = t + (p->vs + p->per - t) * per / p->per - per;
    p->per = per;
}
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int cmp(const void *a, const void *b) { const double x = *(double *)a, y = *(double *)b; return x < y ? -1 : x > y; }
typedef struct { double lo, hi, in, most, step, first_un, last_un, learnt, would; long un; int lock; double gave, end; double mean, p99, top, mid, bot, sync, tail, late, rep, set_s, slack, ppm, last_set, after, req, counted, uneven, lost, steady; int sets, off, hz100, held, set; } res_t;

/* lock: 0 the panel's 100 Hz, 1 genlock; margin: for 100 Hz; ppm, warm: the camera's clock, and how much it slows down with
 * a time constant of 60 s; cut: no pictures for `away` from this second on; hold: mean of the hold-ups, us */
static res_t run(int lock, int margin, double ppm, double warm, double cut, double hold, int secs, unsigned seed) {
    rs = seed * 7919ULL + 1; for (int i = 0; i < 8; i++) rnd();
    res_t R = { 0 };
    genlock_t g; memset(&g, 0, sizeof g); gl_lock(&g, follow && !no_lock && !pll_lock);
    g.pll_lock = pll_lock;
    double back = 1e18, as = 0, lm = 0; long an = 0, ln = 0;                    /* after: the mean from 10 s after the cut on */
    beam_t bm; memset(&bm, 0, sizeof bm);
    double vs = rnd() * 10000, per = 9991.92, row = 8.986, shown_from = 0;
    const double grid = 21152 / 27.0, gridp = rnd() * grid;
    double busy = 0, air = 20000 + rnd() * 16667; const double t0 = air; double last_sync = 0, watch = 0, pll_at = 0;
    long n = 0, tears = 0, reps = 0, np = 0, np2 = 0, uneven = 0, lost = 0; double sum = 0, st = 0, sm = 0, sb = 0, ssync = 0, stail = 0;
    panel_t_ P = { .next = 1, .lo = 1e9, .hi = -1e9, .in = -1 };
    R.first_un = R.last_un = -1; traced = 0;
    const int skip = secs > 600 ? 10 : 1; long kept = 0;                        /* of a long run every tenth row is noted for p99 */
    static double *all; static long cap; if (!all) all = malloc((cap = 8000000) * sizeof *all);
    for (long pic = 0; air < secs * 1e6; pic++) {
        const double t = air * 1e-6;
        const double Tc = PIC_US * (1 + (ppm + warm * (1 - exp(-t / 60))) * 1e-6);
        air += Tc;
        if (cut > 0 && t > cut) { air += floor(away * 1e6 / Tc) * Tc + jump; cut = 0; back = air; if (follow) last_sync = 0; if (ppm2 < 1e8) ppm = ppm2; if (flaps) { cut = air * 1e-6 + 3 + rnd() * 20; away = 0.2 * pow(450, rnd()); } }
        /* up to the worker: end of the radio's block, hook and USB 1000, unpack and tracking 300, equalizer 590 behind */
        double av[MAX_ROWS], done[MAX_ROWS], late_by = 0;
        const double since = (air - t0) * 1e-6, pipe = 1000 + 300 + 590 + (since < jam_s ? jam * (1 - since / jam_s) : 0);
#define ON_AIR(r)  (air + (M->from + M->row * ((r) + 1)) * M->sym)
#define BLOCK(t)   (ceil(((t) - gridp) / grid) * grid + gridp)
        const double b = BLOCK(ON_AIR(0) - 256 + pipe) + ex(40);
        for (int r = 0; r < ROWS; r++) {
            const double at = ON_AIR(r) + pipe, block = BLOCK(at);
            av[r] = block + 60 + (20 - (block - at) / M->sym) * eq_us;
        }
        double b_at = b;
        if (stages) {
            const double UNPACK = 90, TRACK = 12, TURN = 3, EQ = 25, WAKE = 30;
            for (int r = -1; r < ROWS; r++) {
                /* the symbol that completes the row (-1: shows that a picture begins) is let go of `look` symbols later */
                const double at = air + (M->from + (r < 0 ? M->row - 6.5 : M->row * (r + 1))) * M->sym + look * M->sym + hook_us;
                const double block = ceil((at - gridp) / grid) * grid + gridp;
                const int n = (int)(grid / M->sym), i = n - 1 - (int)((block - at) / M->sym);     /* its place in the block */
                const double first = (batch < n ? batch : n) * (TRACK + TURN);
                const double out = block + nap_late(block, grid) + UNPACK + first + 2 * WAKE + (i + 1) * EQ;
                if (r < 0) b_at = out + ex(40); else av[r] = out;
            }
        }
        for (int r = 0; r < ROWS; r++) {
            const int last = r | (row_wake - 1), w = lock && r == 0 ? 0 : last < ROWS ? last : ROWS - 1;         /* woken by the first and every fourth row */
            double s = av[r] > busy ? av[w] : busy;
            if (rnd() < often) late_by = ex(hold); else late_by = 0;
            done[r] = busy = s + M->dec + ex(6) + late_by;
        }
        /* the panel until then */
        if (follow) {                                                 /* view.c: panel_fn, all its rounds since the last picture */
            const double off = M->from * M->sym + M->row * M->sym - 256 + pipe;     /* what a beginning is later than on the air, at best */
            for (; P.next < b; P.next += 50000 + ex(1500) + (rnd() < 0.01 ? ex(20000) : 0)) {
                const double now = P.next;
                P.vs = vs; P.per = per; P.base = bm.own > 0 ? bm.own : 9991.92;
                while (P.vs + P.per <= now) P.vs += P.per;
                if (direct) beam_seen(&bm, (uint64_t)(P.vs + P.per + 30 + ex(40)));   /* screen_tick */
                else panel_saw(&P, &bm, now);
                const int shows = now - P.seen < 1e6;
                if (now - watch >= 1e6 && shows) { watch = now; gl_watch(&g, &bm); }
                const double s = now * 1e-6;
                const int act = gl_panel(&g, &bm, bm.own > 0, s > lands || (!ground && s < arms) ? 1 : ground, now);
                R.held += act == GL_HELD;
                if (act == GL_OWN) { P.vs = P.vs + P.per - 9991.92; P.per = 9991.92; row = 8.986; memset(&bm, 0, sizeof bm); P.qn = 0; R.hz100++; }
                if (act == GL_SET && shows) {
                    R.sets++; R.last_set = s; if (!R.set_s) R.set_s = s;
                    gl_take(&g);
                    P.base = (double)g.h * g.v / BEAM_PIXELS; P.per = P.base / (1 + gain * g.clock * 1e-6); row = g.h / BEAM_PIXELS;
                    double at = gl_sync(&g) + (-250 + rnd() * 800);         /* panel_set tries until it is within these */
                    while (at < now + 600000) at += P.per;
                    P.vs = at - 60 * P.per; while (P.vs + P.per <= now) P.vs += P.per;
                    memset(&bm, 0, sizeof bm); bm.own = P.base; P.qn = 0; last_sync = 0;
                    gl_done(&g, 1);
                }
                const double c = gl_follow(&g, &bm, shows, now);
                if (!g.lock && !R.gave) R.gave = s;
                if (fabs(c - P.was) > P.step) P.step = fabs(c - P.was);
                if (fabs(c) > P.most) P.most = fabs(c);
                P.was = c;
                P.base = bm.own > 0 ? bm.own : 9991.92;
                panel_clock(&P, now, gain * c);
                vs = P.vs; per = P.per;
                if (bm.own > 0 && g.req > 0 && air - now < 2 * Tc) {
                    double x = fmod(vs - (air + off + g.req), per);
                    if (x < -0.3 * per) x += per;
                    if (x > 0.7 * per) x -= per;
                    P.x = x;
                    if (s > settle) { if (x < P.lo) P.lo = x; if (x > P.hi) P.hi = x; }
                    if (now > back) { if (fabs(x) > 300) P.in = -1; else if (P.in < 0) P.in = (now - back) * 1e-6; }
                }
            }
            panel_saw(&P, &bm, b);
        } else if (secs > 600 && bm.own > 0) {
            double x = fmod(vs - (air + M->from * M->sym + M->row * M->sym - 256 + pipe + g.req), per);
            if (x < -0.3 * per) x += per;
            if (x > 0.7 * per) x -= per;
            P.x = x;
        }
        if (traced < 128 && t >= 60.0 * traced) trace[traced++] = P.x;
        while (vs + per < b) { vs += per; }
        double sync = 0; int early = 0;
        const int is_lock = lock && bm.own > 0;       /* the panel does, whether or not it is meant to */
        const double row1 = lock ? g.T0 > 0 && g.h ? gl_next(&g) : 14.58 : row;
        if (lock) { const double T0 = PIC_US / M->every; const int other = g.T0 != T0; g.every = M->every; gl_begin(&g, T0, b_at); if (other && stored < 1e8) gl_rate(&g, stored); if (!g.set || g.due) (rows_timing ? gl_timing_rows : gl_timing)((gl_period(&g) > 0 ? gl_period(&g) : T0) * gl_slower(&g), small ? ROW_US / 8 : M == &P720 ? 177.85 / 12 : ROW_US / M->lines, &g.h, &g.v); }
        double need = -1e18, t_push = 0;
        const int ready = lock && gl_small_ready(&g, &bm);
        for (int r = 0; r < ROWS; r++) {
            const double w = small == 1 && TOP ? gl_row_small(r, TOP, 8, row1, done[r]) : direct ? gl_row_direct(r, M->lines, row1, done[r]) : gl_row(r, M->lines, row1, done[r]);
            if (w > need) need = w;
            if (!early && !whole) {
                const uint64_t now = (uint64_t)done[r], end = now + (uint64_t)((ROWS - 1 - r) * (M == &P720 ? 182 : ROW_US));
                const uint64_t v = beam_sync(&bm, now, 0);
                const int in_time = M->every > 1 && bm.own > 0 ? (double)beam_sync(&bm, now, 0) >= gl_not_before(&g, b) : bm.own > 0;
                if (small == 1 && TOP) {                        /* view.c: pic_row_done */
                    if (bm.own > 0 && ready ? (double)v >= gl_not_before(&g, b) : beam_go_by(&bm, now, end, beam_last_of(lock ? gl_runs(&g, &bm) : 0, 8 * ROWS))) { early = 1; t_push = done[r]; }
                } else if (in_time || (bm.own <= 0 && v && end + margin <= v + BEAM_LAST)) { early = 1; t_push = done[r]; }
            }
        }
        if (!early) t_push = done[ROWS - 1];
        if (lock) gl_need(&g, need);
        P.seen = b;
        sync = vs; while (sync < t_push + 1200) sync += per;
        if (direct) { sync = vs; while (sync + GL_BLANK * row < done[0]) sync += per; }       /* a row is seen when the panel comes by next */
        if (pic > 30 && last_sync > 0) {
            const double want = sync - last_sync;
            if (lock && g.set && want > (M->every + 0.5) * per) reps++;
        }
        /* pacing, whatever the panel: a picture that stays for more or fewer refreshes than `every`, or is never seen */
        if (pic > 60 && last_sync > 0 && (!lock || is_lock)) { np2++; if (sync <= last_sync) lost++; else if (fabs((sync - last_sync) / per - M->every) > 0.5) uneven++;
            if (t > settle && (sync <= last_sync || fabs((sync - last_sync) / per - M->every) > 0.5)) { R.un++; if (R.first_un < 0) R.first_un = t; R.last_un = t; } }
        /* a picture that the next one overtakes is not seen; its rows do not count */
        if (pic > 60 && (!lock || is_lock) && sync > last_sync) {
            int tore = 0;
            for (int r = 0; r < ROWS; r++) {
                double at = sync + (GL_BLANK + TOP + r * LINES) * row;
                while (done[r] > at) { tore = 1; at += per; }
                const double w = at - ON_AIR(r);
                if (n % skip == 0 && kept < cap) all[kept++] = w;
                n++; sum += w;
                if (air > back + 10e6) { an++; as += w; }
                if (is_lock) { ln++; lm += w; }
                if (r == 0) st += w; if (r == ROWS / 2 - 1) sm += w; if (r == ROWS - 1) sb += w;
            }
            R.counted += done[ROWS - 1] > sync + (small ? beam_last_of(gl_runs(&g, &bm), 8 * ROWS) : beam_last(gl_runs(&g, &bm)));        /* as the log's late */
            tears += tore; np++; ssync += sync - av[ROWS - 1]; stail += done[ROWS - 1] - av[ROWS - 1];
        }
        last_sync = sync;
        /* the display lets go of the one before at that sync */
        if (follow && !direct) { if (P.qn < 64) P.q[P.qn++] = sync + 30 + ex(40); }
        else if (!follow) beam_seen(&bm, (uint64_t)(sync + 30 + ex(40)));
        (void)shown_from;
        if (follow) continue;
        if (!lock) continue;
        if (b - watch > 1e6) { watch = b; gl_watch(&g, &bm); }
        const int act = gl_panel(&g, &bm, bm.own > 0, t > lands || (!ground && t < arms) ? 1 : ground, b);
        R.held += act == GL_HELD;
        if (act == GL_OWN) { per = 9991.92; row = 8.986; memset(&bm, 0, sizeof bm); R.hz100++; }
        if (act == GL_SET) {                                          /* view.c: panel_set */
            R.sets++; R.last_set = b * 1e-6;
            gl_take(&g);
            per = (double)g.h * g.v / BEAM_PIXELS; row = g.h / BEAM_PIXELS;
            double at = gl_sync(&g) + (-400 + rnd() * 1300);           /* what pace_again lets through */
            while (at < b + 600000) at += per;
            vs = at - 60 * per; while (vs + per < b) vs += per;
            memset(&bm, 0, sizeof bm); bm.own = per;
            if (!R.set_s) R.set_s = b * 1e-6;
            last_sync = 0;
            gl_done(&g, 1);
            pll_at = b;
        } else if (pll_lock && g.set && bm.own > 0 && b - pll_at >= 50000.0) {
            const double dt_s = (b - pll_at) * 1e-6;
            pll_at = b;
            const double ppm_clk = gl_pll_step(&g, &bm, dt_s > 0.25 ? 0.25 : dt_s);
            per = (double)g.h * g.v / (BEAM_PIXELS * (1.0 + ppm_clk * 1e-6));
            row = (double)g.h / (BEAM_PIXELS * (1.0 + ppm_clk * 1e-6));
        }
    }
    R.after = an ? as / an / 1e3 : 0;
    if (!np) return R;
    const long m = kept;
    R.lo = P.lo; R.hi = P.hi; R.in = P.in; R.most = P.most; R.step = P.step; R.learnt = g.learnt; R.would = g.would / 1e3; R.lock = g.lock; R.end = g.clock;
    qsort(all, (size_t)m, sizeof *all, cmp);
    R.mean = sum / n / 1e3; R.p99 = all[(long)(m * 0.999)] / 1e3;
    R.top = st / np / 1e3; R.mid = sm / np / 1e3; R.bot = sb / np / 1e3; R.sync = ssync / np / 1e3; R.tail = stail / np / 1e3;
    R.late = 100.0 * tears / np; R.rep = 100.0 * reps / np; R.off = g.off; R.slack = g.slack / 1e3; R.ppm = gl_ppm(&g);
    R.req = g.req / 1e3; R.counted *= 100.0 / np; R.set = g.set;
    R.steady = ln ? lm / ln / 1e3 : 0;
    R.uneven = np2 ? 100.0 * uneven / np2 : 0; R.lost = np2 ? 100.0 * lost / np2 : 0;
    return R;
}
static void show(const char *s, res_t r) {
    printf("%-34s mean %5.2f top %5.2f mid %5.2f bottom %5.2f p99.9 %5.2f  sync %5.2f tail %4.2f late %.2f%% repeated %.2f%% sets %d (%.1f s) off %d slack %.1f ppm %.1f\n",
           s, r.mean, r.top, r.mid, r.bot, r.p99, r.sync, r.tail, r.late, r.rep, r.sets, r.last_set, r.off, r.slack, r.ppm);
}

/* Where the deadlines of a small picture lie, and that those of one as high as the panel are what they were */
static void places(void) {
    CHECK(beam_top(720) == 180 && beam_top(536) == 272 && beam_top(1080) == 0 && beam_top(1072) == 4, "top");
    static const int H[] = { 720, 536 };
    static const double ROW[] = { 8.986, 14.99, 14.58 };
    for (int i = 0; i < 2; i++) for (int k = 0; k < 3; k++) {
        const int h = H[i], top = beam_top(h);
        const double row = ROW[k], last = beam_last_of(k ? row : 0, h), reads = (GL_BLANK + top + h - 8) * row;     /* the last band's first line */
        CHECK(last <= reads && last > reads - 40 * row, "%d lines, %.2f us: %.0f, read at %.0f", h, row, last, reads);
        /* a row that is there at t is read by a panel whose sync is at gl_row_small() GL_TAIL later, whichever row it is */
        for (int r = 1; r < h / 8; r++) {
            const double sync = gl_row_small(r, top, 8, row, 5e6), at = sync + (GL_BLANK + top + 8 * r) * row;
            CHECK(fabs(at - 5e6 - GL_TAIL) < 1e-3, "row %d of %d: %.1f", r, h, at - 5e6);
        }
        CHECK(gl_row_small(0, top, 8, row, 5e6) == 5e6 + GL_HAND, "the first row is handed over");
    }
    CHECK(fabs(beam_last_of(0, 720) - 7882) < 1 && fabs(beam_last_of(0, 536) - 7056) < 1, "at 100 Hz");
    for (int k = 0; k < 3; k++) CHECK(beam_last_of(k ? ROW[k] : 0, 1080) == beam_last(k ? ROW[k] : 0), "a full one");
    beam_t b = { .at = 1e6, .period = 9991.92, .steady = 100 };
    for (uint64_t now = 1000000; now < 1040000; now += 7) for (uint64_t more = 0; more < 17000; more += 501)
        CHECK(beam_go(&b, now, now + more) == beam_go_by(&b, now, now + more, BEAM_LAST), "beam_go");
}
/* ---- the panel's clock follows the camera ---- */
static void show_x(const char *s, res_t r) {
    printf("%-40s sync %+5.0f to %+4.0f us off, sets %d, uneven or lost %ld, clock at most %.0f ppm, camera %+.1f ppm, mean %.2f ms\n", s, r.lo, r.hi, r.sets, r.un, r.most, r.ppm, r.mean);
}
#define LIMITS(r) CHECK((r).most <= GL_CLOCK && (r).step <= GL_STEP + 1e-9 && !(r).hz100 && !(r).off && (r).lock, "clock %.0f ppm, steps of %.1f, 100 Hz %d, off %d", (r).most, (r).step, (r).hz100, (r).off)

static void clock_runs(double hold) {
    char s[90];
    const double held_up = often;
    /* Without it: the measured goggles (v0.2.2, camera +2.1 ppm, 3486x1136): +0.41 ms a minute, and after some 35 minutes pictures
     * that are repeated and skipped for two */
    M = &P720; stored = 2.1; ground = 0; often = 0;
    { const res_t e = run(1, 0, 2.1, 0, 0, hold, 3600, 1);
      const double slope = (trace[25] - trace[5]) / 20e3;
      printf("no clock, 60 minutes: %+.3f ms a minute, %ld pictures uneven or lost, from minute %.1f to %.1f\n", slope, e.un, e.first_un / 60, e.last_un / 60);
      CHECK(slope > 0.38 && slope < 0.44 && e.un > 500 && e.first_un > 1800 && e.last_un < 2700 && e.last_un - e.first_un > 60, "the saw-tooth"); }
    follow = 1;
    { const res_t e = run(1, 0, 2.1, 0, 0, hold, 3600, 1);
      const double slope = (trace[55] - trace[5]) / 50e3;
      show_x("the same with a clock", e); printf("  %+.4f ms a minute\n", slope); LIMITS(e);
      CHECK(fabs(slope) < 0.01 && e.sets == 1 && !e.un && e.lo > -300 && e.hi < 300, "it follows"); }
    /* An hour with all kinds of cameras. (Nothing held up: every uneven picture is the clock's fault) */
    static const double OFF[] = { 1e9, 20, -20, 0 }, WARM[] = { 0, 15, 8 };
    double lo = 0, hi = 0;
    for (int c = 0; c < 21; c++) {
        const double ppm = -30 + 10 * (c / 3), off = OFF[(c + c / 3) % 4], warm = WARM[(c + c / 3) % 3];
        ground = c % 3 - 1; stored = off > 1e8 ? off : ppm + off; rows_timing = c & 1;
        const res_t e = run(1, 0, ppm, warm, 0, hold, 3600, 500u + c);
        LIMITS(e);
        CHECK(e.lo > -300 && e.hi < 300 && e.sets == 1 && !e.un, "an hour, %+.0f ppm, warms up by %.0f, stored %.0f off, ground %d: %.0f to %.0f us, sets %d, uneven %ld", ppm, warm, off, ground, e.lo, e.hi, e.sets, e.un);
        if (e.lo < lo) lo = e.lo;
        if (e.hi > hi) hi = e.hi;
    }
    rows_timing = 0;
    printf("21 cameras for an hour: sync %+.0f to %+.0f us off\n", lo, hi);
    often = held_up; ground = 0; stored = 5;
    { const res_t e = run(1, 0, 5, 8, 0, hold, 3600, 1); show_x("an hour, held up now and then", e); LIMITS(e);
      CHECK(e.lo > -300 && e.hi < 300 && e.uneven + e.lost < 0.3, "held up: %.2f %%", e.uneven + e.lost); }
    /* the other modes, and rows that go into the picture on the panel */
    static const struct { const mode_t_ *m; const char *s; int direct; } MODE[] = { { &P720, "720p60 direct", 1 }, { &P540_60, "540p60", 0 }, { &P1080_30, "1080p30", 0 }, { &P540_90, "540p90", 0 } };
    often = 0;
    for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) {
        const double ppm = k & 1 ? 30 : -30;
        M = MODE[i].m; direct = MODE[i].direct; stored = k == 3 ? ppm + 20 : k == 2 ? ppm - 20 : 1e9; ground = k % 3 - 1;
        const res_t e = run(1, 0, ppm, k * 5, 0, hold, 900, 600u + k);
        snprintf(s, sizeof s, "%s, %+.0f ppm", MODE[i].s, ppm); show_x(s, e); LIMITS(e);
        CHECK(e.lo > -300 && e.hi < 300 && e.sets == 1 && !e.un, "%s", s);
    }
    /* The camera is off for a moment and begins anywhere. In flight, or where that is not known, the clock brings the sync back;
     * on the ground it may be a second of black instead */
    stored = 5; settle = 1e9;
    static const double PAUSE[] = { 0.2, 1.5, 12 };
    for (int i = 0; i < 4; i++) for (ground = -1; ground <= 1; ground++) {
        double longest = 0, at = 0; int sets = 0;
        M = i == 3 ? &P720 : MODE[i].m; direct = i < 3 && MODE[i].direct;
        if (ground < 0 && i < 3) continue;
        for (int k = 0; k < 3; k++) for (jump = 50 + 300 * k; jump < PIC_US; jump += 900) {
            away = PAUSE[k];
            const res_t e = run(1, 0, 5, 0, 60, hold, 60 + (int)away + 75, 700u + k);
            LIMITS(e);
            CHECK(e.in >= 0 && e.in < 60 && e.sets <= 1 + (ground > 0), "%.1f s away, begins %.0f us later, ground %d: sets %d, there after %.1f s", away, jump, ground, e.sets, e.in);
            if (e.in > longest) { longest = e.in; at = jump; }
            if (e.sets > sets) sets = e.sets;
        }
        printf("%s, camera switched off and on, ground %d: within 0.3 ms after %.1f s at most (%.1f ms later), sets %d\n", i == 3 ? "720p60" : MODE[i].s, ground, longest, at / 1e3, sets);
    }
    M = &P720; direct = 0; settle = 120;
    /* Fades: one of 0.2 to 90 s in a camera that warms up, then half an hour of one after the other */
    jump = 0; ground = 0;
    static const double FADE[] = { 0.2, 0.9, 2, 3.3, 4, 9, 30, 90 };
    lo = hi = 0;
    for (int i = 0; i < 16; i++) {
        away = FADE[i / 2];
        const res_t e = run(1, 0, i & 1 ? -20 : 20, 15, 130, hold, 400, 800u + i);
        LIMITS(e);
        CHECK(e.lo > -300 && e.hi < 300 && e.sets == 1 && !e.un, "a fade of %.1f s: %.0f to %.0f us, sets %d, uneven %ld", away, e.lo, e.hi, e.sets, e.un);
        if (e.lo < lo) lo = e.lo;
        if (e.hi > hi) hi = e.hi;
    }
    printf("fades of 0.2 to 90 s: sync %+.0f to %+.0f us off\n", lo, hi);
    flaps = 1;
    for (ground = -1; ground <= 1; ground++) {
        away = 1;
        const res_t e = run(1, 0, 25, 10, 130, hold, 1800, 820u); show_x("half an hour of fades", e); LIMITS(e);
        CHECK(e.lo > -300 && e.hi < 300 && e.sets == 1 && !e.un, "fades");
    }
    flaps = 0;
    /* The receiver's queue at the start: the sync was put too late, and goes where it should be without another black panel */
    jam = 2000; jam_s = 4;
    for (ground = -1; ground <= 1; ground++) {
        const res_t e = run(1, 0, 5, 0, 0, hold, 300, 4);
        CHECK(e.sets == 1 && e.lo > -300 && e.hi < 300 && fabs(e.req - e.would) < 0.2, "2 ms for 4 s: sets %d, wants %.2f ms (%.2f)", e.sets, e.req, e.would);
    }
    jam = jam_s = 0;
    /* Another camera in flight: with a rate that the clock reaches it is followed, else all is as without a clock */
    ground = 0; jump = 8000; away = 4; settle = 300;
    static const double OTHER_PPM[] = { -25, 60, 130, 300 };
    for (int i = 0; i < 4; i++) {
        ppm2 = OTHER_PPM[i];
        const res_t e = run(1, 0, 5, 0, 130, hold, 600, 4);
        snprintf(s, sizeof s, "another camera, %+.0f ppm", ppm2); show_x(s, e); LIMITS(e);
        CHECK(e.sets == 1 && fabs(e.ppm - ppm2) < 1.5 && (i == 3 || (e.lo > -300 && e.hi < 300 && !e.un)), "%s", s);
    }
    ppm2 = 1e9; settle = 120;
    /* A clock that takes no notice is found out within a minute and given up. With a good stored rate all is then as in the same run
     * without a clock. With a wrong one the panel is set again on the ground, a little later than without and so perhaps with another
     * timing, whose luck in an hour differs either way: the six cameras are compared together. The wrong way round (inverted) the
     * clock pushes the sync away first, and that has to end */
    static const double CAM[] = { -30, -10, 0, 2.1, 20, 30 }, OFF2[] = { 0, 20, -20 };
    jump = 0; settle = 0;
    for (int way = 0; way < 2; way++) for (ground = 0; ground <= 1; ground++) for (int k = 0; k < 3; k++) {
        if (way && k) continue;
        double mean = 0, mean0 = 0; long un = 0, un0 = 0;
        for (int i = 0; i < 6; i++) {
            stored = CAM[i] + OFF2[k]; gain = 0; no_lock = 1;
            const res_t o = run(1, 0, CAM[i], 0, 0, hold, 3600, 900u + i);
            no_lock = 0; gain = way ? -1 : 0;
            const res_t e = run(1, 0, CAM[i], 0, 0, hold, 3600, 900u + i);
            CHECK(!e.lock && e.end == 0.0 && e.gave < 90 && e.sets <= o.sets + 1 + way && e.hz100 <= o.hz100, "%s: lock %d, given up after %.1f s, sets %d (%d), 100 Hz %d (%d)", way ? "inverted" : "stuck", e.lock, e.gave, e.sets, o.sets, e.hz100, o.hz100);
            if (!way && !k) CHECK(e.un <= o.un + 60 && fabs(e.mean - o.mean) < 0.05, "stuck, %+.1f ppm, ground %d: uneven or lost %ld (%ld), mean %.2f (%.2f) ms", CAM[i], ground, e.un, o.un, e.mean, o.mean);
            printf("clock %s, %+5.1f ppm, stored %+3.0f off, ground %d: given up after %4.1f s, uneven or lost %ld (without %ld), mean %.2f (%.2f) ms, sets %d (%d)\n",
                   way ? "inverted" : "stuck", CAM[i], OFF2[k], ground, e.gave, e.un, o.un, e.mean, o.mean, e.sets, o.sets);
            un += e.un; un0 += o.un; mean += e.mean / 6; mean0 += o.mean / 6;
        }
        printf("  all six: uneven or lost %ld (%ld), mean %.2f (%.2f) ms\n", un, un0, mean, mean0);
        CHECK(un <= un0 + 600 && mean < mean0 + 0.3, "%s, stored %+.0f off, ground %d: worse than without a clock", way ? "inverted" : "stuck", OFF2[k], ground);
    }
    gain = 1; follow = 0; stored = 1e9; often = held_up; jump = 8000; away = 10; settle = 120; ground = 1;
    /* The clock gets its own rate back, whatever ends it */
    for (int how = 0; how < 5; how++) {
        genlock_t g; memset(&g, 0, sizeof g);
        gl_lock(&g, 1);
        gl_begin(&g, 16667, 1e6); gl_rate(&g, -30);
        g.h = 3486; g.v = 1136; g.m = GL_FIRST; g.req = 3000; gl_done(&g, 1);
        beam_t b = { .at = 1e6, .period = g.given, .own = g.given, .steady = BEAM_STEADY };
        double now = 1e6, c = 0;
        for (int i = 0; i < 40; i++) c = gl_follow(&g, &b, 0, now += 50000);
        CHECK(fabs(c - gl_fit(g.given, gl_period(&g))) < 0.01 && c > 30, "at the camera's rate: %.2f", c);
        /* what it was working off ends without pictures, soon enough for view.c's rounds at the end of a tune */
        g.quick = 0;
        for (int i = 0; i < 40; i++) { now += 50000; g.last = b.at = now; c = gl_follow(&g, &b, 1, now); }
        CHECK(fabs(c) == GL_CLOCK, "3 ms or more off: %.2f", c);
        double before = 1e9; int rounds = 0;
        for (; rounds < 30 && c != before; rounds++) { before = c; c = gl_follow(&g, &b, 0, now += 17000); }
        CHECK(c == before && fabs(c - gl_fit(g.given, gl_period(&g)) - g.learnt) < 0.01, "only its rate after %d rounds: %.2f", rounds, c);
        gl_camera(&g, g.T0);
        CHECK(g.lock && fabs(gl_follow(&g, &b, 1, now += 50000) - c) < 0.01, "a new camera: the clock goes on");
        if (how == 0) { gl_refused(&g); b.own = 0; }
        if (how == 1) { gl_done(&g, 0); b.own = 0; }
        if (how == 2) g.off = 1;
        if (how == 3) gl_lock(&g, 0);
        if (how == 4) { gl_unclock(&g); b.own = 0; CHECK(gl_follow(&g, &b, 1, now += 50000) == 0.0, "unclock"); }
        for (int i = 0; i < 40; i++) c = gl_follow(&g, &b, 1, now += 50000);
        CHECK(c == 0.0, "its own rate again, %d: %.2f", how, c);
    }
}

int main(int ac, char **av) {
    places();
    const double hold = ac > 1 ? atof(av[1]) : 900;
    if (ac > 2) often = atof(av[2]);
    res_t a = run(0, 2500, 5, 0, 0, hold, 300, 1), b = run(0, 1500, 5, 0, 0, hold, 300, 1), c = run(0, 800, 5, 0, 0, hold, 300, 1);
    show("100 Hz, margin 2500 (as flown)", a); show("100 Hz, margin 1500", b); show("100 Hz, margin 800", c);
    res_t d = run(1, 0, 5, 0, 0, hold, 300, 1);
    show("genlock", d);
    CHECK(d.sets == 1 && !d.off, "a steady camera: set once"); CHECK(d.mean < a.mean - 5.0, "genlock gains");
    CHECK(fabs(d.ppm - 5) < 1.5, "rate"); CHECK(d.rep < 0.5 && d.late < 1.0, "stutter or tears");
    for (int s = 0; s < 8; s++) {
        ground = s < 4 ? 0 : 1;
        res_t e = run(1, 0, s & 1 ? -30 : 30, s & 2 ? 15 : 8, 0, hold, 300, 10u + (s & 3)); show(ground ? "genlock, camera warms up, ground" : "genlock, camera warms up", e);
        CHECK(e.sets <= (ground ? 3 : 1) && !e.off && !e.hz100, "the panel goes black, %d times", e.sets); CHECK(e.mean < a.mean - 3.5, "warm gains");
    }
    /* out of reach, the camera went on: never black, however long. Only on the ground a drift is put right */
    static const double AWAY[] = { 0.2, 0.9, 2, 4, 9, 30, 90 };
    for (ground = -1; ground <= 1; ground++)
        for (int i = 0; i < 7; i++) for (int s = 0; s < 4; s++) {
            away = AWAY[i]; jump = 0;
            res_t e = run(1, 0, s & 1 ? -20 : 20, s & 2 ? 10 : 0, 100, hold, 300, 40u + s);
            CHECK(e.sets <= (ground > 0 ? 3 : 1) && e.sets && !e.hz100 && !e.off && e.after < 8.5, "out of reach for %.1f s, ground %d: sets %d, 100 Hz %d, then %.2f ms", away, ground, e.sets, e.hz100, e.after);
        }
    /* a new battery: the pictures begin anywhere. Set again soon, and only once */
    for (ground = -1; ground <= 1; ground += 2) for (away = 10; away < 100; away += 37)
        for (jump = 700; jump < 16000; jump += 1700) {
            res_t e = run(1, 0, 5, 0, 100, hold, 300, 4);
            CHECK(!e.off && e.sets <= 2 && e.last_set < 100 + away + 6.5 && fabs(e.ppm - 5) < 1.5 && e.after < 8.5, "battery, %.0f s, %.0f us: sets %d, the last at %.1f s, %.1f ppm, then %.2f ms",
                  away, jump, e.sets, e.last_set, e.ppm, e.after);
        }
    away = 10; jump = 8000; ground = 1;
    { res_t e = run(1, 0, 5, 0, 100, hold, 300, 4); show("genlock, new battery", e); }
    /* the same in flight: not now, but once it has landed */
    ground = 0; lands = 200;
    { res_t e = run(1, 0, 5, 0, 100, hold, 300, 4); show("genlock, armed until 200 s", e); CHECK(e.sets == 2 && e.last_set >= 200 && e.last_set < 201, "armed: sets %d at %.1f s", e.sets, e.last_set); }
    lands = 1e9; ground = -1; away = 4;
    { res_t e = run(1, 0, 5, 0, 100, hold, 300, 4); show("genlock, VTX restarts in 4 s", e); CHECK(e.sets == 1 && !e.hz100, "restart in flight: sets %d", e.sets); }
    ground = 0; lands = 200;
    { res_t e = run(1, 0, 5, 0, 100, hold, 300, 4); show("genlock, the same, lands at 200 s", e); CHECK(e.sets == 2 && e.last_set > 200 && e.last_set < 204, "landed: sets %d at %.1f s", e.sets, e.last_set); }
    lands = 1e9; ground = -1;
    /* another craft: its rate is wrong at first, and put right on the ground only */
    away = 15; ppm2 = -25;
    for (ground = -1; ground <= 1; ground += 2) {
        res_t e = run(1, 0, 15, 0, 100, hold, 300, 4); show("genlock, another craft", e);
        CHECK(e.sets == (ground > 0 ? 3 : 2) && !e.hz100 && e.last_set < 160, "another craft, ground %d: sets %d at %.1f s", ground, e.sets, e.last_set);
    }
    ppm2 = 1e9; away = 10;
    /* the rate is known from an earlier run, right or wrong: set within 3 s; in flight never again, and no picture much later or torn */
    for (ground = -1; ground <= 1; ground++) {
        static const double OFF[] = { 0, 8, -8, 20, -20, 60, -60 };
        for (int i = 0; i < 7; i++) {
            char s[60]; snprintf(s, sizeof s, "stored rate %+.0f ppm off, ground %d", OFF[i], ground);
            stored = 5 + OFF[i];
            res_t e = run(1, 0, 5, 0, 0, hold, 300, 4); show(s, e);
            CHECK(e.set_s < 3 && !e.hz100 && !e.off, "%s: set at %.1f s", s, e.set_s);
            CHECK(e.sets <= (ground >= 0 ? 2 : 1) && e.last_set < 60, "%s: %d sets, the last at %.1f s", s, e.sets, e.last_set);       /* armed from second 60 on */
            if (fabs(OFF[i]) < 10 || ground > 0) CHECK(e.mean < a.mean - 3.5 && e.late < 2.0, "%s: %.2f ms, %.2f %% late", s, e.mean, e.late);
        }
    }
    /* The receiver's queue at the start (E3T, 2026-12-20: 12 ms of it for 0.3 s; the sync came 8 ms late ever after) */
    ground = 1; stored = 5;
    const res_t clean = run(1, 0, 5, 0, 0, hold, 120, 4);
    static const double JAM_S[] = { 0.15, 0.3, 0.7, 1.2, 1.9 };
    for (ground = -1; ground <= 1; ground += 2) for (int i = 0; i < 5; i++) for (jam = 5000; jam < 14000; jam += 3750) for (unsigned s = 4; s < 8; s++) {
        jam_s = JAM_S[i];
        const res_t e = run(1, 0, 5, 0, 0, hold, 120, s);
        CHECK(e.req < clean.req + 1.5 && e.mean < clean.mean + 1.5, "a queue of %.1f ms for %.2f s, ground %d: wants %.2f ms (else %.2f), mean %.2f (%.2f)", jam / 1e3, jam_s, ground, e.req, clean.req, e.mean, clean.mean);
        CHECK(e.set_s < 4.5 && e.sets <= (ground > 0 ? 2 : 1) && e.late < 2.0, "a queue at the start: set at %.1f s, %d times, %.2f %% late", e.set_s, e.sets, e.late);
    }
    /* if it lasts longer than that is looked for: put right on the ground, once, and never in flight */
    jam = 9000; jam_s = 5; ground = 1;
    { const res_t e = run(1, 0, 5, 0, 0, hold, 120, 4); show("genlock, a queue for 5 s", e); CHECK(e.sets <= 2 && e.last_set < 12 && e.req < clean.req + 1.5, "a long queue: %d sets, wants %.2f ms", e.sets, e.req); }
    jam = 2000; jam_s = 4;                                      /* too little to be told by, and the watch lets 5 ms pass: GL_LOOK */
    { const res_t e = run(1, 0, 5, 0, 0, hold, 120, 4); show("genlock, 2 ms for 4 s", e); CHECK(e.sets == 2 && e.last_set < 35 && e.slack < 1.5, "2 ms for 4 s: %d sets, the last at %.1f s, %.1f ms off", e.sets, e.last_set, e.slack); }
    jam = 9000; jam_s = 5;
    ground = 0; arms = 5;
    { const res_t e = run(1, 0, 5, 0, 0, hold, 120, 4); show("the same, armed at 5 s", e); CHECK(e.sets == 1 && !e.hz100, "a long queue, armed: %d sets", e.sets); }
    lands = 80;
    { const res_t e = run(1, 0, 5, 0, 0, hold, 120, 4); show("the same, lands at 80 s", e); CHECK(e.sets == 2 && e.last_set >= 80 && e.last_set < 81, "a long queue, landed: %d sets, the last at %.1f s", e.sets, e.last_set); }
    jam = jam_s = 0; lands = 1e9;
    /* The stored rate turns out wrong in flight (2026-12-20: -20.3 stored, -5): the panel goes on with our timing, and that is
     * what the pictures are measured against; it is not given up either, however far it drifts */
    arms = 15; stored = -20.3;
    { const res_t e = run(1, 0, -5, 0, 0, hold, 100, 4); show("a wrong rate in flight", e);
      CHECK(e.set && e.sets == 1 && !e.hz100 && !e.off && e.counted < 2.0, "a wrong rate in flight: set %d (%d), %.1f %% counted late", e.set, e.sets, e.counted); }
    lands = 280;
    { const res_t e = run(1, 0, -5, 0, 0, hold, 300, 4); show("the same, lands at 280 s", e);
      CHECK(e.set && e.sets == 2 && !e.hz100 && !e.off && e.last_set >= 280 && e.last_set < 281, "a wrong rate, landed: set %d (%d, the last at %.1f s), 100 Hz %d", e.set, e.sets, e.last_set, e.hz100); }
    arms = 60; lands = 1e9;
    stored = 1e9; ground = 1;
    /* The other choice of the panel's timing (setting panel_rows), with E3T's blocks as they come out of the equalizer */
    eq_us = 25;
    double gain = 0, gain_bot = 0, gain_top = 0;
    for (int c = 0; c < 20; c++) {
        const double ppm = -29 + 3 * c, T = PIC_US * (1 + ppm * 1e-6);
        int h1, v1; gl_timing_rows(T, 182 / 12.0, &h1, &v1);
        const double long_by = (h1 * (double)v1 / BEAM_PIXELS / T - 1) * 1e6;
        CHECK(v1 >= GL_V_MIN && v1 <= GL_V_TOP && long_by > 0 && long_by < 9, "%+.0f ppm: %dx%d, %.1f ppm long", ppm, h1, v1, long_by);
        rows_timing = 0; const res_t x0 = run(1, 0, ppm, 0, 0, hold, 60, 200u + c);
        rows_timing = 1; const res_t x1 = run(1, 0, ppm, 0, 0, hold, 60, 200u + c);
        CHECK(x1.mean < x0.mean + 0.4 && x1.late < 2.0 && x1.rep < 0.5 && x1.sets == 1, "%+.0f ppm, timing by rows: %.2f ms (%.2f), late %.2f %%", ppm, x1.mean, x0.mean, x1.late);
        gain += (x0.mean - x1.mean) / 20; gain_bot += (x0.bot - x1.bot) / 20; gain_top += (x0.top - x1.top) / 20;
    }
    rows_timing = 0; eq_us = 0;
    printf("timing by rows: %.2f ms sooner, top %.2f, bottom %.2f\n", gain, gain_top, gain_bot);
    CHECK(gain > 0.15 && gain_bot > 0.3, "the timing by rows gains");
    /* Threads woken sooner: the same work, less waiting. `want` is what the log says */
    stages = 1;
    double was = 0, is = 0, was_w = 0, is_w = 0;
    for (int c = 0; c < 12; c++) {
        batch = 16; row_wake = 4; const res_t x0 = run(1, 0, -29 + 5 * c, 0, 0, hold, 60, 300u + c);
        batch = 4;  row_wake = 1; const res_t x1 = run(1, 0, -29 + 5 * c, 0, 0, hold, 60, 300u + c);
        CHECK(x1.late < 2.0 && x1.rep < 0.5 && x1.sets == 1, "sooner woken: late %.2f %%, %d sets", x1.late, x1.sets);
        was += x0.mean / 12; is += x1.mean / 12; was_w += x0.req / 12; is_w += x1.req / 12;
    }
    printf("threads woken sooner: mean %.2f -> %.2f ms, want %.2f -> %.2f ms\n", was, is, was_w, is_w);
    CHECK(is < was - 0.1, "waking sooner gains");
    stages = 0; batch = 16; row_wake = 4;
    direct = 1;
    res_t x = run(0, 0, 5, 0, 0, hold, 300, 1); show("100 Hz, direct", x);
    CHECK(x.mean < b.mean - 3.5, "direct gains at 100 Hz");
    res_t y = run(1, 0, 5, 0, 0, hold, 300, 1); show("genlock, direct", y);
    CHECK(y.mean < d.mean - 0.8 && y.late < 2.0 && y.sets == 1, "direct gains with genlock");
    for (int s = 0; s < 4; s++) { res_t e = run(1, 0, s & 1 ? -30 : 30, s & 2 ? 15 : 8, 0, hold, 300, 10u + s); show("genlock, direct, camera warms up", e); CHECK(e.sets <= 3 && !e.hz100 && !e.off, "direct, warm"); }
    /* Ultra-Race: direct=1 + closed-loop media0_pll pixel-clock tracking (zero drift, single set, tighter GL_AHEAD_PLL).
     * pll_ahead 250 / pll_pct 90 (the defaults) trade ~2% late pictures for ~0.6 ms less latency (bench: torn 3.7% at 250/90,
     * 0.9% at 420/95): late < 2.5% here. */
    pll_lock = 1;
    res_t yp = run(1, 0, 5, 0, 0, hold, 300, 1); show("genlock, direct + media0_pll", yp);
    CHECK(yp.sets == 1 && !yp.off && yp.late < 2.5 && fabs(yp.slack) < 0.25 && yp.mean < y.mean - 0.25,
          "direct+pll steady: mean %.2f (vs %.2f), late %.2f%%, slack %.2f ms, sets %d", yp.mean, y.mean, yp.late, yp.slack, yp.sets);
    for (int s = 0; s < 4; s++) {
        ground = s < 2 ? 0 : 1;
        res_t ep = run(1, 0, s & 1 ? -30 : 30, 15, 0, hold, 300, 20u + s);
        show(ground ? "direct + pll, warms up, ground" : "direct + pll, warms up, flight", ep);
        CHECK(ep.sets == 1 && !ep.hz100 && !ep.off && ep.late < 2.5 && fabs(ep.slack) < 0.35 && ep.mean < y.mean,
              "direct+pll warm: sets %d, late %.2f%%, slack %.2f ms, mean %.2f", ep.sets, ep.late, ep.slack, ep.mean);
    }
    ground = 1;
    jam = 2000; jam_s = 4; stored = 5;
    {
        res_t ej = run(1, 0, 5, 0, 0, hold, 120, 4); show("direct + pll, 2 ms startup jam", ej);
        CHECK(ej.sets == 1 && !ej.off && ej.late < 2.5 && fabs(ej.slack) < 0.35,
              "direct+pll jam glide: sets %d, late %.2f%%, slack %.2f ms", ej.sets, ej.late, ej.slack);
    }
    jam = jam_s = 0; stored = 1e9;
    pll_lock = 0;
    direct = 0;
    static const struct { const mode_t_ *m; const char *a, *b; } OTHER[2] = { { &P1080_30, "1080p30, 100 Hz", "1080p30, genlock" }, { &P540_60, "540p60, 100 Hz", "540p60, genlock" } };
    for (int i = 0; i < 2; i++) {
        M = OTHER[i].m;
        res_t o = run(0, BEAM_MARGIN, 5, 0, 0, hold, 300, 1); show(OTHER[i].a, o);
        res_t e = run(1, 0, 5, 0, 0, hold, 300, 1); show(OTHER[i].b, e);
        CHECK(e.sets == 1 && !e.off && e.rep < 0.5 && e.late < 1.0 && e.mean < o.mean, "%s", OTHER[i].b);
        stored = 13;                                            /* its rate from an earlier run */
        e = run(1, 0, 5, 0, 0, hold, 300, 1); show("the same, stored rate 8 ppm off", e);
        CHECK(e.set_s < 4 && e.sets <= 2 && !e.off && !e.hz100 && e.late < 2.0 && e.mean < o.mean, "%s, stored rate", OTHER[i].b);
        stored = 1e9;
    }
    /* 540p90: 90 pictures a second. At the panel's 100 Hz one in nine stays for two refreshes (a beat of 10 Hz), and each waits 0 to
     * 10 ms more; at 90 Hz (dev.conf panel_90, gl_can) every one stays for one. The timing lies between the panel's 100 and 60 Hz ones. */
    M = &P540_90;
    {
        int h9, v9; gl_timing(PIC_US, ROW_US / M->lines, &h9, &v9);
        const double long9 = (h9 * (double)v9 / BEAM_PIXELS / PIC_US - 1) * 1e6;
        printf("540p90: panel %dx%d, %.4f Hz, a row %.2f us, %.1f ppm long\n", h9, v9, BEAM_PIXELS * 1e6 / (h9 * (double)v9), h9 / BEAM_PIXELS, long9);
        CHECK(v9 >= GL_V_MIN && v9 <= GL_V_TOP && h9 >= 2135 && h9 <= 3465 && long9 > 0 && long9 < 9, "540p90 timing %dx%d", h9, v9);
        CHECK(gl_can(PIC_US, 1) && !gl_can(PIC_US, 0) && gl_can(P720.pic, 0) && gl_can(P1080_30.pic / 2, 0) && gl_can(P540_60.pic, 0) && !gl_can(10000, 1), "gl_can");
        const res_t o = run(0, BEAM_MARGIN, 5, 0, 0, hold, 300, 1); show("540p90, 100 Hz", o);
        const res_t e = run(1, 0, 5, 0, 0, hold, 300, 1); show("540p90, genlock 90 Hz", e);
        printf("540p90 pacing: 100 Hz %.1f %% of the pictures uneven, %.2f %% never seen; 90 Hz %.2f %%, %.2f %%; mean once at 90 Hz %.2f ms\n", o.uneven, o.lost, e.uneven, e.lost, e.steady);
        CHECK(o.uneven > 8 && o.uneven < 14, "100 Hz: one in nine stays twice, %.1f %%", o.uneven);
        CHECK(e.sets == 1 && !e.off && e.rep < 0.5 && e.late < 1.0 && e.steady < o.mean - 1.5 && e.uneven < 0.5 && e.lost < 0.5, "540p90, genlock: %.2f ms (%.2f), uneven %.2f %%", e.mean, o.mean, e.uneven);
        stored = 13;
        const res_t f = run(1, 0, 5, 0, 0, hold, 300, 1); show("the same, stored rate 8 ppm off", f);
        CHECK(f.set_s < 4 && f.sets <= 2 && !f.off && !f.hz100 && f.late < 2.0 && f.mean < o.mean, "540p90, stored rate");
        stored = 1e9;
        for (int s = 0; s < 4; s++) {
            ground = s < 2 ? 0 : 1;
            const res_t w = run(1, 0, s & 1 ? -30 : 30, 8, 0, hold, 300, 10u + s); show("540p90, camera warms up", w); printf("  mean once at 90 Hz %.2f ms, uneven %.2f %%\n", w.steady, w.uneven);
            CHECK(w.sets <= (ground ? 3 : 1) && !w.off && !w.hz100 && w.late < 2.0 && w.mean < o.mean - 1.5, "540p90 warm: %d sets, %.2f ms", w.sets, w.mean);
        }
        ground = 1;
        direct = 1; pll_lock = 1;
        const res_t u9 = run(1, 0, 5, 0, 0, hold, 300, 1); show("540p90, 90 Hz direct + pll", u9);
        CHECK(u9.sets == 1 && !u9.off && u9.late < 2.5 && u9.uneven < 0.5 && fabs(u9.slack) < 0.3 && u9.steady < e.steady - 0.8,
              "540p90 direct+pll: steady %.2f (vs %.2f), late %.2f%%, slack %.2f ms", u9.steady, e.steady, u9.late, u9.slack);
        for (int s = 0; s < 2; s++) {
            ground = 0;
            const res_t uw = run(1, 0, s ? -30 : 30, 15, 0, hold, 300, 30u + s); show("540p90, direct + pll, warm", uw);
            CHECK(uw.sets == 1 && !uw.off && !uw.hz100 && uw.late < 2.5 && fabs(uw.slack) < 0.35,
                  "540p90 direct+pll warm: sets %d, late %.2f%%, slack %.2f ms", uw.sets, uw.late, uw.slack);
        }
        ground = 1; direct = 0; pll_lock = 0;
    }
    /* Picture: Native. Before, it was handed over when complete and the panel kept its 100 Hz */
    static const struct { const mode_t_ *m; const char *name; } SMALL[] = { { &P720, "720p60" }, { &P540_60, "540p60" }, { &P540_90, "540p90" }, { &P1080_30, "1080p30" } };
    for (int i = 0; i < 4; i++) {
        char s[60];
        M = SMALL[i].m;
        small = 0; stored = 1e9; const res_t f1 = run(1, 0, 5, 0, 0, hold, 300, 1);
        snprintf(s, sizeof s, "%s fullscreen, genlock", SMALL[i].name); show(s, f1);
        small = 1; whole = 1; const res_t w0 = run(0, BEAM_MARGIN, 5, 0, 0, hold, 300, 1); whole = 0;
        snprintf(s, sizeof s, "%s native, as before", SMALL[i].name); show(s, w0);
        const res_t e0 = run(0, BEAM_MARGIN, 5, 0, 0, hold, 300, 1); snprintf(s, sizeof s, "%s native, early, 100 Hz", SMALL[i].name); show(s, e0);
        const res_t e1 = run(1, 0, 5, 0, 0, hold, 300, 1); snprintf(s, sizeof s, "%s native, genlock", SMALL[i].name); show(s, e1); printf("  mean once it is set %.2f ms (fullscreen %.2f), uneven %.2f %%\n", e1.steady, f1.steady, e1.uneven);
        CHECK(e0.mean < w0.mean - 3.0 && e0.late < 1.0, "%s native, early: %.2f ms (%.2f), late %.2f %%", SMALL[i].name, e0.mean, w0.mean, e0.late);
        CHECK(e1.steady < w0.mean - 5.0 && e1.late < 1.0 && e1.rep < 0.5 && e1.sets == 1 && !e1.off, "%s native, genlock: %.2f ms (%.2f), late %.2f %%, sets %d", SMALL[i].name, e1.steady, w0.mean, e1.late, e1.sets);
        if (TOP) {      /* only letting it through, with a full picture's deadlines, tears */
            small = 2; const res_t n0 = run(0, BEAM_MARGIN, 5, 0, 0, hold, 300, 1), n1 = run(1, 0, 5, 0, 0, hold, 300, 1); small = 1;
            printf("  with a full picture's deadlines: late %.1f %% at 100 Hz, %.1f %% with genlock\n", n0.late, n1.late);
            CHECK(i ? n0.late > 5.0 : n1.late > 5 * e1.late + 0.5, "%s: the small picture's deadlines are needed", SMALL[i].name);
        }
        /* a battery changed while armed: the panel's sync is anywhere then and is not set again. Later, but not torn */
        ground = 0; away = 10;
        for (jump = 700; jump < 16000; jump += 1700) {
            const res_t e = run(1, 0, 5, 0, 100, hold, 300, 4);
            if (TOP) CHECK(e.sets == 1 && !e.hz100 && e.late < 2.0, "%s native, begins %.0f us later in flight: late %.2f %%, sets %d", SMALL[i].name, jump, e.late, e.sets);
        }
        jump = 8000; ground = 1;
        for (int k = 0; k < 4; k++) {
            const res_t e = run(1, 0, k & 1 ? -30 : 30, k & 2 ? 15 : 8, 0, hold, 300, 10u + k);
            CHECK(e.sets <= 3 && !e.off && !e.hz100 && e.late < 2.0, "%s native, camera warms up: late %.2f %%, sets %d", SMALL[i].name, e.late, e.sets);
        }
    }
    small = 0; stored = 1e9;
    M = &P720;
    int worst = 0; double mx = 0; for (unsigned s = 0; s < 40; s++) { res_t e = run(1, 0, rnd() * 80 - 40, rnd() * 10, 0, hold, 120, 100u + s); if (e.sets > worst) worst = e.sets; if (e.mean > mx) mx = e.mean; CHECK(!e.off, "seed %u", s); }
    printf("40 cameras: at most %d sets, worst mean %.2f ms\n", worst, mx);
    int h, v; gl_timing(PIC_US, 14.82, &h, &v); printf("nominal timing %dx%d: %.2f ppm long\n", h, v, (h * (double)v / BEAM_PIXELS / PIC_US - 1) * 1e6);
    clock_runs(hold);
    printf(fails ? "FAIL %d\n" : "ok\n", fails);
    return fails != 0;
}

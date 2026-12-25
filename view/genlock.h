/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* The panel at the camera's rate. At its own 100 Hz the panel reads a picture in 9.6 ms that took 16 ms to arrive, and its
 * refreshes fall anywhere within the 16.7 ms of a picture: a row waits 3 to 17 ms, and pictures stay for 10 or 20 ms in turn. At
 * the camera's 60 Hz the panel goes down its rows about as fast as they come in, so every row waits the same 3 ms.
 *
 * As the Analog mod's pace.h (where all this was measured on the goggles), but for whole buffers: a picture is handed over
 * when its first row is written, not written into the one on the panel. The panel's timing cannot be changed without
 * stopping it, which can be seen. So the camera is watched for some seconds, then the panel is set once, to its rate
 * within a few millionths and the sync just after a picture's first rows. All times in us of the goggles' clock; the
 * panel's clock is the same (pace.h: to a millionth). Plain arithmetic, tested on a computer: test/genlock_test.c.
 *
 * No timing fits a camera exactly, and what is left adds up: 7 ppm are 0.4 ms a minute, and after half an hour pictures are
 * skipped and repeated for two minutes. Where the panel's clock itself can be moved while it runs (trim.h, `lock`), it follows
 * the camera instead (gl_follow, as pace.h does): the sync stays where it is wanted, and the panel is not set again. */
#ifndef OFDM_GENLOCK_H
#define OFDM_GENLOCK_H
#include <math.h>
#include <string.h>
#include "beam.h"

#define GL_BLANK    16          /* rows from the sync to the first one shown */
#define GL_V_MIN    1112
#define GL_V_MAX    1320
#define GL_SECONDS  32          /* the line through the pictures' beginnings goes over so many */
#define GL_FIRST    20          /* so many before the panel is set: the rate is good to about 1 ppm then */
#define GL_MIN      30          /* pictures a second, else that second does not count */
#define GL_MOST     128         /* pictures a second that are noted: 90 at 540p90 (80 cut off its last tenth) */
#define GL_AHEAD    680.0       /* open-loop margin added to what nine in ten pictures need */
#define GL_AHEAD_PLL gl_ahead_pll /* closed-loop media0_pll margin, dev.conf pll_ahead (default 250 us) */
static double gl_ahead_pll = 250.0;
static int gl_pll_pct = 90;         /* percentile of the needs with the PLL, dev.conf pll_pct */
#define GL_HAND     1750.0      /* from the first row written to the sync: BEAM_LATCH and thermal drift margin */
#define GL_PLL_MAX_PPM  200.0   /* max pixel-clock trim (+-200 ppm, safely inside TRIM_MOST=250 ppm) */
#define GL_PLL_STEP_PPM 4.0     /* max ppm change per control tick (smooth MIPI DSI tracking) */
#define GL_SLOWER   2e-6        /* rather a little slow: the sync then comes later, not too early */
#define GL_STRAY    1000.0      /* a beginning this much before the line is not one of this camera's; after it: twice that */
#define GL_JUMP     300.0       /* nor are GL_BAD seconds this far off it */
#define GL_STRAYS   90          /* so many in a row: another camera, or this one switched off and on */
#define GL_EARLY    (-600.0)    /* the sync against the wanted one: set it again beyond these */
#define GL_FAR      5000.0
#define GL_BAD      3           /* seconds in a row */
#define GL_SETS     3           /* then the panel gets its 100 Hz back: one that blinks is worse */
#define GL_LONG     300         /* good seconds: what comes after is a new matter */
/* Setting the panel makes it black for a moment, so a camera that comes back is told from one that was only out of
 * reach: the latter's pictures begin on the same line as before, however long it was away. One that was switched off
 * (a new battery) begins anywhere; its rate is about the old one, so its line is known after a few seconds. */
#define GL_AGAIN    2           /* seconds for the line, with a rate from before */
#define GL_PAUSE    1e6         /* us without a picture: it may have been switched off */
#define GL_BACK     20          /* so many strays in a row are enough after that */
#define GL_LOST     8e6         /* us: nobody's camera comes back in flight after so long and on another line */
#define GL_SOON     6e6         /* us since it came back: still on the ground, if its OSD does not say */
#define GL_LATEST   26e6        /* the same for the first time that the panel is set */
#define GL_GUESS    3e-6        /* a rate from before: rather this much too slow. A sync that comes ever later costs a little, one too early whole pictures */
#define GL_OTHER    12e-6       /* a rate this far from the one the panel was set to: another camera */
/* A tune begins with a queue that the receiver still works off (E3T: up to 12 ms of it, for 0.3 s), so the first pictures are
 * late and need a later sync than any after them. Such a second must not decide where the sync goes. */
#define GL_JAM      1800.0      /* nine in ten begin within this of the earliest, else it is one of those */
#define GL_STARTS   3           /* only the first seconds are judged so: later ones are what reception is like */
#define GL_LOOK     8           /* after so many seconds the sync of a panel that was set sooner is looked at again */
#define GL_WORSE    1500.0      /* and moved, once and on the ground only, if it is this far from what it should be */
#define GL_NEAR     2000.0      /* instead of GL_FAR while it costs nothing to set the panel again */
/* With `lock`. All ppm: more is a faster clock and a shorter refresh */
#define GL_CLOCK    250.0       /* the clock is moved no further (TG_CLOCK_MOST_PPM) */
#define GL_STEP     10.0        /* nor by more at once. gl_follow comes every third refresh; 100 a refresh did no harm (pace.h) */
#define GL_REACH    150.0       /* a camera further from the timing is not followed: 100 are left to work off what the sync is off by */
#define GL_PULL     0.3         /* for a us off: back in 3.3 s, far slower than beam_seen follows; all of GL_CLOCK from 0.8 ms on */
#define GL_LEARN    0.0025      /* the same a second, kept: what the clock itself is off by. Slow, so that it does not swing */
#define GL_CLOSE    100.0       /* us: further off it is on its way, that says nothing about the clock */
#define GL_LEARNT   20.0        /* no more than that */
#define GL_OLD      200e3       /* us: a sync or a picture older than that does not tell where they are now */
/* Whether the clock does what it is told (gl_vain): the sync has to go where the clock should have brought it */
#define GL_TOLD     600.0       /* us that it should have made: twice GL_JUMP, by which a camera's line may be wrong unnoticed */
#define GL_VAIN     2           /* so many times in a row that it did not */
#define GL_TRY      60.0        /* seconds; slower than that, and the rate's error is most of what is seen */

typedef struct {
    double T0;                              /* a picture's nominal length; 0: no camera */
    double t0, last; double k;              /* the first beginning; the last one and its number */
    double late[GL_MOST], need[GL_MOST]; int n, nn; double from;   /* this second's */
    double lk[GL_SECONDS], ly[GL_SECONDS], lr[GL_SECONDS]; int m;  /* per second: number, lateness, need after the line */
    unsigned char lj[GL_SECONDS]; int jams; /* its needs do not count (GL_JAM); seconds left out altogether */
    double a, b, req;                       /* the line: t0 + k T0 + a + b k; a sync is wanted `req` after it */
    double would;                           /* what `req` would be now: with `set` that one stays as the panel was set */
    int strays, jumps, set, due, bad, sets, good, off;             /* off: 2 if the panel could not be set */
    int every;                              /* refreshes a picture stays: 2 at 30 pictures a second (T0 is then half of one) */
    double rate, was;                       /* b of the camera before, and the one the panel was set to */
    double away, lost, came;                /* us: this pause; the one before this camera; when it came */
    int again;                              /* pictures on the line after a pause */
    int seeded;                             /* the rate is from an earlier run */
    int known, fresh, wrong, quick;         /* rate is; the camera was switched on since the panel was set; the panel has
                                             * another one's rate; it was set with `rate`, not yet checked */
    int looked, better, moved;              /* GL_LOOK was; `would` is to be taken; it was, with one set more */
    double ran;                             /* us a row with the timing that the panel was given, 0: none. h, v: the next one's */
    double slack;                           /* of the last second, with `set` */
    int h, v;
    int lock;                               /* the panel's clock can be moved */
    double clock, learnt;                   /* ppm: as it was last told; the part of it that was learnt */
    int out;                                /* strays of this second */
    int vain, based;                        /* how often in a row it did not do it; the four below have begun */
    double x0, since, told, drift;          /* us: the slack then, and when; what the clock should have made since; what it had to */
    double given, per, then;                /* us: the refresh that the panel was given, 0: none; the camera's, the last time that it was
                                             * sure; gl_follow was last here */
    int pll_lock;                           /* 1: closed-loop media0_pll fractional pixel-clock tracking active */
    double pll_trim, pll_learnt, pll_clock; /* ppm: target trim, integral drift term, slew-limited applied trim */
} genlock_t;

/* Whether the panel is given a camera's rate (us a refresh, panel_every() applied). 60 Hz is what it is known to do;
 * 90 Hz (540p90) only with `at90` (dev.conf panel_90): its timing lies between the 100 and the 60 Hz ones the panel
 * runs, but it was never seen on the goggles. Else the panel keeps its 100 Hz. */
#define GL_60_FROM  16000.0
#define GL_60_TO    17400.0
#define GL_90_FROM  10900.0
#define GL_90_TO    11400.0
static inline int gl_can(double T0, int at90) {
    return (T0 >= GL_60_FROM && T0 <= GL_60_TO) || (at90 && T0 >= GL_90_FROM && T0 <= GL_90_TO);
}

static inline void gl_camera(genlock_t *g, double T0) {     /* from the beginning, but not how often it was set */
    const genlock_t o = *g;
    memset(g, 0, sizeof *g);
    g->T0 = T0; g->sets = o.sets; g->off = o.off; g->h = o.h; g->v = o.v; g->every = o.every;
    g->pll_lock = o.pll_lock;
    g->rate = o.rate; g->was = o.was; g->lost = o.lost; g->came = o.came;
    g->seeded = o.seeded; g->known = o.known; g->fresh = o.fresh; g->wrong = o.wrong; g->quick = o.quick;
    g->looked = o.looked; g->moved = o.moved; g->ran = o.ran;
    g->lock = o.lock; g->clock = o.clock; g->learnt = o.learnt; g->given = o.given; g->per = o.per; g->then = o.then;
    if (g->known) g->b = g->rate;
}

static inline double gl_at(const genlock_t *g, double k) { return g->t0 + k * g->T0 + g->a + g->b * k; }
static inline double gl_period(const genlock_t *g) { return g->T0 + g->b; }
static inline double gl_ppm(const genlock_t *g) { return g->T0 > 0.0 ? g->b / g->T0 * 1e6 : 0.0; }

/* The panel's clock can be moved (trim_open). Stays so whatever the camera does */
static inline void gl_lock(genlock_t *g, int on) { g->lock = on; }
/* The clock was given its own rate by somebody else (trim_own: another view has the panel, it is at 100 Hz) */
static inline void gl_unclock(genlock_t *g) { g->clock = 0.0; }
/* How much faster the clock must run for a refresh of `own` us to last as long as one of `per` */
static inline double gl_fit(double own, double per) { return per > 0.0 ? (own / per - 1.0) * 1e6 : 0.0; }
/* The clock can bring the panel, as it was set, to this camera */
static inline int gl_reach(const genlock_t *g) {
    return g->lock && g->given > 0.0 && g->T0 > 0.0 && fabs(gl_fit(g->given, gl_period(g))) <= GL_REACH;
}

static inline void gl_sort(double *x, int n) {
    for (int i = 1; i < n; i++) {
        const double t = x[i]; int k = i;
        for (; k > 0 && x[k - 1] > t; k--) x[k] = x[k - 1];
        x[k] = t;
    }
}

/* The panel's timing for that rate: a refresh at most a few ppm longer than a picture, rows about as fast as they come
 * in (`in` us a row). One ppm too many adds up to as much as 150 us of mean wait in five minutes. */
static inline void gl_timing(double T, double in, int *h, int *v) {
    const double want = T * BEAM_PIXELS * (1.0 + GL_SLOWER);
    double best = 1e18;
    *h = 0; *v = 0;
    for (int i = GL_V_MIN; i <= GL_V_MAX; i++) {
        const double k = ceil(want / i);
        const double cost = (k * i / want - 1.0) * 150e6 + fabs(k / BEAM_PIXELS - in) * 1080.0 / 2.0;
        if (cost < best) { best = cost; *h = (int)k; *v = i; }
    }
}

/* Another choice of the same, for pictures of 60 Hz (view.c's setting panel_rows). The rows need not be read as slowly as they
 * come: the sync has to wait GL_HAND for the first row's hand-over anyway, and that is a lead which a panel that reads
 * faster uses up towards the last row, so all below the first is seen sooner. How fast is best follows from both ends;
 * more lines than GL_V_TOP this panel was never given. */
#define GL_V_TOP    1241        /* taken by the panel in flight logs: 1113 to 1241 lines */
#define GL_UNEVEN   500.0       /* us that the last row may be late against the first */
static inline void gl_timing_rows(double T, double in, int *h, int *v) {
    const double want = T * BEAM_PIXELS * (1.0 + GL_SLOWER);
    double best = 1e18;
    *h = 0; *v = 0;
    for (int i = GL_V_MIN; i <= GL_V_TOP; i++) {
        const double k = ceil(want / i), row = k / BEAM_PIXELS;
        const double last = 1080.0 * in + GL_UNEVEN - (1080.0 + GL_BLANK) * row;
        const double cost = (k * i / want - 1.0) * 150e6 + (last > GL_HAND ? last : GL_HAND) + (GL_BLANK + 540.0) * row;
        if (cost < best) { best = cost; *h = (int)k; *v = i; }
    }
}

static inline void gl_second(genlock_t *g) {
    const int n = g->n, nn = g->nn, out = g->out;
    g->n = g->nn = g->out = 0;
    const int min = g->every > 1 ? GL_MIN / g->every : GL_MIN;
    if (n < min || nn < min) {
        /* A camera that begins about GL_STRAY off the line: some pictures count, others do not, for neither of them it is
         * another one, and the clock would hold for good. (Without `lock` as it always was) */
        if (g->lock && n < min && n + out >= min && ++g->jumps >= GL_BAD) { if (g->quick) g->known = 0; gl_camera(g, g->T0); }
        return;
    }
    gl_sort(g->late, n); gl_sort(g->need, nn);
    int jam = g->m < GL_STARTS && g->late[n * 9 / 10] - g->late[2] > GL_JAM;
    if (jam && g->late[n / 2] - g->late[2] > GL_JAM / 2 && g->jams < GL_STARTS) { g->jams++; return; }     /* all of it: no line either */
    const double off = g->late[2] - g->a - g->b * g->k;
    g->jumps = g->m > 4 && fabs(off) > GL_JUMP ? g->jumps + 1 : 0;
    if (g->jumps) {
        if (g->jumps >= GL_BAD) { if (g->quick) g->known = 0; gl_camera(g, g->T0); }
        return;
    }
    if (g->m == GL_SECONDS) {
        memmove(g->lk, g->lk + 1, (GL_SECONDS - 1) * sizeof *g->lk);
        memmove(g->ly, g->ly + 1, (GL_SECONDS - 1) * sizeof *g->ly);
        memmove(g->lr, g->lr + 1, (GL_SECONDS - 1) * sizeof *g->lr);
        memmove(g->lj, g->lj + 1, (GL_SECONDS - 1) * sizeof *g->lj);
        g->m--;
    }
    /* messages come late, never early: the earliest count (the third, for a false one). Needs: 90th pct open-loop, 95th pct with zero-slack PLL */
    const int nq = g->pll_lock ? (nn * gl_pll_pct) / 100 : (nn * 9) / 10;
    g->lk[g->m] = g->k; g->ly[g->m] = g->late[2]; g->lr[g->m] = g->need[nq < nn ? nq : nn - 1]; g->lj[g->m] = (unsigned char)jam; g->m++;
    double x = 0, y = 0, xx = 0, xy = 0;
    for (int i = 0; i < g->m; i++) { x += g->lk[i]; y += g->ly[i]; }
    x /= g->m; y /= g->m;
    for (int i = 0; i < g->m; i++) { const double d = g->lk[i] - x; xx += d * d; xy += d * (g->ly[i] - y); }
    int clear = 0;
    for (int i = 0; i < g->m; i++) clear += !g->lj[i];
    const int enough = g->m >= GL_FIRST || (g->known && g->m >= GL_AGAIN && clear);
    g->b = g->known && g->m < GL_FIRST ? g->rate : g->m > 2 && xx > 0.0 ? xy / xx : 0.0;
    if (g->m >= GL_FIRST) { g->rate = g->b; g->known = 1; }
    g->a = y - g->b * x;
    /* needs were noted as lateness too: against t0 + k T0 */
    double r[GL_SECONDS];
    int nr = 0;
    for (int i = 0; i < g->m; i++) if (!g->lj[i] || !clear) r[nr++] = g->lr[i] - g->a - g->b * g->lk[i];
    gl_sort(r, nr);
    g->would = r[((nr - 1) * 3) / 4] + (g->pll_lock ? GL_AHEAD_PLL : GL_AHEAD); /* of two or three seconds never the worst */
    if (!g->set) g->req = g->would;
    else if (g->pll_lock) {
        /* Instant upward protection against line-fit shifts/jams; smooth downward glide once rate is established. */
        const double dr = g->would - g->req;
        if (dr > 0.0) g->req = g->would;
        else if (g->m >= GL_FIRST) g->req += dr < -50.0 ? -50.0 : dr;
    }
    if (g->quick && g->m >= GL_FIRST) {
        g->quick = 0;
        /* (`set` stays: until it is set again the panel does run with our timing) */
        if (!g->pll_lock && fabs(g->b - g->was) > GL_OTHER * g->T0 && !gl_reach(g)) { g->wrong = g->fresh = 1; if (!g->off) g->due = 1; }
    }
    if (!g->set && !g->off && enough) g->due = 1;
}

/* A picture begins */
static inline void gl_begin(genlock_t *g, double T0, double t) {
    if (T0 != g->T0) {
        g->wrong = g->T0 > 0.0; g->known = g->quick = g->sets = g->looked = g->moved = 0; g->fresh = 1; g->lost = GL_LOST; g->came = t;
        gl_camera(g, T0);
    }
    if (g->t0 == 0.0) { g->t0 = g->last = g->from = t; g->k = 0; }
    if (t - g->last > GL_PAUSE && g->away == 0.0) { g->away = t - g->last; g->n = g->nn = 0; g->from = t; }
    const double k = g->k + floor((t - g->last) / (T0 + g->b) + 0.5), late = t - g->t0 - k * T0;
    const double off = late - g->a - g->b * k;
    if (g->m >= 2 && (off < -GL_STRAY || off > 2 * GL_STRAY)) {
        g->out++;
        if (++g->strays > (g->away > 0.0 ? GL_BACK : GL_STRAYS)) {
            if (g->away > 0.0) { g->fresh = 1; g->lost = g->away; g->came = t; g->sets = g->looked = g->moved = 0; }
            gl_camera(g, T0);
        }
        return;
    }
    g->strays = 0;
    if (g->away > 0.0 && ++g->again > GL_BACK) { g->away = 0.0; g->again = 0; }        /* it is the same one */
    g->k = k; g->last = t;
    if (g->n < GL_MOST) g->late[g->n++] = late;
    if (t - g->from >= 1e6) {
        gl_second(g);
        if (g->t0 == 0.0) { g->t0 = g->last = t; g->k = 0; }       /* another camera */
        g->from = t;
    }
}

/* The earliest sync that the picture which began last could have been shown at: gl_row over its rows */
static inline double gl_row(int row, int lines, double row_us, double t) {
    const double w = t - (GL_BLANK + row * lines) * row_us;
    return row == 0 && t + GL_HAND > w ? t + GL_HAND : w;
}
/* The same when the rows go into the picture that is on the panel: nothing is handed over, so nothing waits for that */
static inline double gl_row_direct(int row, int lines, double row_us, double t) { return t - (GL_BLANK + row * lines) * row_us; }
/* A small picture in the panel's middle (beam_top): the panel goes down it faster than its rows come, so its last row says where
 * the sync goes, not the first one's hand-over. There a held-up row would tear, so more is kept than GL_AHEAD: BEAM_MARGIN in all */
#define GL_TAIL (BEAM_MARGIN - GL_AHEAD)
static inline double gl_row_small(int row, int top, int lines, double row_us, double t) {
    const double w = t + GL_TAIL - (GL_BLANK + top + row * lines) * row_us;
    return row == 0 && t + GL_HAND > w ? t + GL_HAND : w;
}
static inline void gl_need(genlock_t *g, double sync) {
    if (g->t0 > 0.0 && g->nn < GL_MOST && !g->strays) g->need[g->nn++] = sync - g->t0 - g->k * g->T0;
}

/* With `every` > 1 the rows come slower than the panel reads them: a picture that began at `t` must not be handed over for
 * a refresh earlier than this, half a refresh before its own; nor just before that one, which may still take it */
static inline double gl_not_before(const genlock_t *g, double t) { return t + g->req - 0.5 * gl_period(g); }

/* A wanted sync, any one */
static inline double gl_sync(const genlock_t *g) { return gl_at(g, g->k) + g->req; }

/* The panel's sync against the wanted one */
static inline double gl_slack(const genlock_t *g, const beam_t *b) {
    const double T = beam_nominal(b);
    double x = fmod(b->at - gl_sync(g), T);
    if (x < -0.3 * T) x += T;
    if (x > 0.7 * T) x -= T;
    return x;
}

/* May a small picture be handed over from its first row on? Only if the panel's sync is where it was wanted, or later: with
 * one that is earlier by more than what is kept (a camera switched on in flight) the lower rows would tear all the time */
static inline int gl_small_ready(const genlock_t *g, const beam_t *b) {
    return b->own > 0.0 && g->req > 0.0 && g->m > 0 && b->steady >= BEAM_STEADY && gl_slack(g, b) >= -(GL_AHEAD + GL_TAIL);
}

/* The same against where it would be put now */
static inline double gl_worse(const genlock_t *g, const beam_t *b) { return gl_slack(g, b) + g->req - g->would; }

/* The rate that this mode's camera had the last time */
static inline void gl_rate(genlock_t *g, double ppm) { g->rate = g->b = ppm * 1e-6 * g->T0; g->known = g->seeded = 1; }
static inline double gl_slower(const genlock_t *g) { return g->m < GL_FIRST && g->known ? 1.0 + GL_GUESS : 1.0; }

/* The panel did not take it: it has its 100 Hz */
static inline void gl_refused(genlock_t *g) {
    g->set = g->due = g->bad = g->good = g->quick = g->better = 0;
    g->ran = g->given = 0.0;
    g->pll_trim = g->pll_learnt = g->pll_clock = 0.0;
}

static inline double gl_pll_bound(double ppm) {
    return ppm > GL_PLL_MAX_PPM ? GL_PLL_MAX_PPM : ppm < -GL_PLL_MAX_PPM ? -GL_PLL_MAX_PPM : ppm;
}

/* Closed-loop PI step for media0_pll pixel clock (+ppm = faster clock = shorter period = earlier sync).
 * Returns the slew-limited ppm to write via trim_set(), or 0.0 when PLL lock is inactive. */
static inline double gl_pll_step(genlock_t *g, const beam_t *b, double dt_s) {
    if (!g->pll_lock || !g->set || g->off || b->own <= 0.0 || b->steady < BEAM_STEADY || g->h <= 0 || g->v <= 0 || g->T0 <= 0.0) {
        g->pll_trim = 0.0;
        if (g->pll_clock > GL_PLL_STEP_PPM) g->pll_clock -= GL_PLL_STEP_PPM;
        else if (g->pll_clock < -GL_PLL_STEP_PPM) g->pll_clock += GL_PLL_STEP_PPM;
        else g->pll_clock = 0.0;
        return g->pll_clock;
    }
    const double T_nom = (double)g->h * (double)g->v / BEAM_PIXELS;
    const double T_cam = gl_period(g);
    const double fit   = (T_nom / T_cam - 1.0) * 1e6;
    const double x     = gl_slack(g, b);          /* >0: sync late (need +ppm faster); <0: sync early (need -ppm slower) */
    g->slack = x;
    const double ax   = fabs(x);
    const double soft = 350.0;
    /* Critically damped PI (Kp=0.25 ppm/us, Ki=0.015 ppm/(us*s) -> zeta ~ 1.02, tau ~ 4 s). */
    const double pull = (ax > soft ? (0.25 * soft + 0.35 * (ax - soft)) : 0.25 * ax) * (x < 0.0 ? -1.0 : 1.0);
    const double near = x > 400.0 ? 400.0 : x < -400.0 ? -400.0 : x;
    const double next_l = g->pll_learnt + 0.015 * near * dt_s;
    const double cand   = fit + next_l + pull;
    if (fabs(cand) < GL_PLL_MAX_PPM || (cand > 0.0 ? near < 0.0 : near > 0.0)) {
        g->pll_learnt = next_l > 140.0 ? 140.0 : next_l < -140.0 ? -140.0 : next_l;
    }
    g->pll_trim = gl_pll_bound(fit + g->pll_learnt + pull);
    const double d = g->pll_trim - g->pll_clock;
    g->pll_clock += d > GL_PLL_STEP_PPM ? GL_PLL_STEP_PPM : d < -GL_PLL_STEP_PPM ? -GL_PLL_STEP_PPM : d;
    return g->pll_clock;
}

/* The panel is about to be set: where its sync goes is taken from what is known by now */
static inline void gl_take(genlock_t *g) { g->req = g->would; g->based = 0; }

/* What a row lasts on the panel as it runs now, 0: its 100 Hz. Not by `set`: that says whether the timing is the one
 * wanted, and the panel keeps ours also while it is not (another camera, a wrong rate, in flight) */
static inline double gl_runs(const genlock_t *g, const beam_t *b) {
    return b->own <= 0.0 ? 0.0 : g->ran > 0.0 ? g->ran : g->h / BEAM_PIXELS;
}
/* And with the timing that it has or, while one is due, will get */
static inline double gl_next(const genlock_t *g) { return g->set && !g->due && g->ran > 0.0 ? g->ran : g->h / BEAM_PIXELS; }

/* The panel was set to the line as it is; ok 0: it could not be */
static inline void gl_done(genlock_t *g, int ok) {
    g->set = ok; g->sets++; g->moved += g->better;
    g->due = g->bad = g->good = g->fresh = g->wrong = g->better = 0;
    g->ran = ok ? g->h / BEAM_PIXELS : 0.0;
    g->based = 0;
    g->given = ok ? g->h * (double)g->v / BEAM_PIXELS : 0.0;
    g->quick = g->m < GL_FIRST; g->was = g->b;
    g->pll_trim = g->pll_learnt = g->pll_clock = 0.0;
    if (!ok) g->off = 2;
}

/* What to do with the panel. A panel that goes black in flight is worse than one that is late or tears: it is set only
 * on the ground, for a camera that was switched on since or has drifted too far. ours: it has our timing; ground: 1 the
 * craft's OSD says that it is disarmed, 0 it does not, but did before, -1 it never said so: then the first moments are
 * taken for the ground, and a drift is left alone. */
enum { GL_LEAVE, GL_HELD, GL_SET, GL_OWN };                     /* GL_HELD: go on with the timing it has; GL_OWN: 100 Hz */
static inline int gl_panel(genlock_t *g, const beam_t *b, int ours, int ground, double now) {
    if (g->off == 2) return ours ? GL_OWN : GL_LEAVE;
    if (!g->due && !g->off) return GL_LEAVE;
    const int may = ground >= 0 ? ground : now - g->came < (ours || g->seeded ? GL_SOON : GL_LATEST) && g->lost >= GL_LOST;
    if (!ours) return g->due && may ? GL_SET : GL_LEAVE;
    if (b->steady < BEAM_STEADY || g->m < 1) return GL_LEAVE;  /* where they stand is not known yet */
    const double x = gl_slack(g, b);
    /* The clock works off what the sync is off by. On the ground that may be too long: 5 ms take it 20 s, and nobody has to
     * wait for that when a moment of black will do. (wrong: another mode, whose rows have another speed) */
    const int clock = gl_reach(g) && !g->off && !(g->wrong && ground == 1);
    if (clock && ground == 1 && x > GL_FAR && g->sets < GL_SETS + g->moved) return GL_SET;
    if (!clock && g->better && !g->wrong && fabs(gl_worse(g, b)) > GL_WORSE) {
        if (ground == 1 && !g->off) return GL_SET;
        if (ground == 0) return GL_LEAVE;                       /* once it has landed */
    }
    if (!clock && (g->fresh || (ground == 1 && !g->off)) && (g->wrong || x < GL_EARLY || x > (may && g->fresh ? GL_NEAR : GL_FAR))) {
        if (may) return g->off ? GL_OWN : GL_SET;
        if (ground == 0) return GL_LEAVE;                       /* once it has landed */
    }
    g->slack = x;
    g->due = g->off = g->bad = g->fresh = g->wrong = g->better = 0;
    g->set = 1;
    g->based = 0;
    if (g->lock) g->quick = g->m < GL_FIRST;                    /* it may be another camera: as after gl_done */
    return GL_HELD;
}

/* Once a second, with the panel's rhythm. 1: out of bounds for too long, it is due again or given up */
static inline int gl_watch(genlock_t *g, const beam_t *b) {
    if (!g->set || b->steady < BEAM_STEADY || g->m < 1) return 0;
    const double x = gl_slack(g, b);
    g->slack = x;
    if (g->wrong) return 0;                                     /* known, and due: it drifts until it can be set */
    if (gl_reach(g)) {                                          /* nothing that the clock does not put right */
        if (!g->looked && g->m >= GL_LOOK) {
            g->looked = 1;
            if (fabs(gl_worse(g, b)) > GL_WORSE) gl_take(g);
        }
        if (x < GL_EARLY || x > GL_FAR) {
            g->good = g->bad = 0;                               /* (it does not? gl_vain) */
            return 0;
        }
    }
    if (!g->looked && g->m >= GL_LOOK) {
        g->looked = 1;
        if (!g->pll_lock && fabs(gl_worse(g, b)) > GL_WORSE) g->better = g->due = 1;
    }
    if (g->pll_lock && fabs(g->pll_trim) < GL_PLL_MAX_PPM - 10.0 && x >= -1500.0 && x <= GL_FAR) {
        g->bad = 0; if (++g->good > GL_LONG) { g->sets = 1; g->moved = 0; } return 0;
    }
    if (x >= GL_EARLY && x <= GL_FAR) { g->bad = 0; if (++g->good > GL_LONG) { g->sets = 1; g->moved = 0; } return 0; }
    g->good = 0;
    if (++g->bad < GL_BAD) return 0;
    g->bad = g->set = 0;
    if (g->sets >= GL_SETS + g->moved) { g->off = 1; g->due = 0; } else g->due = (g->m >= GL_FIRST || g->known);
    return 1;
}

/* The sync is x off. Did the clock bring it there, or is it where it would be had the clock stood still? The second twice in
 * a row, or once the wrong way round, and the sync not where it is wanted: the clock is of no use. `lock` goes, and what was left
 * to it is due as without */
static inline void gl_vain(genlock_t *g, const beam_t *b, double x, double now) {
    if (g->based && fabs(g->told) >= GL_TOLD) {
        const double T = b->own;
        double still = x - g->x0 - g->drift, moved = still + g->told;
        still -= T * floor(still / T + 0.5); moved -= T * floor(moved / T + 0.5);
        g->based = 0;
        if (fabs(still) >= fabs(moved) || fabs(x) < GL_CLOSE) g->vain = 0;
        else g->vain += still * g->told > 0.0 && fabs(still) > GL_TOLD / 2 ? GL_VAIN : 1;
        if (g->vain >= GL_VAIN) {
            g->lock = g->vain = 0;
            if (fabs(g->b - g->was) > GL_OTHER * g->T0) g->wrong = g->fresh = g->due = 1;
            else if (fabs(gl_worse(g, b)) > GL_WORSE) g->better = g->due = 1;
        }
    }
    /* (anew also when it turns round: what it then takes back would hide what it made) */
    if (g->based && now - g->since <= GL_TRY * 1e6 && g->told * g->clock >= 0.0) return;
    g->based = 1; g->x0 = x; g->since = now; g->told = g->drift = 0.0;
}

/* What the panel's clock is to be now, ppm faster than its own rate: every 50 ms, whatever the panel does. shows: pictures
 * come. Without pictures, or while it is not sure where they begin, the clock goes on at the camera's last rate: a fade must
 * neither pull at it nor teach it. The panel's 100 Hz, and a camera out of reach, get its own rate. */
static inline double gl_follow(genlock_t *g, const beam_t *b, int shows, double now) {
    double want = 0.0, gone = (now - g->then) * 1e-6;
    g->then = now;
    gone = gone < 0.0 ? 0.0 : gone;
    const double dt = gone > 0.2 ? 0.2 : gone;
    if (g->lock && b->own > 0.0 && !g->off) {
        const int sure = g->set && g->known && g->m >= GL_AGAIN && !g->strays && !g->jumps;
        if (sure) g->per = gl_period(g);
        const double fit = gl_fit(b->own, g->per);
        g->told += g->clock * gone; g->drift += (fit + g->learnt) * gone;
        if (fabs(fit) <= GL_REACH) {
            if (sure && shows && b->steady >= BEAM_STEADY && now - b->at < GL_OLD && now - g->last < GL_OLD) {
                const double x = gl_slack(g, b);
                /* (a rate from before is off by more than the clock: nothing is learnt until this camera's was measured) */
                if (g->m >= GL_FIRST && fabs(x) < GL_CLOSE) g->learnt += GL_LEARN * x * dt;
                if (g->learnt > GL_LEARNT) g->learnt = GL_LEARNT;
                if (g->learnt < -GL_LEARNT) g->learnt = -GL_LEARNT;
                want = GL_PULL * x;
                if (g->m >= GL_FIRST) gl_vain(g, b, x, now);
            }
            want += fit + g->learnt;
        }
    }
    if (!g->lock) want = 0.0;
    want = want > GL_CLOCK ? GL_CLOCK : want < -GL_CLOCK ? -GL_CLOCK : want;
    const double d = want - g->clock;
    return g->clock += d > GL_STEP ? GL_STEP : d < -GL_STEP ? -GL_STEP : d;
}
#endif /* OFDM_GENLOCK_H */

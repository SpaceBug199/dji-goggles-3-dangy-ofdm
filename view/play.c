/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* play.c: see play.h. One thread reads, decodes and hands over; the drawing of a picture is shared by a few (par.h).
 * A picture that is late is left out, so that the video keeps its time whatever the card or the goggles do. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "play.h"
#include "camera_view.h"
#include "cells_list.h"
#include "cells_read.h"
#include "look.h"
#include "ofdm_blocks.h"
#include "one_view.h"
#include "osd_burn.h"
#include "par.h"
#include "screen.h"
#include "settings.h"
#include "upscale.h"
#include "tg_contract.h"
#include "tg_open_ofdm_contract.h"
#include "../src/paths.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define PLAY_W   1920
#define PLAY_H   1080
#define TELL_US  100000u                /* between two lines to the bar */
#define LOST_PAGES 1024                 /* 4 MB of damage are looked through for the next record */

static volatile int g_end;
static void on_sig(int s) { (void)s; g_end = 1; }
static int go_on(void) { return !g_end; }
static uint64_t us_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

/* ---- a recording, read anywhere: its parts as one row of bytes ---- */
typedef struct {
    int      fd[CELLS_PARTS], n;
    uint64_t size[CELLS_PARTS], all;
    uint64_t t0, t1;                    /* us: its first and last picture */
} src_t;

static int part_of(const src_t *s, uint64_t *at) {
    for (int i = 0; i < s->n; i++) { if (*at < s->size[i]) return i; *at -= s->size[i]; }
    return -1;
}
static int head_at(const src_t *s, uint64_t at, cells_rec_t *h) {
    const int i = part_of(s, &at);
    if (i < 0 || pread(s->fd[i], h, sizeof *h, (off_t)at) != (ssize_t)sizeof *h || !cells_head_ok(h) || at + h->size > s->size[i]) return 0;
    cells_head_mend(h);
    return 1;
}
/* The first record from `at` on (dir 1), or the last one before it (dir -1); its place, or UINT64_MAX */
static uint64_t rec_find(const src_t *s, uint64_t at, int dir, cells_rec_t *h) {
    at -= at % CELLS_ALIGN;
    for (int k = 0; k < LOST_PAGES; k++) {
        if (dir < 0) { if (at < CELLS_ALIGN) return UINT64_MAX; at -= CELLS_ALIGN; }
        else if (at >= s->all) return UINT64_MAX;
        if (head_at(s, at, h)) return at;
        if (dir > 0) at += CELLS_ALIGN;
    }
    return UINT64_MAX;
}
static int rec_read(const src_t *s, uint64_t at, uint8_t *rec) {
    cells_rec_t h;
    uint32_t end;
    if (!head_at(s, at, &h)) return -1;
    const int i = part_of(s, &at);
    if (pread(s->fd[i], rec, h.size, (off_t)at) != (ssize_t)h.size) return -1;
    memcpy(&end, rec + h.size - 4, 4);
    if (end != (CELLS_MAGIC ^ h.seq)) return -1;
    memcpy(rec, &h, sizeof h);
#if defined(__linux__)
    posix_fadvise(s->fd[i], (off_t)(at + h.size), 4 << 20, POSIX_FADV_WILLNEED);
    if (at > (8u << 20)) posix_fadvise(s->fd[i], 0, (off_t)(at - (8u << 20)), POSIX_FADV_DONTNEED);
#endif
    return 0;
}
static void src_close(src_t *s) { for (int i = 0; i < s->n; i++) close(s->fd[i]); s->n = 0; }
static int src_open(src_t *s, const char *dir, int number) {
    char p[400];
    cells_rec_t h;
    memset(s, 0, sizeof *s);
    for (int k = 1; k <= CELLS_PARTS; k++) {
        cells_part_name(p, sizeof p, dir, number, k);
        const int fd = open(p, O_RDONLY | O_CLOEXEC);
        struct stat st;
        if (fd < 0) break;
        if (fstat(fd, &st) < 0 || st.st_size < (off_t)CELLS_ALIGN) { close(fd); break; }
        s->fd[s->n] = fd;
        s->size[s->n++] = (uint64_t)st.st_size / CELLS_ALIGN * CELLS_ALIGN;
        s->all += (uint64_t)st.st_size / CELLS_ALIGN * CELLS_ALIGN;
    }
    if (s->n && rec_find(s, 0, 1, &h) != UINT64_MAX) {
        s->t0 = s->t1 = h.t_us;
        if (rec_find(s, s->all, -1, &h) != UINT64_MAX && h.t_us > s->t0) s->t1 = h.t_us;
        return 0;
    }
    src_close(s);
    return -1;
}
/* The picture nearest to `us` after the beginning. Records are nearly as long as each other, so a few steps find it */
static uint64_t src_seek(const src_t *s, uint64_t us, cells_rec_t *h) {
    const uint64_t want = s->t0 + us, span = s->t1 > s->t0 ? s->t1 - s->t0 : 1u;
    uint64_t lo = 0, hi = s->all, best = UINT64_MAX;
    cells_rec_t g;
    if (want >= s->t1) return rec_find(s, s->all, -1, h);
    uint64_t at = (uint64_t)((double)s->all * (double)us / (double)span);
    for (int k = 0; k < 40 && lo < hi; k++) {
        if (at < lo || at >= hi) at = lo + (hi - lo) / 2;
        const uint64_t p = rec_find(s, at, 1, &g);
        if (p == UINT64_MAX || p >= hi) {                      /* nothing between at and hi */
            if (hi - lo <= CELLS_ALIGN || at == lo) break;
            hi = at;
            at = lo + (hi - lo) / 2;
            continue;
        }
        if (g.t_us <= want) {
            best = p; *h = g; lo = p + g.size;
            if (want - g.t_us < 6000u) break;
            const uint64_t step = (uint64_t)((double)s->all * (double)(want - g.t_us) / (double)span);
            at = p + (step > g.size ? step : g.size);
        } else {
            hi = p < hi ? (at < p ? at : p) : hi;
            const uint64_t step = (uint64_t)((double)s->all * (double)(g.t_us - want) / (double)span) + g.size;
            at = p > lo + step ? p - step : lo;
        }
    }
    return best != UINT64_MAX ? best : rec_find(s, 0, 1, h);
}

/* ---- a picture ---- */
typedef struct {
    par_t        par;
    const ofdm_mode_t *m;
    const uint8_t *rec;
    uint8_t     *cells, *y, *uv;        /* as it came, m->w wide */
    void       (*beside)(void *);       /* done beside pic_out(), or NULL */
    void        *beside_arg;
    ofdm_conceal_t cc;
    osd_burn_t  *burn;
    look_t       look;
    int          osd, chars, sign, hide, shape;     /* shape: the setting aspect; a 4:3 camera has black at its sides unless it is 0 */
    int          dw, osd_on;            /* the width of the picture on the panel; o is to be drawn */
    ofdm_osd_t   o;
    char         osd_conf[300];
    screen_buf_t *to;
    uint64_t     us_cells, us_rows;     /* spent on: the cells out of the record, the picture with Hide */
} pic_t;

#define SRC_BAND 24                     /* lines: 36, 48 or 24 on the panel */
#define OUT_BAND 48                     /* the most of them there */
#define HIDE_BANDS 8                    /* a picture's rows in so many parts: the first row of each is hidden without the row above */

static int pic_open(pic_t *p) {
    memset(p, 0, sizeof *p);
    p->cells = malloc(OFDM_MAX_STREAM + 64);
    p->y = malloc((size_t)OFDM_MAX_W * PLAY_H * 3 / 2);
    p->burn = calloc(1, sizeof *p->burn);
    if (!p->cells || !p->y || !p->burn || ofdm_conceal_init(&p->cc) < 0) return -1;
    par_open(&p->par, PAR_MAX);
    ofdm_blocks_init();
    return 0;
}
/* The picture as the settings have it: OSD, its font, Hide, the look */
static void pic_settings(pic_t *p) {
    const char *cfg = getenv("TG_CONFIG_FILE"), *data = getenv("TG_DATA_DIR");
    ofdm_settings_t set;
    ofdm_settings_read(cfg && *cfg ? cfg : TG_PATH_CONFIG "/" OFDM_SETTINGS_FILE, &set);
    p->osd = set.osd; p->chars = set.osd_font; p->sign = set.rec_switch; p->hide = set.conceal;
    p->shape = set.aspect;
    p->cc.whole_rows = set.conceal > 1;
    look_build(&p->look, &set.look_set);
    if (data && *data) snprintf(p->osd_conf, sizeof p->osd_conf, "%s/%s", data, OSD_CONF_FILE);
}
/* The next picture does not follow the last one: nothing of that is to be taken for it */
static void pic_jump(pic_t *p) {
    const int whole = p->cc.whole_rows;
    ofdm_conceal_free(&p->cc);
    if (ofdm_conceal_init(&p->cc) < 0) p->hide = 0;
    p->cc.whole_rows = whole;
}
static void decode_rows(void *a, int band) {
    pic_t *p = a;
    const ofdm_mode_t *m = p->m;
    const cells_rec_t *h = (const cells_rec_t *)(const void *)p->rec;
    const size_t rc = ofdm_mode_row_cells(m), w = (size_t)m->w;
    for (int r = band * m->rows / HIDE_BANDS; r < (band + 1) * m->rows / HIDE_BANDS; r++) {
        const size_t at = (size_t)r * rc, left = at < h->n_cells ? h->n_cells - at : 0u, n = left < rc ? left : rc;
        ofdm_decode_row_nv12_hide(m, p->cells + at, n, r, r, p->y, p->uv, m->w, NULL);
        if (p->hide) ofdm_conceal_row(&p->cc, p->cells + at, n, r, p->y + (size_t)(8 * r) * w, p->uv + (size_t)(4 * r) * w, m->w);
    }
}
/* unpacked: its cells are at p->cells already. 0, or -1: not a picture of ours */
static int pic_decode(pic_t *p, const uint8_t *rec, int unpacked) {
    const cells_rec_t *h = (const cells_rec_t *)(const void *)rec;
    const ofdm_mode_t *m = cells_mode_of(h);
    if (!m) return -1;
    const uint64_t t0 = us_now();
    if (!unpacked) cells_back(h, m, p->cells, p->hide);
    p->m = m; p->rec = rec;
    p->uv = p->y + (size_t)m->w * (size_t)m->h;
    const uint64_t t1 = us_now();
    if (p->hide) ofdm_conceal_begin(&p->cc, m, cells_marks_of(h, CELLS_MARKS_AS_RECORDED), h->t_us);
    par_run(&p->par, decode_rows, p, HIDE_BANDS);
    p->us_cells += t1 - t0; p->us_rows += us_now() - t1;
    return 0;
}
/* A few lines of the picture at a time, all the way to the panel's memory: they stay in the processor's cache */
static void out_band(void *a, int b) {
    static __thread uint8_t buf[PLAY_W * OUT_BAND * 3 / 2] __attribute__((aligned(64)));
    pic_t *p = a;
    if (p->beside && b-- == 0) { p->beside(p->beside_arg); return; }
    const ofdm_mode_t *m = p->m;
    const size_t w = (size_t)m->w, st = (size_t)p->to->stride, dx = (size_t)(PLAY_W - p->dw) / 2;
    const int k = PLAY_H * SRC_BAND / m->h, top = b * k;
    uint8_t *y = p->y + (size_t)(b * SRC_BAND) * w, *uv = p->uv + (size_t)(b * SRC_BAND / 2) * w, *const c = buf + PLAY_W * OUT_BAND;
    if (dx) { memset(buf, 16, PLAY_W * OUT_BAND); memset(c, 128, PLAY_W * OUT_BAND / 2); }
    if (p->look.on) look_rows(&p->look, y, uv, m->w, m->w, SRC_BAND);
    nv12_upscale(y, uv, m->w, m->w, SRC_BAND, buf + dx, c + dx, PLAY_W, p->dw, k);
    if (p->osd_on) osd_burn_rows(p->burn, buf + dx, PLAY_W, &p->o, top, k);
    for (int l = 0; l < k; l++) memcpy(p->to->y + (size_t)(top + l) * st, buf + (size_t)l * PLAY_W, PLAY_W);
    for (int l = 0; l < k / 2; l++) memcpy(p->to->uv + (size_t)(top / 2 + l) * st, c + (size_t)l * PLAY_W, PLAY_W);
}
/* The decoded picture on the whole panel, with the OSD. Once for each decoded one: the look is laid on in place */
static void pic_out(pic_t *p, screen_buf_t *to) {
    const ofdm_mode_t *m = p->m;
    _Static_assert(OFDM_MAX_H == PLAY_H, "all modes have 540, 720 or 1080 lines");
    p->to = to;
    p->dw = p->shape && ofdm_mode_wide(m, 0) == 0 ? PLAY_H * 4 / 3 : PLAY_W;
    nv12_upscale_prepare(m->w, p->dw);
    p->osd_on = 0;
    if (p->osd) {
        cells_osd((const cells_rec_t *)(const void *)p->rec, &p->o);
        p->osd_on = osd_burn_begin(p->burn, p->dw, PLAY_H, &p->o, p->chars, p->sign, p->osd_conf);
    }
    par_run(&p->par, out_band, p, m->h / SRC_BAND + (p->beside != NULL));
}
static void pic_close(pic_t *p) {
    if (!p->par.fn && !p->cells) return;               /* never opened */
    par_close(&p->par);
    ofdm_conceal_free(&p->cc);
    osd_burn_free(p->burn);
    free(p->cells); free(p->y);
}

/* ---- the bar beside us ---- */
typedef struct { pid_t pid; int in, out; char line[256]; size_t n; } bar_t;

static int bar_start(bar_t *b, int number) {
    int to[2], from[2];
    char bin[256], no[16];
    b->pid = -1; b->in = b->out = -1; b->n = 0;
    snprintf(no, sizeof no, "%d", number);
    ofdm_bin(bin, sizeof bin, "recordings");
    if (pipe2(to, O_CLOEXEC) < 0) return -1;
    if (pipe2(from, O_CLOEXEC) < 0) { close(to[0]); close(to[1]); return -1; }
    b->pid = fork();
    if (b->pid == 0) {
        dup2(to[0], 0); dup2(from[1], 1);
        execl(bin, "recordings", "--bar", no, (char *)NULL);
        _exit(127);
    }
    close(to[0]); close(from[1]);
    b->out = to[1]; b->in = from[0];
    if (b->pid < 0) { close(b->in); close(b->out); b->in = b->out = -1; return -1; }
    fcntl(b->in, F_SETFL, O_NONBLOCK); fcntl(b->out, F_SETFL, O_NONBLOCK);
    return 0;
}
static void bar_stop(bar_t *b) {
    if (b->out >= 0) close(b->out);     /* its end: the bar closes by itself */
    if (b->pid > 0) {
        int st, i = 0;
        for (; i < 100 && waitpid(b->pid, &st, WNOHANG) == 0; i++) { if (i == 50) kill(b->pid, SIGTERM); usleep(10000); }
        if (i == 100) { kill(b->pid, SIGKILL); waitpid(b->pid, &st, 0); }
    }
    if (b->in >= 0) close(b->in);
    b->pid = -1; b->in = b->out = -1;
}
/* A line of the bar: 1, none yet: 0, it is gone: -1 */
static int bar_line(bar_t *b, char *out, size_t n) {
    for (;;) {
        char *e = memchr(b->line, '\n', b->n);
        if (e) {
            *e = 0;
            snprintf(out, n, "%s", b->line);
            const size_t used = (size_t)(e - b->line) + 1u;
            memmove(b->line, b->line + used, b->n -= used);
            return 1;
        }
        if (b->n >= sizeof b->line) b->n = 0;
        const ssize_t k = read(b->in, b->line + b->n, sizeof b->line - b->n);
        if (k > 0) { b->n += (size_t)k; continue; }
        return k == 0 || (errno != EAGAIN && errno != EINTR) ? -1 : 0;
    }
}

/* ---- the player ---- */
typedef struct {
    src_t    s;
    pic_t    p;
    bar_t    bar;
    uint8_t *rec;
    struct { uint8_t *rec, *cells; uint64_t at; int ok; } ahead;       /* the record after the one on the panel, read and unpacked */
    uint64_t at, next;                  /* the picture on the panel, and where the one after it begins */
    uint64_t t;                         /* its time in the recording */
    uint64_t base_us, base_t;           /* the clock: at base_us the picture of base_t was due */
    int      speed, paused, ended;
    unsigned shown, left_out;
    uint64_t us_read, us_out;
} play_t;

static void clock_set(play_t *w) { w->base_us = us_now(); w->base_t = w->t; }
static uint64_t due(const play_t *w, uint64_t t) { return t <= w->base_t ? w->base_us : w->base_us + (t - w->base_t) * 100u / (uint64_t)w->speed; }

static void read_ahead(void *a) {
    play_t *w = a;
    const cells_rec_t *h = (const cells_rec_t *)(const void *)w->ahead.rec;
    const ofdm_mode_t *m;
    w->ahead.ok = 0;
    if (rec_read(&w->s, w->ahead.at, w->ahead.rec) < 0 || !(m = cells_mode_of(h))) return;
    cells_back(h, m, w->ahead.cells, w->p.hide);
    w->ahead.ok = 1;
}
/* The record at `at` on the panel. 0, or -1: it cannot be shown */
static int show(play_t *w, uint64_t at) {
    uint64_t t0 = us_now();
    const int ready = w->ahead.ok && w->ahead.at == at;
    w->ahead.ok = 0;
    if (ready) {
        uint8_t *r = w->rec, *c = w->p.cells;
        w->rec = w->ahead.rec; w->p.cells = w->ahead.cells;
        w->ahead.rec = r; w->ahead.cells = c;
    } else if (rec_read(&w->s, at, w->rec) < 0) return -1;
    const cells_rec_t *h = (const cells_rec_t *)(const void *)w->rec;
    w->us_read += us_now() - t0;
    if (pic_decode(&w->p, w->rec, ready) < 0) return -1;
    screen_buf_t *b = NULL;
    for (int i = 0; i < 60 && !(b = screen_get()) && !g_end; i++) usleep(1000);
    if (b) {
        t0 = us_now();
        w->ahead.at = at + h->size;
        w->p.beside = w->ahead.rec && w->ahead.cells && !w->paused ? read_ahead : NULL;
        w->p.beside_arg = w;
        pic_out(&w->p, b);
        w->us_out += us_now() - t0;
        while (!w->paused && !g_end) {                         /* in time: not before its turn */
            const uint64_t d = due(w, h->t_us), n = us_now();
            if (n + 500u >= d) break;
            usleep((useconds_t)(d - n > 4000u ? 4000u : d - n));
        }
        screen_push(b);
        w->shown++;
    }
    w->at = at; w->t = h->t_us; w->next = at + h->size;
    return 0;
}
static void jump(play_t *w, uint64_t us) {
    cells_rec_t h;
    const uint64_t at = src_seek(&w->s, us, &h);
    if (at == UINT64_MAX) return;
    pic_jump(&w->p);
    w->t = h.t_us;
    clock_set(w);
    (void)show(w, at);
    w->ended = 0;
    clock_set(w);
}
static void step(play_t *w, int dir) {
    cells_rec_t h;
    const uint64_t at = rec_find(&w->s, dir > 0 ? w->next : w->at, dir, &h);
    if (at == UINT64_MAX) return;
    if (dir < 0) pic_jump(&w->p);
    (void)show(w, at);
    w->ended = 0;
}
static void tell(play_t *w) {
    char s[120];
    const int n = snprintf(s, sizeof s, "at %llu %llu %d %d %d\n", (unsigned long long)(w->t - w->s.t0) / 1000u, (unsigned long long)(w->s.t1 - w->s.t0) / 1000u,
                           w->paused, w->speed, w->ended);
    if (write(w->bar.out, s, (size_t)n) < 0 && errno != EAGAIN) w->bar.n = 0;
}
/* 0 on, -1 leave */
static int obey(play_t *w, const char *l) {
    long long v = 0;
    const uint64_t at = w->t - w->s.t0;
    if (!strcmp(l, "quit")) return -1;
    if (!strcmp(l, "pause")) {
        if (w->ended) { w->paused = 0; jump(w, 0); return 0; }
        w->paused = !w->paused;
        clock_set(w);
    } else if (sscanf(l, "seek %lld", &v) == 1) jump(w, v < 0 ? 0u : (uint64_t)v * 1000u);
    else if (sscanf(l, "by %lld", &v) == 1) jump(w, v < 0 && (uint64_t)(-v) * 1000u > at ? 0u : at + (uint64_t)(v * 1000));
    else if (sscanf(l, "frame %lld", &v) == 1) { w->paused = 1; step(w, v < 0 ? -1 : 1); }
    else if (sscanf(l, "speed %lld", &v) == 1 && v >= 5 && v <= 800) { w->speed = (int)v; clock_set(w); }
    return 0;
}

/* DJI's camera view was asked for by a double tap (see_through.c): it gets the screen as soon as we are gone */
static int g_camera;
static int camera_asked(const char *run) {
    char p[300];
    snprintf(p, sizeof p, "%s/" CAMVIEW_FILE, run);
    return g_camera = cv_read(p) > 0;
}

static int play(play_t *w, const char *run) {
    uint64_t told = 0;
    char l[256];
    jump(w, 0);
    if (!w->shown) return -1;
    while (!g_end) {
        int k;
        while ((k = bar_line(&w->bar, l, sizeof l)) > 0) { if (obey(w, l) < 0) return 0; told = 0; }
        if (k < 0) return 0;                                   /* the bar is gone: so is the way to leave */
        if (us_now() - told > TELL_US) { told = us_now(); tell(w); if (camera_asked(run)) return 0; }
        if (w->paused || w->ended) {
            struct pollfd pf = { .fd = w->bar.in, .events = POLLIN };
            poll(&pf, 1, 200);
            continue;
        }
        cells_rec_t h, g;
        uint64_t at = rec_find(&w->s, w->next, 1, &h);
        if (at == UINT64_MAX) { w->ended = 1; told = 0; continue; }
        /* late, or faster than the panel: the last one that is due is taken */
        for (uint64_t n; (n = rec_find(&w->s, at + h.size, 1, &g)) != UINT64_MAX && due(w, g.t_us) < us_now() + 3000u; at = n, h = g) w->left_out++;
        if (h.t_us < w->t || h.t_us - w->t > 1000000u) { w->t = h.t_us; clock_set(w); }      /* a hole: not waited for */
        if (show(w, at) < 0) w->next = at + h.size;
        else if (us_now() > due(w, w->t) + 200000u) clock_set(w);      /* the card stood still: on from here */
    }
    return 0;
}

int play_main(int argc, char **argv) {
    const char *dir = CELLS_FOLDER;
    int number = -1, osd = -1, hide = -1;
    for (int i = 0; i < argc; i++) {
        const int more = i + 1 < argc;
        if (!strcmp(argv[i], "--number") && more) number = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--dir") && more) dir = argv[++i];
        else if (!strcmp(argv[i], "--hide") && more) hide = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--no-osd")) osd = 0;
        else { fprintf(stderr, "play: unknown: %s\n", argv[i]); return 2; }
    }
    signal(SIGINT, on_sig); signal(SIGTERM, on_sig); signal(SIGHUP, on_sig); signal(SIGPIPE, SIG_IGN);
    static play_t w;
    int r = -1;
    /* As a viewer: DJI's messages are hidden and the goggles stay awake while it is held (entry.c); the next program does not get it */
    const char *run = getenv("TG_RUN_DIR");
    char path[300];
    if (!run || !*run) run = "/tmp";
    else {
        snprintf(path, sizeof path, "%s/%s", run, TG_OPEN_OFDM_LOG_FILE);
        if (freopen(path, "a", stderr)) setvbuf(stderr, NULL, _IOLBF, 0);
    }
    snprintf(path, sizeof path, "%s/view.lock", run);
    const int lock = open(path, O_CREAT | O_RDWR | O_CLOEXEC, 0666);
    w.speed = 100;
    w.rec = malloc(CELLS_REC_MAX);
    w.ahead.rec = malloc(CELLS_REC_MAX);                       /* without them: slower */
    w.ahead.cells = malloc(OFDM_MAX_STREAM + 64);
    if (lock >= 0 && one_view(lock) < 0) fprintf(stderr, "play: OpenOFDM is running\n");
    else if (!w.rec || pic_open(&w.p) < 0) fprintf(stderr, "play: no memory\n");
    else if (src_open(&w.s, dir, number) < 0) fprintf(stderr, "play: OFDM_%04d.cells cannot be read\n", number);
    else {
        pic_settings(&w.p);
        if (osd >= 0) w.p.osd = osd;
        if (hide >= 0) { w.p.hide = hide; w.p.cc.whole_rows = hide > 1; }
        fprintf(stderr, "play: OFDM_%04d.cells, %.1f s, %.0f MB\n", number, (double)(w.s.t1 - w.s.t0) * 1e-6, (double)w.s.all * 1e-6);
        screen_claims_ok = 1;                                  /* keys before the bar is there are not for DJI's UI */
        if (screen_open(PLAY_W, PLAY_H, go_on) == 0) {
            if (bar_start(&w.bar, number) == 0) { r = play(&w, run); bar_stop(&w.bar); }
        }
        screen_close();
        const double n = w.shown ? w.shown * 1e3 : 1e3;
        fprintf(stderr, "play: %u pictures shown, %u left out; each: read %.1f, cells %.1f, decode %.1f, to the panel %.1f ms\n", w.shown, w.left_out,
                (double)w.us_read / n, (double)w.p.us_cells / n, (double)w.p.us_rows / n, (double)w.us_out / n);
        src_close(&w.s);
    }
    pic_close(&w.p);
    if (lock >= 0) close(lock);
    if (g_end || g_camera) return 0;
    char bin[256], no[16];
    snprintf(no, sizeof no, "%d", number);
    execl(ofdm_bin(bin, sizeof bin, "recordings"), "recordings", r < 0 ? "--unplayable" : "--at", no, (char *)NULL);
    return 1;
}

/* ---- small pictures for the list ---- */
static int whole(int fd, const void *p, size_t n) {
    for (size_t at = 0; at < n;) {
        const ssize_t k = write(fd, (const uint8_t *)p + at, n - at);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return -1;
        at += (size_t)k;
    }
    return 0;
}
static uint32_t rgb(int y, int cb, int cr) {
    const int b = cb - 128, r = cr - 128, v[3] = { y + (1436 * r >> 10), y - ((352 * b + 731 * r) >> 10), y + (1815 * b >> 10) };
    uint32_t c = 0xff;
    for (int i = 0; i < 3; i++) c = c << 8 | (uint32_t)(v[i] < 0 ? 0 : v[i] > 255 ? 255 : v[i]);
    return c;
}
/* The mean of what lies under each small pixel (a few of them: enough at this size) */
static void small(const pic_t *p, uint32_t *px) {
    const int w = p->m->w, h = p->m->h;
    for (int y = 0; y < THUMB_H; y++) for (int x = 0; x < THUMB_W; x++) {
        int s = 0;
        for (int k = 0; k < 9; k++) s += p->y[(size_t)((3 * y + k / 3) * h / (3 * THUMB_H)) * (size_t)w + (size_t)((3 * x + k % 3) * w / (3 * THUMB_W))];
        const uint8_t *c = p->uv + (size_t)(y * (h / 2) / THUMB_H) * (size_t)w + (size_t)(x * (w / 2) / THUMB_W) * 2u;
        px[y * THUMB_W + x] = rgb(s / 9, c[0], c[1]);
    }
}
int thumbs_main(int argc, char **argv) {
    const char *dir = argc > 1 && !strcmp(argv[0], "--dir") ? argv[1] : CELLS_FOLDER;
    static pic_t p;
    static uint32_t px[THUMB_W * THUMB_H];
    static src_t s;
    uint8_t *rec = malloc(CELLS_REC_MAX);
    int number, permille, open_ = -1;
    char l[64];
    if (!rec || pic_open(&p) < 0) return 1;
    pic_settings(&p);
    p.osd = 0;
    setpriority(PRIO_PROCESS, 0, 10);
    while (fgets(l, sizeof l, stdin)) {
        if (sscanf(l, "%d %d", &number, &permille) != 2) continue;
        thumb_t t = { .magic = THUMB_MAGIC, .number = number, .permille = permille, .w = THUMB_W, .h = THUMB_H };
        if (open_ != number) { if (open_ >= 0) src_close(&s); open_ = src_open(&s, dir, number) == 0 ? number : -1; }
        if (open_ >= 0) {
            cells_rec_t h;
            const uint64_t at = src_seek(&s, (s.t1 - s.t0) * (uint64_t)permille / 1000u, &h);
            t.ms = (int32_t)((s.t1 - s.t0) / 1000u);
            pic_jump(&p);
            if (at != UINT64_MAX && rec_read(&s, at, rec) == 0 && pic_decode(&p, rec, 0) == 0) {
                if (p.look.on) look_rows(&p.look, p.y, p.uv, p.m->w, p.m->w, p.m->h);
                small(&p, px);
                t.ok = 1;
            }
        }
        if (whole(1, &t, sizeof t) < 0 || (t.ok && whole(1, px, sizeof px) < 0)) break;
    }
    if (open_ >= 0) src_close(&s);
    pic_close(&p);
    free(rec);
    return 0;
}

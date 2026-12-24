/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "cells_convert.h"
#include "cells_read.h"
#include "cells_scale.h"
#include "mov_write.h"
#include "ofdm_blocks.h"
#include "osd_burn.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define PART     3900000000ull          /* bytes a file: FAT32 ends at 4 GiB */
#define PARTS    20
#define GAP_S    60                     /* a hole longer than this is not filled: the video goes on behind it */
#define LOOK_US  300000u
#define SYNC_US  2000000u
#define PATH_N   360

typedef struct {
    const conv_t *c;
    cells_in_t   in;
    const ofdm_mode_t *m;
    uint8_t     *cells, *y, *uv;        /* the picture as it came: m->w wide */
    uint8_t     *oy, *ouv;              /* as it goes out: ow wide */
    int          ow, whole;             /* whole: there is one */
    par_t        par;
    ofdm_conceal_t cc;
    osd_burn_t  *burn;
    void        *enc;
    int          enc_on;
    /* the file */
    mov_t        mov;
    int          open, parts;           /* parts: made so far, with the open one */
    uint32_t     pictures;              /* in all files */
    uint64_t     done_bytes, synced;
    const char  *file_why;
    conv_now_t   now;
    uint64_t     t0, looked;
} work_t;

static uint64_t us_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

/* ---- the files ---- */
static void path_of(const work_t *w, int part, int tmp, char p[PATH_N]) {
    char no[16] = "";
    if (part > 1) snprintf(no, sizeof no, "_%d", part);
    snprintf(p, PATH_N, "%s/%s%s.%s%s", w->c->dir, w->c->name, no, w->c->enc->codec == MOV_AVC ? "mp4" : "mov", tmp ? ".part" : "");
}
static const char *errno_why(int e) {
    return e == ENOSPC ? "the card is full" : e == EPROTO ? "the encoder changed its format on the way" : e == ENODATA ? "the encoder gave no picture"
         : e == ENOMEM ? "no memory" : e == EEXIST ? "there is a file of that name" : e == EROFS ? "the card is write-protected" : "the card cannot be written";
}
static int file_begin(work_t *w) {
    char p[PATH_N];
    if (w->parts == PARTS) { w->file_why = "the video is too long"; return -1; }
    path_of(w, w->parts + 1, 1, p);
    const mov_t last = w->mov;
    if (mov_begin(&w->mov, p, w->c->enc->codec, w->ow, w->m->h, w->now.rate_1000) < 0) {
        fprintf(stderr, "convert: %s: %s\n", p, strerror(errno));
        w->file_why = errno_why(errno);
        return -1;
    }
    if (w->parts) mov_sets(&w->mov, &last);
    w->open = 1; w->parts++;
    w->synced = us_now();
    return 0;
}
static int file_end(work_t *w) {
    if (!w->open) return 0;
    w->open = 0;
    const uint32_t n = w->mov.n;
    w->done_bytes += w->mov.pos;
    if (mov_end(&w->mov) < 0) { w->file_why = errno_why(errno); return -1; }
    w->pictures += n;
    return 0;
}
static int room(work_t *w, int key) {                          /* begins the next file where this one is long enough */
    if (w->open && key && w->mov.pos > (w->c->part ? w->c->part : PART)) if (file_end(w) < 0) return -1;
    return w->open ? 0 : file_begin(w);
}
static int written(work_t *w, int r) {
    if (r < 0) { w->file_why = errno_why(errno); return -1; }
    const uint64_t t = us_now();
    if (t - w->synced > SYNC_US) {                             /* little by little to the card, and out of the memory */
        w->synced = t;
#if defined(__linux__)
        sync_file_range(w->mov.fd, 0, 0, SYNC_FILE_RANGE_WRITE);
        posix_fadvise(w->mov.fd, 0, 0, POSIX_FADV_DONTNEED);
        if (w->in.f) posix_fadvise(fileno(w->in.f), 0, (off_t)ftell(w->in.f), POSIX_FADV_DONTNEED);
#endif
    }
    return 0;
}
static int from_encoder(void *a, const uint8_t *p, size_t n) {
    work_t *w = a;
    const int avc = w->c->enc->codec == MOV_AVC;
    if (room(w, !avc || mov_avc_key(p, n) == 1) < 0) return -1;
    return written(w, mov_picture(&w->mov, p, n));
}

/* ---- a picture ---- */
#define BAND 16                         /* lines a share of the drawing */
static void decode_row(void *a, int r) {
    work_t *w = a;
    const cells_rec_t *h = (const cells_rec_t *)(const void *)w->in.rec;
    const size_t rc = ofdm_mode_row_cells(w->m), at = (size_t)r * rc, left = at < h->n_cells ? h->n_cells - at : 0u;
    ofdm_decode_row_nv12_hide(w->m, w->cells + at, left < rc ? left : rc, r, r, w->y, w->uv, w->m->w, NULL);
}
static void scale_band(void *a, int b) {
    work_t *w = a;
    const int y0 = b * BAND, y1 = y0 + BAND < w->m->h ? y0 + BAND : w->m->h;
    cells_scale(w->y, w->uv, w->m->w, w->m->w, y0, y1, w->oy, w->ouv, w->ow, w->c->enc->limited);
}
static void picture(work_t *w, const cells_rec_t *h) {
    const ofdm_mode_t *m = w->m;
    const uint64_t t0 = us_now();
    cells_back(h, m, w->cells, w->c->hide);
    par_run(&w->par, decode_row, w, m->rows);
    if (w->c->hide) {                                          /* row after row: each looks at the one above */
        const size_t rc = ofdm_mode_row_cells(m);
        ofdm_conceal_begin(&w->cc, m, cells_marks_of(h, CELLS_MARKS_AS_RECORDED), h->t_us);
        for (int r = 0; r < m->rows; r++) {
            const size_t at = (size_t)r * rc, left = at < h->n_cells ? h->n_cells - at : 0u;
            ofdm_conceal_row(&w->cc, w->cells + at, left < rc ? left : rc, r, w->y + (size_t)(8 * r) * (size_t)m->w, w->uv + (size_t)(4 * r) * (size_t)m->w, m->w);
        }
    }
    const uint64_t t1 = us_now();
    par_run(&w->par, scale_band, w, (m->h + BAND - 1) / BAND);
    if (w->c->osd) {
        ofdm_osd_t o;
        cells_osd(h, &o);
        osd_burn(w->burn, w->oy, w->ow, w->ow, m->h, &o, w->c->osd_font, w->c->osd_sign);
    }
    w->now.us_decode += t1 - t0;
    w->now.us_draw += us_now() - t1;
    w->whole = 1;
}
static int encode(work_t *w, const char **why) {
    const uint64_t t = us_now();
    const char *e = NULL;
    const int r = w->c->enc->picture(w->enc, w->oy, w->ouv, w->ow, &e);
    w->now.us_encode += us_now() - t;
    if (r < 0) *why = w->file_why ? w->file_why : e;
    return r;
}
static int again(work_t *w, const char **why) {                /* the last one stands */
    w->now.repeated++;
    if (w->c->enc->codec == MOV_AVC) return encode(w, why);    /* (next to nothing in the file) */
    if (room(w, 0) < 0 || written(w, mov_again(&w->mov)) < 0) { *why = w->file_why; return -1; }
    return 0;
}

/* 0 go on, 1 stopped, -1 */
static int look(work_t *w, const char **why, int now) {
    if (w->c->stop && *w->c->stop) return 1;
    const uint64_t t = us_now();
    if (!now && t - w->looked < LOOK_US) return 0;
    for (;;) {
        w->looked = us_now();
        w->now.seconds = (double)(w->looked - w->t0) * 1e-6;
        w->now.bytes = cells_in_bytes(&w->in);
        w->now.out_bytes = w->done_bytes + (w->open ? w->mov.pos : 0u);
        const int r = w->c->look ? w->c->look(w->c->user, &w->now, why) : CONV_GO;
        if (r == CONV_GO) return 0;
        if (r == CONV_STOP) return -1;
        for (int i = 0; i < 10; i++) { if (w->c->stop && *w->c->stop) return 1; usleep(LOOK_US / 10); }
    }
}

static int first(work_t *w, const cells_rec_t *h, cells_grid_t *g, const char **why) {
    const ofdm_mode_t *m = w->m;
    g->T = cells_period_us(h, m);
    w->now.rate_1000 = cells_rate_1000(g->T);
    w->ow = cells_scale_w(m->w);
    const size_t n = (size_t)m->w * (size_t)m->h, o = (size_t)w->ow * (size_t)m->h;
    w->cells = malloc(OFDM_MAX_STREAM + 64);
    w->y = malloc(n + n / 2); w->oy = malloc(o + o / 2);
    w->burn = calloc(1, sizeof *w->burn);
    if (!w->cells || !w->y || !w->oy || !w->burn) { *why = "no memory"; return -1; }
    pthread_mutex_init(&w->burn->mu, NULL);
    w->uv = w->y + n; w->ouv = w->oy + o;
    const venc_cfg_t v = { .w = w->ow, .h = m->h, .rate_1000 = w->now.rate_1000, .gop = (int)((w->now.rate_1000 + 500u) / 1000u),
                           .bitrate = w->c->bitrate ? w->c->bitrate : venc_bitrate(w->ow, m->h, w->now.rate_1000), .quality = w->c->quality,
                           .par = &w->par, .out = from_encoder, .user = w };
    w->enc_on = 1;
    if (w->c->enc->open(&w->enc, &v, why) < 0) return -1;
    fprintf(stderr, "convert: %s, %dx%d to %dx%d at %.3f a second, encoder %s\n", m->name, m->w, m->h, w->ow, m->h, w->now.rate_1000 * 1e-3, w->c->enc->name);
    return 0;
}

static int run(work_t *w, const char **why) {
    const cells_rec_t *h;
    cells_grid_t g = { 0 };
    long long next = 0;
    while ((h = cells_next(&w->in))) {
        int r = look(w, why, 0);
        if (r) return r;
        const ofdm_mode_t *is = cells_mode_of(h);
        if (!is || (w->m && is != w->m)) continue;             /* another video mode: not in this video */
        if (!w->m) { w->m = is; if (first(w, h, &g, why) < 0) return -1; }
        const long long at = cells_place(&g, (double)h->t_us);
        if (at - next > (long long)GAP_S * w->now.rate_1000 / 1000) {
            fprintf(stderr, "convert: %.0f s without a picture: left out\n", (double)(at - next) * g.T * 1e-6);
            next = at;
        }
        for (; next < at; next++) {
            if ((r = look(w, why, 0))) return r;
            if (again(w, why) < 0) return -1;
        }
        picture(w, h);
        if (encode(w, why) < 0) return -1;
        next++;
        w->now.pictures++;
    }
    if (w->in.error) { *why = "the recording cannot be read"; return -1; }
    if (!w->now.pictures) { *why = "no picture in the recording"; return -1; }
    if (w->c->enc->finish(w->enc, why) < 0) { if (w->file_why) *why = w->file_why; return -1; }
    if (file_end(w) < 0) { *why = w->file_why; return -1; }
    if (w->pictures != w->now.pictures + w->now.repeated) { *why = "the encoder left pictures out"; return -1; }
    return look(w, why, 1);
}

int cells_convert(const conv_t *c, conv_now_t *now, char *made, size_t made_n, const char **why) {
    work_t *w = calloc(1, sizeof *w);
    *why = "no memory";
    if (made_n) made[0] = 0;
    memset(now, 0, sizeof *now);
    if (!w) return -1;
    w->c = c;
    int r = cells_in_open(&w->in, c->files, c->n_files);
    if (!r && ofdm_conceal_init(&w->cc) < 0) r = -1;
    w->cc.whole_rows = c->hide > 1;
    for (int i = 0; i < c->n_files; i++) { struct stat s; if (stat(c->files[i], &s) == 0) w->now.bytes_all += (uint64_t)s.st_size; }
    par_open(&w->par, c->threads > 0 ? c->threads : PAR_MAX);
    ofdm_blocks_init();
    w->t0 = w->looked = us_now();
    if (!r) { *why = NULL; r = run(w, why); }
    if (w->enc_on) c->enc->close(w->enc);                      /* the hardware first, whatever happened */
    if (w->open) { mov_drop(&w->mov); w->open = 0; }
    char p[PATH_N], q[PATH_N];
    int named = 0;
    for (int i = 1; !r && i <= w->parts; i++) {                /* whole: they get their names, none that is taken */
        path_of(w, i, 1, p); path_of(w, i, 0, q);
        if (access(q, F_OK) == 0 || rename(p, q) < 0) { *why = "the video cannot get its name"; r = -1; break; }
        if (i == 1 && made_n) snprintf(made, made_n, "%s", q);
        named = i;
    }
    if (r) for (int i = 1; i <= w->parts; i++) {
        path_of(w, i, 1, p); unlink(p);
        if (i <= named) { path_of(w, i, 0, q); unlink(q); }
    }
    const int d = open(c->dir, O_RDONLY | O_CLOEXEC);
    if (d >= 0) { fsync(d); close(d); }
    w->now.seconds = (double)(us_now() - w->t0) * 1e-6;
    w->now.out_bytes = w->done_bytes;
    *now = w->now;
    par_close(&w->par);
    ofdm_conceal_free(&w->cc);
    cells_in_close(&w->in);
    free(w->cells); free(w->y); free(w->oy); free(w->burn);
    if (r == 1) *why = "stopped";
    free(w);
    return r;
}

int cells_convert_sweep(const char *dir) {
    int n = 0, k;
    DIR *d = opendir(dir);
    for (struct dirent *e; d && (e = readdir(d));) {
        const size_t l = strlen(e->d_name);
        if (sscanf(e->d_name, "OFDM_%d", &k) != 1 || l < 9 || (strcmp(e->d_name + l - 9, ".mp4.part") && strcmp(e->d_name + l - 9, ".mov.part"))) continue;
        char p[PATH_N];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        n += unlink(p) == 0;
    }
    if (d) closedir(d);
    return n;
}

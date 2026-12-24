/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Reads the lossless recordings (.cells, cells_file.h): the computer's tool (tools/cells.c) and the goggles' own converter
 * (cells_convert.c) alike, so that both show the same pictures at the same times. */
#ifndef OFDM_CELLS_READ_H
#define OFDM_CELLS_READ_H
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cells_file.h"
#include "ofdm_conceal.h"
#include "ofdm_datalink.h"

#define CELLS_REC_MAX (4u << 20)        /* bytes a record at most */

typedef struct {
    char *const *files;                 /* the parts of one recording, in order */
    int       n_files, at;
    FILE     *f;
    uint8_t  *rec;                      /* CELLS_REC_MAX */
    uint64_t  skipped;                  /* bytes that were no record */
    uint64_t  before;                   /* bytes of the parts read to their end: for the progress */
    int       error;                    /* a part did not open, or the card failed */
} cells_in_t;

static inline int cells_in_open(cells_in_t *in, char *const *files, int n) {
    memset(in, 0, sizeof *in);
    in->files = files; in->n_files = n;
    return (in->rec = malloc(CELLS_REC_MAX)) ? 0 : -1;
}
static inline void cells_in_close(cells_in_t *in) {
    if (in->f) fclose(in->f);
    free(in->rec);
    in->f = NULL; in->rec = NULL;
}
static inline uint64_t cells_in_bytes(const cells_in_t *in) {
    const long at = in->f ? ftell(in->f) : 0;
    return in->before + (at > 0 ? (uint64_t)at : 0u);
}

/* A record's first 128 bytes can be believed */
static inline int cells_head_ok(const cells_rec_t *h) {
    const size_t cells = (size_t)h->rows * h->units * 2u * ((size_t)h->luma + h->chroma);
    return h->magic == CELLS_MAGIC && h->version >= 1 && h->version <= CELLS_VERSION && h->kind == CELLS_PICTURE && h->size % CELLS_ALIGN == 0 && h->size &&
           h->size <= CELLS_REC_MAX && h->n_cells <= cells && cells <= OFDM_MAX_STREAM && h->osd_cols <= OFDM_OSD_COLS && h->osd_rows <= OFDM_OSD_ROWS &&
           (size_t)h->osd_at + 2u * h->osd_cols * h->osd_rows <= h->size && (size_t)h->cells_at + (h->n_cells + 1u) / 2u <= h->size && h->doubt_at <= h->size;
}
/* Test builds of 540p90 wrote period_ns where marks, engine and grade_n are now */
static inline void cells_head_mend(cells_rec_t *h) {
    uint32_t p;
    memcpy(&p, &h->marks, 4);
    if (h->version == 1 && p >= 1000000u && p <= 100000000u && !h->image[0]) {
        h->period_ns = p; h->marks = 0; h->engine = 0; h->grade_n = 0;
    }
}

/* The next whole record or NULL; what is damaged is stepped over, a page at a time */
static inline const cells_rec_t *cells_next(cells_in_t *in) {
    cells_rec_t *h = (cells_rec_t *)(void *)in->rec;
    for (;;) {
        if (!in->f) {
            if (in->at == in->n_files) return NULL;
            if (!(in->f = fopen(in->files[in->at++], "rb"))) { perror(in->files[in->at - 1]); in->error = 1; return NULL; }
        }
        if (fread(in->rec, 1, CELLS_ALIGN, in->f) != CELLS_ALIGN) {
            if (ferror(in->f)) in->error = 1;
            in->before = cells_in_bytes(in);
            fclose(in->f); in->f = NULL;
            continue;
        }
        if (!cells_head_ok(h)) {
            in->skipped += CELLS_ALIGN;
            continue;
        }
        const long back = ftell(in->f);
        const size_t more = h->size - CELLS_ALIGN;
        uint32_t end;
        if (fread(in->rec + CELLS_ALIGN, 1, more, in->f) == more && (memcpy(&end, in->rec + h->size - 4, 4), end == (CELLS_MAGIC ^ h->seq))) {
            cells_head_mend(h);
            return h;
        }
        in->skipped += CELLS_ALIGN;      /* torn: look on behind its first page */
        if (fseek(in->f, back, SEEK_SET)) { fclose(in->f); in->f = NULL; }
    }
}

static inline int cells_same_mode(const ofdm_mode_t *m, const cells_rec_t *h) {
    return m->w == h->w && m->h == h->h && m->rows == h->rows && m->units == h->units && m->unit.luma == h->luma && m->unit.chroma == h->chroma
        && m->frame == h->frame && m->long_every == h->long_every && (int)m->band == h->band;
}
static inline const ofdm_mode_t *cells_mode_of(const cells_rec_t *h) {
    for (int i = 0; i < OFDM_NUM_MODES; i++) if (cells_same_mode(OFDM_MODES[i], h)) return OFDM_MODES[i];
    return NULL;
}
/* us a picture: the record's own figure (since 0.2.3), else its mode's, as before */
static inline double cells_period_us(const cells_rec_t *h, const ofdm_mode_t *m) {
    if (h->period_ns >= 1000000u && h->period_ns <= 100000000u) return h->period_ns * 1e-3;
    return ofdm_mode_cycle(m) * 1056.0 / ofdm_band_msps(m->band) / m->long_every;
}
/* The video's rate, thousandths of a picture a second: 60000 where the camera's is 60.0008 */
static inline uint32_t cells_rate_1000(double period_us) {
    const double fps = 1e6 / period_us;
    return fabs(fps - round(fps)) < 0.1 ? (uint32_t)round(fps) * 1000u : (uint32_t)round(fps * 1000);
}

/* Where a picture belongs on the camera's grid; the times it was complete at jitter by a few ms and drift */
typedef struct { int have; double t0, T; long long n; } cells_grid_t;
static inline long long cells_place(cells_grid_t *g, double t) {
    if (!g->have) { g->have = 1; g->t0 = t; g->n = 0; return 0; }
    const double x = (t - g->t0) / g->T;
    long long n = llround(x);
    if (n <= g->n) n = g->n + 1;
    const double e = (x - (double)n) * g->T;
    if (fabs(e) < g->T) g->t0 += 0.02 * e; else g->t0 = t - (double)n * g->T;
    return g->n = n;
}

/* A record's cells as the decoder had them, at c (OFDM_MAX_STREAM + 64) */
static inline void cells_back(const cells_rec_t *h, const ofdm_mode_t *m, uint8_t *c, int doubts) {
    const uint8_t *p = (const uint8_t *)h;
    memset(c, 0, ofdm_mode_stream(m) + 64u);
    cells_unpack(c, p + h->cells_at, h->n_cells);
    if (doubts && h->version >= 2 && h->grade_n && (size_t)h->grade_at + 4u * h->grade_n <= h->size)
        cells_grades_back(c, (const uint32_t *)(const void *)(p + h->grade_at), h->grade_n, h->n_cells);
    if (!doubts || !h->doubt_at) return;
    const size_t rc = ofdm_mode_row_cells(m);
    const uint8_t *d = p + h->doubt_at;
    for (int r = 0; r < m->rows; r++) {
        if (!(h->doubt_rows[r / 8] >> (r & 7) & 1)) continue;
        if (d + cells_bits(rc) > p + h->size) break;
        cells_doubts_back(c + (size_t)r * rc, d, rc);
        d += cells_bits(rc);
    }
}

enum { CELLS_MARKS_AS_RECORDED = -1 };
/* OFDM_CONCEAL_* to hide a record's picture by */
static inline int cells_marks_of(const cells_rec_t *h, int want) {
    const int cells = h->version >= 2 && h->grade_n && h->marks == 1 + OFDM_CONCEAL_CELLS;
    if (want == OFDM_CONCEAL_SIGNS || !cells) return OFDM_CONCEAL_SIGNS;
    return want == OFDM_CONCEAL_SYMBOLS ? OFDM_CONCEAL_SYMBOLS : OFDM_CONCEAL_CELLS;
}

/* The OSD that was on the screen */
static inline void cells_osd(const cells_rec_t *h, ofdm_osd_t *o) {
    memset(o, 0, sizeof *o);
    o->cols = h->osd_cols; o->rows = h->osd_rows;
    for (int r = 0; r < h->osd_rows; r++)
        memcpy(o->cell[r], (const uint8_t *)h + h->osd_at + 2u * (size_t)r * h->osd_cols, 2u * h->osd_cols);
}
#endif /* OFDM_CELLS_READ_H */

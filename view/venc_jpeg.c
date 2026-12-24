/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "venc.h"
#include "jpeg_sw.h"
#include "mov_write.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    venc_cfg_t c;
    jpeg_sw_t  j;
    uint8_t   *mem, *out;
    size_t     row_max, *len;
    const uint8_t *y, *uv;
    int        stride;
} jpeg_t;

static void shut(void *e) {
    jpeg_t *t = e;
    if (!t) return;
    free(t->mem); free(t->out); free(t->len);
    free(t);
}
static int begin(void **e, const venc_cfg_t *c, const char **why) {
    jpeg_t *t = calloc(1, sizeof *t);
    *e = t;
    if (!t) { *why = "no memory"; return -1; }
    t->c = *c;
    if (jpeg_sw_init(&t->j, c->w, c->h, c->quality ? c->quality : 85) < 0) { *why = "a picture size that JPEG cannot have here"; return -1; }
    t->row_max = jpeg_sw_row_max(&t->j);
    t->mem = malloc(t->row_max * (size_t)t->j.rows);           /* only what is written to takes memory */
    t->out = malloc(t->row_max * (size_t)t->j.rows + JPEG_HEAD_MAX);
    t->len = calloc((size_t)t->j.rows, sizeof *t->len);
    if (!t->mem || !t->out || !t->len) { *why = "no memory"; return -1; }
    return 0;
}
static void row(void *a, int r) {
    jpeg_t *t = a;
    t->len[r] = jpeg_sw_row(&t->j, t->y, t->uv, t->stride, r, t->mem + (size_t)r * t->row_max);
}
static int picture(void *e, const uint8_t *y, const uint8_t *uv, int stride, const char **why) {
    jpeg_t *t = e;
    t->y = y; t->uv = uv; t->stride = stride;
    if (t->c.par) par_run(t->c.par, row, t, t->j.rows);
    else for (int r = 0; r < t->j.rows; r++) row(t, r);
    size_t n = jpeg_sw_head(&t->j, t->out);
    for (int r = 0; r < t->j.rows; r++) { memcpy(t->out + n, t->mem + (size_t)r * t->row_max, t->len[r]); n += t->len[r]; }
    if (t->c.out(t->c.user, t->out, n) < 0) { *why = "the file"; return -1; }
    return 0;
}
static int finish(void *e, const char **why) { (void)e; (void)why; return 0; }

const venc_ops_t venc_jpeg = { "jpeg", MOV_JPEG, 0, begin, picture, finish, shut };

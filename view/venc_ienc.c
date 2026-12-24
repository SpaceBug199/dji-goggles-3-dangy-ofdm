/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* The goggles' JPEG encoder as avi_rec.c drives it on the N3 (measured there 2026-12-23, docs/N3-DEBUG-ACCESS.md), with a
 * picture buffer of its own instead of the screen's. The picture's struct is screen.c's, which both goggles have in use;
 * the encoder's own two were only ever seen working on the N3: on the Goggles 3 the probe has to tell first. */
#include "venc.h"
#include "venc_hal.h"
#include "mov_write.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define U32(p, o) (*(uint32_t *)(void *)((uint8_t *)(p) + (o)))
#define PTR(p, o) (*(void **)(void *)((uint8_t *)(p) + (o)))
enum { FRAME = 0x330, FRM_MEM = 0x20, FRM_FMT = 0x28, FRM_W = 0x38, FRM_H = 0x3c, FRM_STRIDE = 0x40, FRM_LUMA_H = 0x4c, FRM_LUMA_SIZE = 0x50,
       FRM_UV_STRIDE = 0x5c, FRM_UV_OFF = 0x60, FRM_UV_H = 0x68, FRM_UV_SIZE = 0x6c, FRM_PLANES = 0xb0, FMT_NV12 = 2 };      /* screen.c */
enum { STREAM = 0x1c8, ST_MEM = 0x20, ST_SIZE = 0x38, ST_LEN = 0x40, ST_VALID = 0x1b8 };                                     /* avi_rec.c */
#define OUT        (2u << 20)
#define ION_CACHED 0x10u

typedef struct {
    venc_cfg_t c;
    const venc_hal_t *H;
    int (*encfrm)(void *, void *);
    void *ion, *dev, *in_mem, *out_mem;
    uint8_t *in, *out;
    uint32_t stride;
    int started;
    uint64_t frame[FRAME / 8], stream[STREAM / 8 + 1];
} ienc_t;

static void shut(void *e) {
    ienc_t *t = e;
    if (!t) return;
    if (t->started) t->H->stop(t->dev, NULL);
    if (t->dev) t->H->close(t->dev);
    if (t->in_mem) t->H->mem_free(t->in_mem);
    if (t->out_mem) t->H->mem_free(t->out_mem);
    if (t->ion) { uint32_t zero = 0; t->H->stop(t->ion, &zero); t->H->close(t->ion); }
    free(t);
}

static int begin(void **e, const venc_cfg_t *c, const char **why) {
    static uint32_t zero;
    ienc_t *t = calloc(1, sizeof *t);
    *e = t;
#define FAIL(s) do { *why = s; return -1; } while (0)
    if (!t) FAIL("no memory");
    t->c = *c;
    if (!(t->H = venc_hal(1, why))) return -1;
    if (!t->H->ienc || !t->H->mem_sync_ext) FAIL("no JPEG encoder in the HAL");
    if (!(*(void **)&t->encfrm = dlsym(t->H->vcodec, "duss_hal_ienc_encfrm"))) FAIL("no duss_hal_ienc_encfrm");
    int r = t->H->open("/dev/ion0", &zero, &t->ion);
    if (r || !t->ion || t->H->start(t->ion, &zero)) FAIL("the memory device does not open");
    t->stride = (uint32_t)(c->w + 255) & ~255u;
    const uint32_t size = (t->stride * (uint32_t)c->h * 3u / 2u + 4095u) & ~4095u;
    void *va = NULL;
    if (t->H->mem_alloc(t->ion, &t->in_mem, size, 0x80, 0, 0) || t->H->mem_map(t->in_mem, &va) || !va) FAIL("no buffer for the picture");
    t->in = va; va = NULL;
    if (t->H->mem_alloc(t->ion, &t->out_mem, OUT, 0x80, 0, ION_CACHED) || t->H->mem_map(t->out_mem, &va) || !va) FAIL("no buffer for the JPEG");
    t->out = va;
    uint64_t *f = t->frame;
    PTR(f, FRM_MEM) = t->in_mem; U32(f, FRM_FMT) = FMT_NV12;
    U32(f, FRM_W) = (uint32_t)c->w; U32(f, FRM_H) = (uint32_t)c->h;
    U32(f, FRM_STRIDE) = U32(f, FRM_UV_STRIDE) = t->stride;
    U32(f, FRM_LUMA_H) = (uint32_t)c->h; U32(f, FRM_LUMA_SIZE) = U32(f, FRM_UV_OFF) = t->stride * (uint32_t)c->h;
    U32(f, FRM_UV_H) = (uint32_t)c->h / 2; U32(f, FRM_UV_SIZE) = t->stride * (uint32_t)c->h / 2; U32(f, FRM_PLANES) = 2;
    if (t->H->open("/dev/ienc", &zero, &t->dev) || !t->dev) FAIL("the JPEG encoder does not open");
    struct { uint32_t w, h, stride, slice, format, rc, bitrate, fps, mode, rsv; } cfg =
        { (uint32_t)c->w, (uint32_t)c->h, t->stride, (uint32_t)c->h, FMT_NV12, 1, c->bitrate, (c->rate_1000 + 500u) / 1000u, 1, 0 };
    r = t->H->start(t->dev, &cfg);
    if (r) { fprintf(stderr, "venc: JPEG encoder start: %d\n", r); FAIL("the JPEG encoder does not start"); }
    t->started = 1;
    return 0;
}

static int picture(void *e, const uint8_t *y, const uint8_t *uv, int stride, const char **why) {
    ienc_t *t = e;
    for (int l = 0; l < t->c.h; l++) memcpy(t->in + (size_t)l * t->stride, y + (size_t)l * (size_t)stride, (size_t)t->c.w);
    for (int l = 0; l < t->c.h / 2; l++) memcpy(t->in + (size_t)(t->c.h + l) * t->stride, uv + (size_t)l * (size_t)stride, (size_t)t->c.w);
    if (t->H->mem_sync(t->in_mem, 1)) FAIL("the picture's memory");      /* as pcdisplay does before the display reads */
    memset(t->stream, 0, sizeof t->stream);
    PTR(t->stream, ST_MEM) = t->out_mem; U32(t->stream, ST_SIZE) = OUT; U32(t->stream, ST_VALID) = 1;
    struct { void *in, *out; uint32_t quality, rsv; } args = { t->frame, t->stream, 0, 0 };
    const int r = t->encfrm(t->dev, &args);
    const uint32_t len = U32(t->stream, ST_LEN);
    if (r || len < 100 || len > OUT) { fprintf(stderr, "venc: JPEG encoder: %d, %u bytes\n", r, len); FAIL("the JPEG encoder failed"); }
    if (t->H->mem_sync_ext(t->out_mem, 1, 0, (len + 63u) & ~63u)) FAIL("the JPEG's memory");
    if (t->out[0] != 0xff || t->out[1] != 0xd8 || t->out[len - 2] != 0xff || t->out[len - 1] != 0xd9) FAIL("the JPEG encoder gave no JPEG");
    if (t->c.out(t->c.user, t->out, len) < 0) FAIL("the file");
    return 0;
#undef FAIL
}
static int finish(void *e, const char **why) { (void)e; (void)why; return 0; }

const venc_ops_t venc_ienc = { "ienc", MOV_JPEG, 0, begin, picture, finish, shut };

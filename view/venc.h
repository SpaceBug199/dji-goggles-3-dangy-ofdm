/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* venc.h: the one interface to a video encoder, for the converter (cells_convert.c) and the probe (tools/goggles/).
 *
 *   venc_omx    H.264, the goggles' hardware through DJI's OpenMAX IL core. NOT YET RUN on any goggles
 *   venc_ienc   JPEG, the goggles' hardware as the N3's AVI recorder uses it (avi_rec.c). Not tried on the Goggles 3
 *   venc_jpeg   JPEG on the processor (jpeg_sw.c): needs nothing of the goggles
 *
 * Pictures go in and come out in the same order; an encoder may keep some back until finish(). */
#ifndef OFDM_VENC_H
#define OFDM_VENC_H
#include <stddef.h>
#include <stdint.h>
#include "par.h"

/* An encoded picture (or the SPS and PPS alone). Returns < 0 to stop */
typedef int (*venc_out_t)(void *user, const uint8_t *p, size_t n);

typedef struct {
    int         w, h;                   /* even */
    uint32_t    rate_1000;              /* thousandths of a picture a second */
    uint32_t    bitrate;                /* a second; the hardware's */
    int         gop;                    /* pictures from one that stands alone to the next */
    int         quality;                /* 1..100, venc_jpeg's */
    par_t      *par;                    /* threads to share, NULL: none */
    venc_out_t  out;
    void       *user;
} venc_cfg_t;

typedef struct venc_ops {
    const char *name;                   /* for the log and dev.conf */
    int  codec;                         /* MOV_AVC, MOV_JPEG (mov_write.h) */
    int  limited;                       /* 1: wants BT.709 in the limited range, 0: the camera's own full range BT.601 */
    /* All return 0, or -1 with *why, a text that stays. After any failure only close() may be called; it always gives the
     * hardware back, also after a failed open() */
    int  (*open)(void **e, const venc_cfg_t *c, const char **why);
    int  (*picture)(void *e, const uint8_t *y, const uint8_t *uv, int stride, const char **why);
    int  (*finish)(void *e, const char **why);
    void (*close)(void *e);
} venc_ops_t;

extern const venc_ops_t venc_omx, venc_ienc, venc_jpeg;

static inline uint32_t venc_bitrate(int w, int h, uint32_t rate_1000) {       /* 0.3 bits a pixel: 16.6 Mbit/s for 720p60 */
    const double b = 0.3 * w * h * rate_1000 / 1000.0;
    return b < 6e6 ? 6000000u : b > 40e6 ? 40000000u : (uint32_t)b;
}
#endif

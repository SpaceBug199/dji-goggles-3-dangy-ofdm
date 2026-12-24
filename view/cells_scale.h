/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* cells_scale.h: a received picture (960, 720 or 1440 wide with wide pixels) to square ones, 4/3 as wide, for a video file:
 * a cubic of four taps, lines as they are. The camera's colours are full range BT.601 (tools/cells2video.py takes them for
 * that too). For H.264 they become BT.709 in the limited range, which is what a player assumes of a video this size
 * that says nothing; the OSD goes on afterwards, so its white is the video's white. */
#ifndef OFDM_CELLS_SCALE_H
#define OFDM_CELLS_SCALE_H
#include <stdint.h>
#include <string.h>

#define CELLS_SCALE_W 1920              /* the widest there is */

static inline int cells_scale_w(int w) { return w / 3 * 4; }
static inline uint8_t cs_clamp(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

/* A line of w (a multiple of 3) to w / 3 * 4. in has two more pixels on either side */
static inline void cells_scale_y(const uint8_t *restrict in, int w, uint8_t *restrict out) {
    const int n = w / 3;
    for (int i = 0; i < n; i++) {
        const uint8_t *s = in + 3 * i;
        const int a = s[-2], b = s[-1], c = s[0], d = s[1], e = s[2], f = s[3], g = s[4];
        out[4 * i] = cs_clamp((-1 * a + 12 * b + 123 * c - 6 * d + 64) >> 7);
        out[4 * i + 1] = cs_clamp((-6 * b + 50 * c + 93 * d - 9 * e + 64) >> 7);
        out[4 * i + 2] = cs_clamp((-9 * c + 93 * d + 50 * e - 6 * f + 64) >> 7);
        out[4 * i + 3] = cs_clamp((-6 * d + 123 * e + 12 * f - 1 * g + 64) >> 7);
    }
}
/* the same for w / 2 pairs of Cb, Cr (w / 2 a multiple of 3), with two more pairs on either side */
static inline void cells_scale_uv(const uint8_t *restrict in, int w, uint8_t *restrict out) {
    const int n = w / 6;
    for (int i = 0; i < n; i++) for (int k = 0; k < 2; k++) {
        const uint8_t *s = in + 6 * i + k;
        const int a = s[-4], b = s[-2], c = s[0], d = s[2], e = s[4], f = s[6], g = s[8];
        out[8 * i + k] = cs_clamp((-1 * a + 12 * b + 123 * c - 6 * d + 64) >> 7);
        out[8 * i + 2 + k] = cs_clamp((-6 * b + 50 * c + 93 * d - 9 * e + 64) >> 7);
        out[8 * i + 4 + k] = cs_clamp((-9 * c + 93 * d + 50 * e - 6 * f + 64) >> 7);
        out[8 * i + 6 + k] = cs_clamp((-6 * d + 123 * e + 12 * f - 1 * g + 64) >> 7);
    }
}

/* Full range BT.601 to limited BT.709, in 1/128: luma takes its pair's colour with it */
static inline void cells_709_y(uint8_t *restrict y, const uint8_t *restrict uv, int w) {
    for (int x = 0; x < w / 2; x++) {
        const unsigned c = 9280u - 13u * uv[2 * x] - 23u * uv[2 * x + 1];      /* (never below 0: 20 too much, taken off again) */
        const unsigned a = (110u * y[2 * x] + c) >> 7, b = (110u * y[2 * x + 1] + c) >> 7;
        y[2 * x] = (uint8_t)(a < 21u ? 1u : a > 274u ? 254u : a - 20u);
        y[2 * x + 1] = (uint8_t)(b < 21u ? 1u : b > 274u ? 254u : b - 20u);
    }
}
static inline void cells_709_uv(uint8_t *uv, int w) {
    for (int x = 0; x < w / 2; x++) {
        const unsigned b = uv[2 * x], r = uv[2 * x + 1];
        uv[2 * x] = (uint8_t)((115u * b + 13u * r + 64u) >> 7);
        uv[2 * x + 1] = (uint8_t)((8u * b + 115u * r + 704u) >> 7);
    }
}

/* Lines y0..y1 (even) of the picture w x h at y, uv (stride) into the one at dy, duv (dstride). Any thread */
static inline void cells_scale(const uint8_t *y, const uint8_t *uv, int stride, int w, int y0, int y1, uint8_t *dy, uint8_t *duv, int dstride, int to709) {
    uint8_t in[OFDM_MAX_W + 16], c[CELLS_SCALE_W];
    const int dw = cells_scale_w(w);
    for (int l = y0; l < y1; l += 2) {
        const uint8_t *s = uv + (size_t)(l / 2) * (size_t)stride;
        memcpy(in + 4, s, (size_t)w);
        for (int k = 0; k < 4; k++) { in[k] = s[k & 1]; in[4 + w + k] = s[w - 2 + (k & 1)]; }
        cells_scale_uv(in + 4, w, c);
        for (int i = 0; i < 2; i++) {
            const uint8_t *t = y + (size_t)(l + i) * (size_t)stride;
            uint8_t *d = dy + (size_t)(l + i) * (size_t)dstride;
            memcpy(in + 4, t, (size_t)w);
            memset(in, t[0], 4); memset(in + 4 + w, t[w - 1], 4);
            cells_scale_y(in + 4, w, d);
            if (to709) cells_709_y(d, c, dw);
        }
        if (to709) cells_709_uv(c, dw);
        memcpy(duv + (size_t)(l / 2) * (size_t)dstride, c, (size_t)dw);
    }
}
#endif

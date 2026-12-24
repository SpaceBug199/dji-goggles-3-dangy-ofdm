/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* The picture's look: brightness, contrast, saturation, gamma and warmth, as presets or the pilot's own (Custom).
 *
 * Applied to a row of the decoded picture (8 lines of luma, 4 of Cb, Cr) while it is in the cache: after broken blocks
 * were replaced, whose memory of the picture before so stays as received, and before the stretch and the OSD, which so is
 * never tinted. Luma goes through one table of 256 (gamma, then contrast around 128, then brightness), colour is linear.
 * Natural changes nothing and is not run at all: `on` is 0, the rows go the way they went before. On the Goggles N3 Natural is a
 * look of its own (LOOK_N3), as the picture as received has strong colours and black shadows there; as received is Custom with
 * every value neutral.
 *
 * The preset is the menu's setting `look`; Custom's five values are in data/open_ofdm/picture.conf (LOOK_FILE), written by
 * the Picture page and the bar over the live picture (picture.c). Pure C: the viewer, the page, tools/cells.c and the tests. */
#ifndef OFDM_LOOK_H
#define OFDM_LOOK_H

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__ARM_NEON) && defined(__aarch64__)
#include <arm_neon.h>
#endif
#include "dev_conf.h"
#ifndef LOOK_N3                     /* 1: Natural is the Goggles N3's. tools/cells.c says 0, test/look_test.c is built with both */
#include "../gen/tg_open_ofdm_contract.h"      /* TG_TUNE_LAYOUT */
#define LOOK_N3 (TG_TUNE_LAYOUT == 2)
#endif

#define LOOK_FILE "picture.conf"

enum { LOOK_BRIGHTNESS, LOOK_CONTRAST, LOOK_SATURATION, LOOK_GAMMA, LOOK_WARMTH, LOOK_VALUES };
typedef struct { int v[LOOK_VALUES]; } look_set_t;

/* gamma: ÷100, below 100 lifts the shadows; warmth: Cb -2 and Cr +2 a step; brightness: levels of luma */
typedef struct { const char *key, *label; int min, max, step, neutral; const char *unit; } look_field_t;
static const look_field_t LOOK_FIELD[LOOK_VALUES] = {
    { "brightness", "Brightness", -40, 40, 2, 0, "" },
    { "contrast", "Contrast", 50, 150, 5, 100, "%" },
    { "saturation", "Saturation", 0, 200, 10, 100, "%" },
    { "gamma", "Gamma", 60, 160, 5, 100, "" },
    { "warmth", "Warmth", -10, 10, 1, 0, "" },
};

/* mod.json's options of `look`, in its order */
enum { LOOK_NATURAL, LOOK_VIVID, LOOK_NIGHT, LOOK_SUN, LOOK_CUSTOM, LOOK_PRESETS };
static const char *const LOOK_NAME[LOOK_PRESETS + 1] = { "Natural", "Vivid", "Night", "Sun", "Custom", NULL };
static const look_set_t LOOK_PRESET[LOOK_CUSTOM] = {
#if LOOK_N3
    { { 8, 100, 80, 85, 0 } },      /* picked by eye from recordings of two quads */
#else
    { { 0, 100, 100, 100, 0 } },
#endif
    { { 0, 110, 135, 100, 0 } }, { { 6, 95, 90, 75, 0 } }, { { 0, 105, 110, 110, 0 } },
};

static inline int look_clamp(int field, int v) {
    const look_field_t *f = &LOOK_FIELD[field];
    return v < f->min ? f->min : v > f->max ? f->max : v;
}

/* Custom's values out of LOOK_FILE's text: what is missing or no number is neutral, what is out of range its end */
static inline void look_parse(const char *text, look_set_t *s) {
    char v[24], *end;
    for (int i = 0; i < LOOK_VALUES; i++) {
        s->v[i] = LOOK_FIELD[i].neutral;
        if (!text || !ofdm_conf_value(text, LOOK_FIELD[i].key, v, sizeof v)) continue;
        const long n = strtol(v, &end, 10);
        if (end != v) s->v[i] = look_clamp(i, n < -1000 ? -1000 : n > 1000 ? 1000 : (int)n);
    }
}
static inline int look_format(const look_set_t *s, char *out, size_t n) {
    size_t at = 0;
    for (int i = 0; i < LOOK_VALUES; i++) {
        const int k = snprintf(out + at, n - at, "%s=%d\n", LOOK_FIELD[i].key, s->v[i]);
        if (k < 0 || (size_t)k >= n - at) return -1;
        at += (size_t)k;
    }
    return (int)at;
}

/* All five in one word, to hand from thread to thread; never 0 */
static inline uint64_t look_pack(const look_set_t *s) {
    uint64_t w = 1;
    for (int i = 0; i < LOOK_VALUES; i++) w = w << 9 | (uint64_t)(look_clamp(i, s->v[i]) - LOOK_FIELD[i].min);
    return w;
}
static inline look_set_t look_unpack(uint64_t w) {
    look_set_t s;
    for (int i = LOOK_VALUES - 1; i >= 0; i--, w >>= 9) s.v[i] = look_clamp(i, (int)(w & 511u) + LOOK_FIELD[i].min);
    return s;
}

typedef struct {
    int     on;                 /* 0: nothing to do, look_rows() is not to be called */
    int     luma, colour;       /* which of the two it changes */
    uint8_t y[256];
    int16_t gain;               /* of the colour, 128: 1 */
    int16_t off[2];             /* Cb, Cr */
} look_t;

static inline void look_build(look_t *l, const look_set_t *set) {
    int v[LOOK_VALUES];
    for (int i = 0; i < LOOK_VALUES; i++) v[i] = look_clamp(i, set->v[i]);
    l->luma = 0;
    for (int i = 0; i < 256; i++) {
        const float g = v[LOOK_GAMMA] == 100 || !i ? (float)i : 255.0f * powf((float)i / 255.0f, (float)v[LOOK_GAMMA] * 0.01f);
        const float o = (g - 128.0f) * (float)v[LOOK_CONTRAST] * 0.01f + 128.0f + (float)v[LOOK_BRIGHTNESS];
        const int k = (int)floorf(o + 0.5f);
        l->y[i] = (uint8_t)(k < 0 ? 0 : k > 255 ? 255 : k);
        if (l->y[i] != i) l->luma = 1;
    }
    l->gain = (int16_t)((v[LOOK_SATURATION] * 128 + 50) / 100);
    l->off[0] = (int16_t)(-2 * v[LOOK_WARMTH]);
    l->off[1] = (int16_t)(2 * v[LOOK_WARMTH]);
    l->colour = l->gain != 128 || v[LOOK_WARMTH] != 0;
    l->on = l->luma || l->colour;
}

/* n bytes of one line; the plain ones, which the fast ones below must equal (test/look_test.c) */
static inline void look_luma_c(const look_t *l, uint8_t *y, int n) {
    for (int i = 0; i < n; i++) y[i] = l->y[y[i]];
}
static inline void look_colour_c(const look_t *l, uint8_t *uv, int n) {
    for (int i = 0; i < n; i++) {
        const int k = (((uv[i] - 128) * l->gain + 64) >> 7) + 128 + l->off[i & 1];
        uv[i] = (uint8_t)(k < 0 ? 0 : k > 255 ? 255 : k);
    }
}

#if defined(__ARM_NEON) && defined(__aarch64__)
static inline void look_luma(const look_t *l, uint8_t *y, int n) {
    const uint8x16x4_t t0 = vld1q_u8_x4(l->y), t1 = vld1q_u8_x4(l->y + 64), t2 = vld1q_u8_x4(l->y + 128), t3 = vld1q_u8_x4(l->y + 192);
    const uint8x16_t k = vdupq_n_u8(64);
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        uint8x16_t x = vld1q_u8(y + i), o = vqtbl4q_u8(t0, x);      /* (an index past the 64 gives 0, or leaves o as it is) */
        x = vsubq_u8(x, k); o = vqtbx4q_u8(o, t1, x);
        x = vsubq_u8(x, k); o = vqtbx4q_u8(o, t2, x);
        x = vsubq_u8(x, k); o = vqtbx4q_u8(o, t3, x);
        vst1q_u8(y + i, o);
    }
    look_luma_c(l, y + i, n - i);
}
static inline void look_colour(const look_t *l, uint8_t *uv, int n) {
    const int16x8_t c = vdupq_n_s16(128);
    const int16_t o2[8] = { l->off[0], l->off[1], l->off[0], l->off[1], l->off[0], l->off[1], l->off[0], l->off[1] };
    const int16x8_t off = vaddq_s16(vld1q_s16(o2), c);
    int i = 0;
    for (; i + 16 <= n; i += 16) {
        const uint8x16_t x = vld1q_u8(uv + i);
        const int16x8_t a = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(vget_low_u8(x))), c);
        const int16x8_t b = vsubq_s16(vreinterpretq_s16_u16(vmovl_high_u8(x)), c);
        /* +-128 times 256 at most: fits 16 bits */
        const int16x8_t p = vaddq_s16(vrshrq_n_s16(vmulq_n_s16(a, l->gain), 7), off);
        const int16x8_t q = vaddq_s16(vrshrq_n_s16(vmulq_n_s16(b, l->gain), 7), off);
        vst1q_u8(uv + i, vcombine_u8(vqmovun_s16(p), vqmovun_s16(q)));
    }
    look_colour_c(l, uv + i, n - i);
}
#else
static inline void look_luma(const look_t *l, uint8_t *y, int n) { look_luma_c(l, y, n); }
static inline void look_colour(const look_t *l, uint8_t *uv, int n) { look_colour_c(l, uv, n); }
#endif

/* h lines of luma (even) and h / 2 of Cb, Cr, in place; nothing beyond w bytes of a line is touched */
static inline void look_rows(const look_t *l, uint8_t *y, uint8_t *uv, int stride, int w, int h) {
    if (l->luma) for (int i = 0; i < h; i++) look_luma(l, y + (size_t)i * (size_t)stride, w);
    if (l->colour) for (int i = 0; i < h / 2; i++) look_colour(l, uv + (size_t)i * (size_t)stride, w);
}
#endif /* OFDM_LOOK_H */

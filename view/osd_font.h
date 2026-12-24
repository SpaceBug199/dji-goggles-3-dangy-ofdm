/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * osd_font — the flight controller's OSD with a font of pictures: letters and its symbols, battery, arrows, link quality,
 * horizon, cross hairs. Each fills its cell, as symbols made of several cells need it.
 *
 * A source (osd_src_t) is Betaflight's own font, built in (osd_font_bf.h), or a file of the pilot's (osd_font_file.h).
 * A sheet (osd_sheet_t) is a source smoothed to one size of cell: for every dot "what stays of the picture" and "what is
 * added", so drawing is one multiplication and one addition a dot. Sheets are made by a thread of their own (osd_skin.c)
 * and never change once the picture's thread has them. Pure C, no I/O.
 */
#ifndef OFDM_OSD_FONT_H
#define OFDM_OSD_FONT_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
#include "osd_font_bf.h"

enum { OSD_FONT_NONE, OSD_FONT_SYMBOLS, OSD_FONT_ALL, OSD_FONT_FILE };  /* the setting; symbols: what the plain letters do not have */

#define OSD_CHARS 512                   /* two pages of 256: the data link has 9 bits a character */
#define OSD_CELL_W 64                   /* the largest cell: 1920x1080 in 50x18 is 38x60 */
#define OSD_CELL_H 96

typedef struct {
    int gw, gh;                         /* a character's dots */
    int two_tone;                       /* only black, white and clear: the edges are sharpened when it is enlarged */
    int n;                              /* characters with anything to see */
    int16_t at[OSD_CHARS];              /* which of the n, -1: nothing to see */
    uint8_t *lum, *ink;                 /* n * gw * gh each: white in it (0..255, times ink), and how much it covers */
} osd_src_t;

typedef struct {
    int cw, ch;                         /* the cell this is for */
    int n;
    int16_t at[OSD_CHARS];
    uint8_t from[OSD_CHARS], to[OSD_CHARS];     /* by number of the n: the lines from..to-1 have something in them */
    uint8_t *px;                        /* n * (cw * ch of "stays", then cw * ch of "added") */
} osd_sheet_t;

static inline void osd_src_free(osd_src_t *s) { free(s->lum); free(s->ink); memset(s, 0, sizeof *s); }
static inline void osd_sheet_free(osd_sheet_t *s) { free(s->px); memset(s, 0, sizeof *s); }

static inline int osd_font_dot(int c, int x, int y) {       /* 0 black, 2 white, 1 and 3 clear */
    return OSD_FONT_BF[c][(y * 12 + x) >> 2] >> (6 - 2 * (x & 3)) & 3;
}

/* Betaflight's font. It has one page: of the second (256..511) it knows nothing, and the character of the same number on
 * the first is another symbol. text_only: for a flight controller whose symbols are others (INAV, ArduPilot), only what
 * is the same everywhere, ' ' to '_'. 0, or -1 without memory */
static inline int osd_src_builtin(osd_src_t *s, int text_only) {
    memset(s, 0, sizeof *s);
    s->gw = 12; s->gh = 18; s->two_tone = 1;
    for (int v = 0; v < OSD_CHARS; v++) s->at[v] = -1;
    s->lum = (uint8_t *)malloc(256u * 216u);
    s->ink = (uint8_t *)malloc(256u * 216u);
    if (!s->lum || !s->ink) { osd_src_free(s); return -1; }
    for (int v = 0; v < 256; v++) {
        if (text_only && (v < ' ' || v > '_')) continue;
        uint8_t *l = s->lum + s->n * 216, *k = s->ink + s->n * 216;
        int any = 0;
        for (int i = 0; i < 216; i++) {
            const int d = osd_font_dot(v, i % 12, i / 12);
            l[i] = d == 2 ? 255 : 0;
            k[i] = d == 2 || d == 0 ? 255 : 0;
            any |= k[i];
        }
        if (any) s->at[v] = (int16_t)s->n++;
    }
    return 0;
}

static inline float osd_font_edge(float v, float k) {
    v = (v - 0.5f) * k + 0.5f;
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

/* One character of the source in cw x ch dots, white as luma; outline 0: without what is dark in it */
static inline void osd_glyph_make(const osd_src_t *s, int i, int cw, int ch, int luma, int outline, uint8_t *stay, uint8_t *add) {
    const float sx = (float)s->gw / (float)cw, sy = (float)s->gh / (float)ch;
    const float k = s->two_tone && sx < 1.0f ? 0.7f / sx : 1.0f;    /* an edge about 1.4 dots wide */
    const int many = sx > 1.0f || sy > 1.0f ? 3 : 1;                /* made smaller: 3 x 3 looks a dot, or thin lines go */
    const uint8_t *lum = s->lum + (size_t)i * (size_t)(s->gw * s->gh), *ink = s->ink + (size_t)i * (size_t)(s->gw * s->gh);
    for (int y = 0; y < ch; y++) {
        for (int x = 0; x < cw; x++) {
            float white = 0.0f, cover = 0.0f;
            for (int m = 0; m < many * many; m++) {
                const float u = ((float)x + ((float)(m % many) + 0.5f) / (float)many) * sx - 0.5f;
                const float v = ((float)y + ((float)(m / many) + 0.5f) / (float)many) * sy - 0.5f;
                const int x0 = (int)(u + 1.0f) - 1, y0 = (int)(v + 1.0f) - 1;
                const float fx = u - (float)x0, fy = v - (float)y0;
                for (int q = 0; q < 4; q++) {
                    int px = x0 + (q & 1), py = y0 + (q >> 1);
                    px = px < 0 ? 0 : px >= s->gw ? s->gw - 1 : px; /* the cell's rim goes on: the next cell's character joins */
                    py = py < 0 ? 0 : py >= s->gh ? s->gh - 1 : py;
                    const float part = (q & 1 ? fx : 1.0f - fx) * (q >> 1 ? fy : 1.0f - fy);
                    white += part * (float)lum[py * s->gw + px];
                    cover += part * (float)ink[py * s->gw + px];
                }
            }
            white = osd_font_edge(white / (255.0f * (float)(many * many)), k);
            cover = osd_font_edge(cover / (255.0f * (float)(many * many)), k);
            if (!outline) {                     /* (a coloured or grey symbol, a third as bright as white or more, stays whole) */
                const float part = s->two_tone || cover <= 0.0f ? 0.0f : 3.0f * white / cover;
                cover = part < 1.0f ? cover * part : cover;
            }
            if (cover < white) cover = white;
            stay[y * cw + x] = (uint8_t)(255.0f * (1.0f - cover) + 0.5f);
            add[y * cw + x] = (uint8_t)((float)luma * white + 16.0f * (cover - white) + 0.5f);
        }
    }
}

/* All of a source for cells of cw x ch; 0, or -1 (no memory, a size there is not) */
static inline int osd_sheet_make(osd_sheet_t *t, const osd_src_t *s, int cw, int ch, int luma, int outline) {
    memset(t, 0, sizeof *t);
    if (cw < 1 || ch < 1 || cw > OSD_CELL_W || ch > OSD_CELL_H || !s->lum) return -1;
    const size_t one = (size_t)cw * (size_t)ch;
    if (!(t->px = (uint8_t *)malloc((size_t)(s->n ? s->n : 1) * one * 2u))) return -1;
    t->cw = cw; t->ch = ch; t->n = s->n;
    memcpy(t->at, s->at, sizeof t->at);
    for (int i = 0; i < s->n; i++) {
        const uint8_t *stay = t->px + (size_t)i * one * 2u;
        osd_glyph_make(s, i, cw, ch, luma, outline, t->px + (size_t)i * one * 2u, t->px + (size_t)i * one * 2u + one);
        int from = ch, to = 0;
        for (int k = 0; k < cw * ch; k++) if (stay[k] != 255) { if (k / cw < from) from = k / cw; to = k / cw + 1; }
        t->from[i] = (uint8_t)from; t->to[i] = (uint8_t)to;
    }
    return 0;
}

/* Is there anything to see of character v? */
static inline int osd_sheet_shows(const osd_sheet_t *t, uint16_t v) { return v < OSD_CHARS && t->px && t->at[v] >= 0; }

/* Character v into the cell at x0, y0 (which may begin above the rows y[0..n) ) of a picture w wide. Any thread */
static inline void osd_sheet_draw(const osd_sheet_t *t, uint8_t *y, int w, int n, int stride, int x0, int y0, uint16_t v) {
    if (!osd_sheet_shows(t, v) || x0 < 0 || x0 + t->cw > w) return;
    const int cw = t->cw, ch = t->ch;
    const int i = t->at[v], from = t->from[i], to = t->to[i];
    const uint8_t *const g = t->px + (size_t)i * (size_t)cw * (size_t)ch * 2u;
    for (int r = y0 + from < 0 ? -y0 : from; r < to && y0 + r < n; r++) {
        uint8_t *restrict d = y + (long)(y0 + r) * stride + x0;
        const uint8_t *restrict s = g + (long)r * cw, *restrict a = g + (long)(ch + r) * cw;
        int x = 0;                      /* by hand: left to itself the compiler takes 64 at a time, more than a cell has */
#if defined(__aarch64__)
        const uint16x8_t up = vdupq_n_u16(255);
        const int last = cw - 8;        /* the last 8 as they were: what is left over at the end overlaps the 8 before */
        const uint8x8_t end = last >= 0 ? vld1_u8(d + last) : vdup_n_u8(0);
        for (; x + 16 <= cw; x += 16) {
            const uint8x16_t p = vld1q_u8(d + x), q = vld1q_u8(s + x);
            const uint8x8_t lo = vaddhn_u16(vmull_u8(vget_low_u8(p), vget_low_u8(q)), up);
            vst1q_u8(d + x, vaddq_u8(vaddhn_high_u16(lo, vmull_high_u8(p, q), up), vld1q_u8(a + x)));
        }
        for (; x + 8 <= cw; x += 8)
            vst1_u8(d + x, vadd_u8(vaddhn_u16(vmull_u8(vld1_u8(d + x), vld1_u8(s + x)), up), vld1_u8(a + x)));
        if (x < cw && last >= 0) {
            vst1_u8(d + last, vadd_u8(vaddhn_u16(vmull_u8(end, vld1_u8(s + last)), up), vld1_u8(a + last)));
            x = cw;
        }
#endif
        for (; x < cw; x++) d[x] = (uint8_t)(((uint16_t)(d[x] * s[x]) + 255u) >> 8) + a[x];
    }
}
#endif /* OFDM_OSD_FONT_H */

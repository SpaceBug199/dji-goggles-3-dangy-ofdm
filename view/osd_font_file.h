/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * osd_font_file — a font of the pilot's own, in the format of the HDZero goggles: a BMP of 24 bits a dot, 16 characters
 * a row and 32 rows (character 0 top left; 256 on are the second page), each 24x36 or 36x54, with or without a line of 6
 * dots between and around them. RGB 127,127,127 is clear. The OSD is drawn without colour: of a coloured symbol only the
 * brightness is used, but never less than three quarters of its strongest colour, or a red one would be nearly black.
 *
 * The file is checked before anything of it is used, and refused as a whole. Pure C: the caller reads the file.
 */
#ifndef OFDM_OSD_FONT_FILE_H
#define OFDM_OSD_FONT_FILE_H
#include <stdio.h>
#include "osd_font.h"

#define OSD_FILE_MAX   (6u << 20)       /* the largest, 678x1926, is 3.9 MB */
#define OSD_NAME_MAX   64
#define OSD_FILE_CLEAR 2                /* so far from 127 is still clear: some fonts are not exact */

static inline uint32_t osd_le(const uint8_t *b, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; i++) v |= (uint32_t)b[i] << (8 * i);
    return v;
}

/* The file b[0..n) as a source. 0, or -1 with why in words */
static inline int osd_bmp_parse(const uint8_t *b, size_t n, osd_src_t *s, const char **why) {
    static const char *const no_memory = "no memory";
    memset(s, 0, sizeof *s);
    *why = "not a BMP";
    if (n < 54 || n > OSD_FILE_MAX || b[0] != 'B' || b[1] != 'M' || osd_le(b + 14, 4) < 40) return -1;
    *why = "not a BMP of 24 bits a dot without compression";
    if (osd_le(b + 26, 2) != 1 || osd_le(b + 28, 2) != 24 || osd_le(b + 30, 4) != 0) return -1;
    const uint32_t w = osd_le(b + 18, 4), h = osd_le(b + 22, 4), from = osd_le(b + 10, 4);  /* (top-down files: h is huge) */
    int rim = -1;
    for (int k = 0; k < 4 && rim < 0; k++) {
        const uint32_t gw = k & 1 ? 24 : 36, gh = k & 1 ? 36 : 54, line = k & 2 ? 6 : 0;
        if (w == 16 * gw + 17 * line && h == 32 * gh + 33 * line) { s->gw = (int)gw; s->gh = (int)gh; rim = (int)line; }
    }
    *why = "not 16 x 32 characters of 24x36 or 36x54 (384x1152, 576x1728, with lines 486x1350, 678x1926)";
    if (rim < 0) return -1;
    const size_t stride = (w * 3u + 3u) & ~3u;
    *why = "cut short";
    if (from < 54 || from > n || n - from < stride * h) return -1;
    const size_t one = (size_t)(s->gw * s->gh);
    uint8_t *lum = (uint8_t *)malloc(OSD_CHARS * one), *ink = (uint8_t *)malloc(OSD_CHARS * one);
    if (!lum || !ink) { free(lum); free(ink); *why = no_memory; return -1; }
    s->lum = lum; s->ink = ink;
    for (int v = 0; v < OSD_CHARS; v++) {
        const size_t x0 = (size_t)(rim + (v % 16) * (s->gw + rim)), y0 = (size_t)(rim + (v / 16) * (s->gh + rim));
        uint8_t *l = lum + (size_t)s->n * one, *k = ink + (size_t)s->n * one;
        int any = 0;
        for (int y = 0; y < s->gh; y++) {
            const uint8_t *p = b + from + (h - 1u - y0 - (size_t)y) * stride + 3u * x0;     /* the lowest line comes first */
            for (int x = 0; x < s->gw; x++, p += 3, l++, k++) {
                const int clear = abs(p[0] - 127) <= OSD_FILE_CLEAR && abs(p[1] - 127) <= OSD_FILE_CLEAR && abs(p[2] - 127) <= OSD_FILE_CLEAR;
                const int grey = (29 * p[0] + 150 * p[1] + 77 * p[2] + 128) >> 8;
                const int most = 3 * (p[0] > p[1] ? p[0] > p[2] ? p[0] : p[2] : p[1] > p[2] ? p[1] : p[2]) / 4;
                *l = clear ? 0 : (uint8_t)(grey > most ? grey : most);
                *k = clear ? 0 : 255;
                any |= !clear;
            }
        }
        s->at[v] = any ? (int16_t)s->n++ : (int16_t)-1;
    }
    /* a background that is not the clear one would put a box round every character; a sheet of nothing shows nothing */
    *why = s->at[' '] >= 0 ? "the background is not RGB 127,127,127 (the space is not empty)" : s->at['0'] < 0 ? "there is no character 0" : NULL;
    if (*why) { osd_src_free(s); return -1; }
    uint8_t *less;                                              /* what the empty characters left over */
    if ((less = (uint8_t *)realloc(s->lum, (size_t)s->n * one))) s->lum = less;
    if ((less = (uint8_t *)realloc(s->ink, (size_t)s->n * one))) s->ink = less;
    return 0;
}

/* The flight controller as the VTX names it (status bytes 1 to 4: "BTFL", "INAV", "ARDU", "QUIC", ...) as a number, 0: not
 * named. Only capitals and digits: it becomes part of a file's name */
static inline uint32_t osd_fc_of(const uint8_t *status, int have) {
    if (!have) return 0;
    for (int i = 1; i <= 4; i++) if (!((status[i] >= 'A' && status[i] <= 'Z') || (status[i] >= '0' && status[i] <= '9'))) return 0;
    return osd_le(status + 1, 4);
}
#define OSD_FC(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
/* Does it use Betaflight's symbols, so that the built-in font has the right ones? (not named: as if) */
static inline int osd_fc_bf(uint32_t fc) {
    return !fc || fc == OSD_FC('B','T','F','L') || fc == OSD_FC('E','M','U','F') || fc == OSD_FC('Q','U','I','C');
}

/* A name in the fonts' folder: *.bmp, no path, nothing hidden (a Mac leaves "._" files) */
static inline int osd_font_name_ok(const char *s) {
    const size_t n = strlen(s);
    if (n < 5 || n >= OSD_NAME_MAX || s[0] == '.' || strpbrk(s, "/\\\r\n=")) return 0;
    const char *e = s + n - 4;
    return e[0] == '.' && (e[1] | 32) == 'b' && (e[2] | 32) == 'm' && (e[3] | 32) == 'p';
}

/* The files to try, in this order, as HDZero's goggles name them: the one asked for, <FC>_FHD_000.bmp, <FC>_000.bmp, and
 * font.bmp for any. EmuFlight's symbols are Betaflight's. Never another flight controller's: its symbols are others.
 * Returns how many */
#define OSD_FONT_TRIES 6
static inline int osd_font_names(uint32_t fc, const char *asked, char out[OSD_FONT_TRIES][OSD_NAME_MAX]) {
    int n = 0;
    if (asked && osd_font_name_ok(asked)) snprintf(out[n++], OSD_NAME_MAX, "%s", asked);
    for (int k = 0; k < 2 && fc; k++) {
        const char c[5] = { (char)fc, (char)(fc >> 8), (char)(fc >> 16), (char)(fc >> 24), 0 };
        snprintf(out[n++], OSD_NAME_MAX, "%s_FHD_000.bmp", c);
        snprintf(out[n++], OSD_NAME_MAX, "%s_000.bmp", c);
        if (fc != OSD_FC('E','M','U','F')) break;
        fc = OSD_FC('B','T','F','L');
    }
    snprintf(out[n++], OSD_NAME_MAX, "font.bmp");
    return n;
}
#endif /* OFDM_OSD_FONT_FILE_H */

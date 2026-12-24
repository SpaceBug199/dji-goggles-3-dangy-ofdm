/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* osd_burn.h: the flight controller's OSD into a whole picture, for the converter, drawn as the viewer does (osd_draw.h):
 * with osd.conf's size, place, font and hidden elements. One a thread. A recording does not say which flight controller it
 * was, so of the card's fonts only the one named in osd.conf (or font.bmp) can be meant. */
#ifndef OFDM_OSD_BURN_H
#define OFDM_OSD_BURN_H
#include "osd_card.h"
#include "osd_draw.h"

typedef struct { osd_skin_t skin; int w, h, cols, rows, made; } osd_burn_t;     /* zeroed at first */

static inline void osd_burn_free(osd_burn_t *b) { if (b) { osd_sheet_free(&b->skin.sheet); free(b); } }

/* The characters for this size of picture and grid: made once, and again when a recording changes its grid */
static inline void osd_burn_make(osd_burn_t *b, int w, int h, int cols, int rows, int chars, const char *conf) {
    osd_sheet_free(&b->skin.sheet);
    b->skin.look = OSD_LOOK_DEFAULT;
    b->skin.chars = chars;
    size_t n = 0;
    uint8_t *t = conf && *conf ? osd_read_whole(conf, &n) : NULL;
    if (t) {
        char text[OSD_CONF_MAX] = "";
        memcpy(text, t, n < sizeof text - 1 ? n : sizeof text - 1);
        osd_look_read(&b->skin.look, text);
        free(t);
    }
    b->w = w; b->h = h; b->cols = cols; b->rows = rows; b->made = 1;
    if (!chars) return;
    osd_src_t src = { 0 };
    if (chars == OSD_FONT_FILE && osd_card_there(OSD_CARD)) {
        char names[OSD_FONT_TRIES][OSD_NAME_MAX];
        const int tries = osd_font_names(0, b->skin.look.font, names);
        for (int i = 0; i < tries && !src.lum; i++) {
            char path[300];
            const char *why = NULL;
            snprintf(path, sizeof path, "%s/%s/%s", OSD_CARD, OSD_FONTS, names[i]);
            if (!(t = osd_read_whole(path, &n))) continue;
            if (osd_bmp_parse(t, n, &src, &why)) { fprintf(stderr, "convert: OSD font %s not used: %s\n", names[i], why); osd_src_free(&src); }
            free(t);
        }
    }
    if (!src.lum && osd_src_builtin(&src, 0) < 0) return;               /* the plain letters */
    const osd_geom_t g = osd_geom(w, h, cols, rows, &b->skin.look);
    (void)osd_sheet_make(&b->skin.sheet, &src, g.cw, g.ch, osd_luma(&b->skin.look), b->skin.look.outline);
    osd_src_free(&src);
}

/* chars: OSD_FONT_*; sign: 1 leaves the record switch's "&0".."&9" out; conf: osd.conf's path or NULL. o is changed.
 * 1: osd_burn_rows() may be called, by several threads too */
static inline int osd_burn_begin(osd_burn_t *b, int w, int h, ofdm_osd_t *o, int chars, int sign, const char *conf) {
    if (o->cols <= 0 || o->rows <= 0) return 0;
    if (!b->made || b->w != w || b->h != h || b->cols != o->cols || b->rows != o->rows) osd_burn_make(b, w, h, o->cols, o->rows, chars, conf);
    osd_prepare(o, sign, &b->skin.look);
    return 1;
}
/* The lines top..top+n of the picture, y = the first of them */
static inline void osd_burn_rows(const osd_burn_t *b, uint8_t *y, int stride, const ofdm_osd_t *o, int top, int n) {
    (void)osd_draw_rows(y, stride, b->w, b->h, o, &b->skin, top, n, 1);
}
static inline void osd_burn(osd_burn_t *b, uint8_t *y, int stride, int w, int h, ofdm_osd_t *o, int chars, int sign, const char *conf) {
    if (osd_burn_begin(b, w, h, o, chars, sign, conf)) osd_burn_rows(b, y, stride, o, 0, h);
}
#endif

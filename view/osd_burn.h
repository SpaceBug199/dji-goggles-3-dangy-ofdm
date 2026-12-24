/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* osd_burn.h: the flight controller's OSD into a whole picture, for the converter: characters and places as the viewer's
 * draw_osd_rows() (view.c) has them. */
#ifndef OFDM_OSD_BURN_H
#define OFDM_OSD_BURN_H
#include "ofdm_datalink.h"
#include "osd_font.h"
#include "osd_text.h"
#include "rec_switch.h"

typedef struct { osd_text_t text; osd_font_t font; pthread_mutex_t mu; } osd_burn_t;    /* large: static or from malloc */

static inline int osd_burn_letter(uint16_t v) {
    return (v >= '0' && v <= '9') || (v >= 'A' && v <= 'Z') || (v && v < 128 && strchr(".:-/%()+=", (int)v));
}
/* font: OSD_FONT_*; sign: 1 leaves the record switch's "&0".."&9" out */
static inline void osd_burn(osd_burn_t *b, uint8_t *y, int stride, int w, int h, const ofdm_osd_t *o, int font, int sign) {
    if (o->cols <= 0 || o->rows <= 0) return;
    const int cw = w / o->cols, ch = h / o->rows;
    int s = cw / 6 < ch / 8 ? cw / 6 : ch / 8;
    if (s < 1) s = 1;
    for (int r = 0; r < o->rows && r < OFDM_OSD_ROWS; r++)
        for (int c = 0; c < o->cols && c < OFDM_OSD_COLS; c++) {
            const uint16_t v = o->cell[r][c];
            const int own = font == OSD_FONT_ALL || (font && !osd_burn_letter(v));
            if (!v || !(own ? osd_font_shows(v) : osd_burn_letter(v)) || (sign && c && rec_switch_at(o, r, c - 1))) continue;
            if (own) osd_font_draw(&b->font, &b->mu, y, w, h, stride, c * cw, r * ch, cw, ch, v);
            else osd_text_rim(&b->text, y, w, h, stride, c * cw + (cw - 5 * s) / 2, r * ch + (ch - 7 * s) / 2, s, (char)v, 235);
        }
}
#endif

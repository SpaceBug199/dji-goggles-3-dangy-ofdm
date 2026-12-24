/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * osd_draw — the flight controller's OSD (MSP DisplayPort) on the picture's luma: letters, digits and a few signs in the
 * plain 5x7 font, or everything in a font of pictures (osd_font.h). Used by the viewer and by the settings page's sample.
 */
#ifndef OFDM_OSD_DRAW_H
#define OFDM_OSD_DRAW_H
#include "ofdm_datalink.h"
#include "osd_font.h"
#include "osd_look.h"
#include "osd_text.h"
#include "rec_switch.h"

/* All that the drawing needs to know. It does not change while a picture's thread has it (osd_skin.h) */
typedef struct {
    osd_look_t  look;
    int         chars;                  /* OSD_FONT_* */
    osd_sheet_t sheet;                  /* for the cells it was made for; until there is one, the plain letters */
} osd_skin_t;

/* What the plain 5x7 font has */
static inline int osd_shows(uint16_t v) {
    return (v >= '0' && v <= '9') || (v >= 'A' && v <= 'Z') || (v && v < 128 && strchr(".:-/%()+=", (int)v));
}

/* What is not shown is taken out of a copy of the grid that is for the screen only: the sign and digit of the pilot's
 * record switch (rec_switch.h), and what osd.conf hides. Recordings (.cells) and the switch itself have the grid as it came */
static inline void osd_prepare(ofdm_osd_t *o, int no_switch, const osd_look_t *l) {
    for (int r = 0; no_switch && r < o->rows && r < OFDM_OSD_ROWS; r++)
        for (int c = 0; c < o->cols && c < OFDM_OSD_COLS; c++)
            if (rec_switch_at(o, r, c)) o->cell[r][c] = o->cell[r][c + 1] = 0;
    const unsigned hide = osd_fc_bf(osd_fc_of(o->status, o->have_status)) ? l->hide : 0u;
    if (hide || l->areas) osd_filter(o, hide, l->areas);
}

/* Only rows top..top+n of a w x h picture, y = the first of them; y NULL: is there anything to draw?
 * cached: y is ordinary memory. osd_text() reads what it draws on, which the screen's own memory is too slow for. */
static inline int osd_draw_rows(uint8_t *y, int stride, int w, int h, const ofdm_osd_t *o, const osd_skin_t *k, int top, int n, int cached) {
    static __thread osd_text_t table;
    if (o->cols <= 0 || o->rows <= 0) return 0;
    const osd_geom_t g = osd_geom(w, h, o->cols, o->rows, &k->look);
    const uint8_t luma = (uint8_t)osd_luma(&k->look);
    const int edge = k->look.outline;
    const osd_sheet_t *const sheet = k->chars && k->sheet.px && k->sheet.cw == g.cw && k->sheet.ch == g.ch ? &k->sheet : NULL;
    int scale = g.cw / 6 < g.ch / 8 ? g.cw / 6 : g.ch / 8;
    if (scale < 1) scale = 1;
    for (int r = 0; r < o->rows && r < OFDM_OSD_ROWS; r++) {
        const int cell = g.y0 + r * g.ch - top, y0 = cell + (g.ch - 7 * scale) / 2;
        const int out = sheet ? cell + g.ch <= 0 || cell >= n : y0 + 7 * scale + 1 <= 0 || y0 - 1 >= n;
        if (out) continue;
        for (int c = 0; c < o->cols && c < OFDM_OSD_COLS; c++) {
            const uint16_t v = o->cell[r][c];
            if (!v) continue;
            const int own = sheet && (k->chars != OSD_FONT_SYMBOLS || !osd_shows(v));
            if (!(own ? osd_sheet_shows(sheet, v) : osd_shows(v))) continue;
            if (!y) return 1;
            const int cx = g.x0 + c * g.cw;
            if (own) { osd_sheet_draw(sheet, y, w, n, stride, cx, cell, v); continue; }
            const char s[2] = { (char)v, 0 };
            const int x0 = cx + (g.cw - 5 * scale) / 2;
            if (cached) osd_text(&table, y, w, n, stride, x0, y0, scale, s[0], luma, edge);
            else (edge ? hud_text_rim : hud_text)(y, w, n, stride, x0, y0, scale, s, luma);
        }
    }
    return 0;
}
#endif /* OFDM_OSD_DRAW_H */

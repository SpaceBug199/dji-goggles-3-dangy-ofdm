/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * osd_filter — parts of the flight controller's OSD that are not shown: elements (GPS position, altitude, battery, ...) or
 * areas of the picture. The flight controller sends characters, not elements: one is known by its symbol (Betaflight's,
 * betaflight/src/main/drivers/osd_symbols.h), so that works with Betaflight's symbols only; areas work with any.
 * From fpvdangy's OSD filter for the HDZero Goggle 2's recordings, for both grids (50x18 and 53x20). Pure C.
 */
#ifndef OFDM_OSD_FILTER_H
#define OFDM_OSD_FILTER_H
#include <stdint.h>
#include <string.h>
#include "ofdm_datalink.h"

enum { OSD_EL_SATS, OSD_EL_POSITION, OSD_EL_ALTITUDE, OSD_EL_HOME, OSD_EL_ARROW, OSD_EL_SPEED, OSD_EL_DISTANCE, OSD_EL_BATTERY,
       OSD_EL_CURRENT, OSD_EL_MAH, OSD_EL_TIMER, OSD_EL_LINK, OSD_EL_RSSI, OSD_EL_COUNT };
/* osd.conf's names */
static const char *const OSD_EL_KEY[OSD_EL_COUNT] = { "satellites", "position", "altitude", "home", "arrow", "speed", "distance",
                                                      "battery", "current", "mah", "timer", "link", "rssi" };

/* An element begins (dir 1) or ends (dir -1) with its symbol; width: the most cells it has with it */
typedef struct { uint8_t element, lo, hi; int8_t dir; uint8_t width; } osd_anchor_t;
static const osd_anchor_t OSD_ANCHORS[] = {
    { OSD_EL_SATS,     0x1E, 0x1E,  1,  6 },    /* two symbols, nn */
    { OSD_EL_POSITION, 0x89, 0x89,  1, 13 },    /* latitude -nnn.nnnnnnn */
    { OSD_EL_POSITION, 0x98, 0x98,  1, 13 },    /* longitude */
    { OSD_EL_ALTITUDE, 0x7F, 0x7F,  1,  9 },    /* -nnnn.n m */
    { OSD_EL_HOME,     0x11, 0x11,  1,  8 },    /* nnnnn m */
    { OSD_EL_ARROW,    0x60, 0x6F,  1,  1 },    /* the way home */
    { OSD_EL_SPEED,    0x70, 0x70,  1,  6 },    /* nnn kph */
    { OSD_EL_DISTANCE, 0x71, 0x71,  1,  8 },    /* flown */
    { OSD_EL_BATTERY,  0x90, 0x97,  1,  7 },    /* nn.nn V */
    { OSD_EL_TIMER,    0x9B, 0x9C,  1,  8 },    /* nnn:nn */
    { OSD_EL_LINK,     0x7B, 0x7B,  1,  6 },    /* n:nnn */
    { OSD_EL_RSSI,     0x01, 0x01,  1,  5 },    /* -nnn */
    { OSD_EL_CURRENT,  0x9A, 0x9A, -1,  7 },    /* nnn.nn A */
    { OSD_EL_MAH,      0x07, 0x07, -1,  6 },    /* nnnnn mAh */
};
#define OSD_INNER_BLANKS 2                      /* between the symbol and its number, which may be set to the right */

static inline const osd_anchor_t *osd_anchor(uint16_t v) {
    for (size_t i = 0; i < sizeof OSD_ANCHORS / sizeof OSD_ANCHORS[0]; i++)
        if (v >= OSD_ANCHORS[i].lo && v <= OSD_ANCHORS[i].hi) return &OSD_ANCHORS[i];
    return NULL;
}
static inline int osd_blank(uint16_t v) { return !v || v == ' '; }

/* The cells c0..c1 of row r[0..cols) that belong to the element whose symbol stands at c */
static inline void osd_element_at(const uint16_t *r, int cols, int c, const osd_anchor_t *a, int *c0, int *c1) {
    *c0 = *c1 = c;
    if (a->dir > 0) {
        /* it ends at the first blank after the number: what stands beside it is another's, a warning perhaps */
        for (int x = c + 1, blanks = 0, number = 0; x < cols && x < c + a->width && !osd_anchor(r[x]); x++) {
            if (!osd_blank(r[x])) { number |= r[x] != 0x1F; *c1 = x; }          /* (0x1F: the satellites' second symbol) */
            else if (number || ++blanks > OSD_INNER_BLANKS) break;
        }
    } else {
        for (int x = c - 1; x >= 0 && x > c - a->width && !osd_blank(r[x]) && !osd_anchor(r[x]); x--) *c0 = x;
    }
}

/* Which of the nine areas, 0 top left, 1 top middle, ... 8 bottom right, a cell is in */
static inline int osd_area(int r, int c, int rows, int cols) { return 3 * (3 * r / rows) + 3 * c / cols; }

/* Takes the elements (bits OSD_EL_*) and areas (bits 0..8) out of the grid */
static inline void osd_filter(ofdm_osd_t *o, unsigned elements, unsigned areas) {
    const int cols = o->cols < OFDM_OSD_COLS ? o->cols : OFDM_OSD_COLS, rows = o->rows < OFDM_OSD_ROWS ? o->rows : OFDM_OSD_ROWS;
    for (int r = 0; r < rows; r++) {
        uint16_t was[OFDM_OSD_COLS];            /* the row whole: what one element takes may be where the next begins to be looked for */
        memcpy(was, o->cell[r], sizeof was);
        for (int c = 0; c < cols; c++) {
            if (areas >> osd_area(r, c, rows, cols) & 1u) o->cell[r][c] = 0;
            const osd_anchor_t *a = elements && !osd_blank(was[c]) ? osd_anchor(was[c]) : NULL;
            if (!a || !(elements >> a->element & 1u)) continue;
            int c0, c1;
            osd_element_at(was, cols, c, a, &c0, &c1);
            for (int x = c0; x <= c1; x++) o->cell[r][x] = 0;
        }
    }
}
#endif /* OFDM_OSD_FILTER_H */

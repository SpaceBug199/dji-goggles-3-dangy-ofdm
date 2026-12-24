/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * osd_look — the OSD's fine settings: data/open_ofdm/osd.conf, key=value. The mod's menu has room for a few settings only,
 * so they are set on the channel list's OSD page (osd_page.c) or by hand:
 *     font=auto | <name>.bmp      a file of the card's OpenOFDM/fonts (osd_font_file.h)
 *     size=full | hdzero | 70..99 the grid over the whole picture, as large as on the HDZero goggles, or percent of full
 *     x=-300..300, y=-170..170    moved right and down, in dots of a 1920x1080 picture; never over its edge
 *     bright=40..100              percent; the edge round the characters stays black
 *     outline=1 | 0               that edge
 * What is missing or not understood is as without the file. Pure C, no I/O.
 */
#ifndef OFDM_OSD_LOOK_H
#define OFDM_OSD_LOOK_H
#include "dev_conf.h"
#include "osd_font_file.h"

#define OSD_CONF_FILE "osd.conf"
#define OSD_CONF_MAX  1024

typedef struct {
    char font[OSD_NAME_MAX];            /* "": by the flight controller */
    int  size;                          /* percent, or OSD_SIZE_HDZERO */
    int  x, y, bright, outline;
} osd_look_t;

#define OSD_SIZE_FULL   100
#define OSD_SIZE_MIN    70
#define OSD_SIZE_HDZERO 0
#define OSD_X_MAX       300
#define OSD_Y_MAX       170
#define OSD_BRIGHT_MIN  40
#define OSD_LOOK_DEFAULT ((osd_look_t){ .font = "", .size = OSD_SIZE_FULL, .bright = 100, .outline = 1 })

/* A whole number of lo..hi, or what was there: a value out of range is a slip, not a wish */
static inline void osd_conf_int(const char *text, const char *key, int lo, int hi, int *to) {
    char v[32], *end;
    if (!ofdm_conf_value(text, key, v, sizeof v) || !v[0]) return;
    const long n = strtol(v, &end, 10);
    if (!*end && n >= lo && n <= hi) *to = (int)n;
}

static inline void osd_look_read(osd_look_t *l, const char *text) {
    char v[96];
    *l = OSD_LOOK_DEFAULT;
    if (ofdm_conf_value(text, "font", v, sizeof v) && osd_font_name_ok(v)) snprintf(l->font, sizeof l->font, "%s", v);
    osd_conf_int(text, "size", OSD_SIZE_MIN, OSD_SIZE_FULL, &l->size);
    if (ofdm_conf_value(text, "size", v, sizeof v) && !strcmp(v, "hdzero")) l->size = OSD_SIZE_HDZERO;
    osd_conf_int(text, "x", -OSD_X_MAX, OSD_X_MAX, &l->x);
    osd_conf_int(text, "y", -OSD_Y_MAX, OSD_Y_MAX, &l->y);
    osd_conf_int(text, "bright", OSD_BRIGHT_MIN, 100, &l->bright);
    osd_conf_int(text, "outline", 0, 1, &l->outline);
}

static inline int osd_luma(const osd_look_t *l) { return 16 + 219 * l->bright / 100; }

/* Where the grid lies on a w x h picture: always whole and inside it. HDZero's goggles draw both grids with the same
 * characters, 36x54 on 1920x1080: 53x20 fills their screen, 50x18 has a margin round it */
typedef struct { int cw, ch, x0, y0; } osd_geom_t;
static inline int osd_place(int all, int used, int full, int by) {
    const int left = all - used, at = (full ? 0 : left / 2) + by;
    return at < 0 ? 0 : at > left ? left : at;
}
static inline osd_geom_t osd_geom(int w, int h, int cols, int rows, const osd_look_t *l) {
    osd_geom_t g = { w / cols, h / rows, 0, 0 };
    if (l->size == OSD_SIZE_HDZERO) {
        if (w * 36 / 1920 < g.cw) g.cw = w * 36 / 1920;
        if (h * 54 / 1080 < g.ch) g.ch = h * 54 / 1080;
    } else {
        g.cw = g.cw * l->size / 100;
        g.ch = g.ch * l->size / 100;
    }
    if (g.cw < 1) g.cw = 1;
    if (g.ch < 1) g.ch = 1;
    g.x0 = osd_place(w, cols * g.cw, l->size == OSD_SIZE_FULL, l->x * w / 1920);
    g.y0 = osd_place(h, rows * g.ch, l->size == OSD_SIZE_FULL, l->y * h / 1080);
    return g;
}
#endif /* OFDM_OSD_LOOK_H */

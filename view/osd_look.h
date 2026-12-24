/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * osd_look — the OSD's fine settings: data/open_ofdm/osd.conf, key=value. The mod's menu has room for a few settings only,
 * so they are set on the channel list's OSD page (osd_page.c) or by hand:
 *     font=auto | <name>.bmp      a file of the card's OpenOFDM/fonts (osd_font_file.h)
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
} osd_look_t;

#define OSD_LOOK_DEFAULT ((osd_look_t){ .font = "" })

static inline void osd_look_read(osd_look_t *l, const char *text) {
    char v[96];
    *l = OSD_LOOK_DEFAULT;
    if (ofdm_conf_value(text, "font", v, sizeof v) && osd_font_name_ok(v)) snprintf(l->font, sizeof l->font, "%s", v);
}

/* Where the grid lies on a w x h picture */
typedef struct { int cw, ch, x0, y0; } osd_geom_t;
static inline osd_geom_t osd_geom(int w, int h, int cols, int rows) {
    return (osd_geom_t){ w / cols, h / rows, 0, 0 };
}
#endif /* OFDM_OSD_LOOK_H */

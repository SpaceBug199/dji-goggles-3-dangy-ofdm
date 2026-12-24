/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * osd_skin — how the OSD is drawn, made ready beside the picture: a thread of low priority reads osd.conf and the font on
 * the SD card, smooths the characters to the size they are drawn in, and hands the whole over as one pointer. The picture's
 * thread never reads a file, never waits and never makes a character: until something new is ready it draws what it has.
 */
#ifndef OFDM_OSD_SKIN_H
#define OFDM_OSD_SKIN_H
#include "osd_draw.h"

void osd_skin_start(const char *data_dir);      /* data_dir: osd.conf's; NULL or "": without one. Once a process */
void osd_skin_chars(int chars);                 /* the menu's OSD characters, OSD_FONT_* */

/* The picture's thread, at the beginning of a picture: what to draw it with, good until the next call. The size of the
 * picture and its last OSD, for the thread above */
const osd_skin_t *osd_skin_hold(int w, int h, const ofdm_osd_t *o);
#endif /* OFDM_OSD_SKIN_H */

/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* page.h: the viewer's own pages on the video plane (no picture yet, the IQ recorder), in the look of the menu's pages
 * (src/kit.h): the same colours, places and characters. Laid out for a panel of 1080 lines, 1920 or (4:3) 1440 wide, and
 * drawn for whatever size the plane has. Nothing is read back from the picture's memory, which is slow to read. */
#ifndef OFDM_PAGE_H
#define OFDM_PAGE_H
#include <stdint.h>

enum { PAGE_NORMAL, PAGE_WAIT, PAGE_BAD, PAGE_GOOD };          /* a headline's colour: white, amber, red, green */

typedef struct {
    const char *right;          /* top right: what runs */
    const char *channel, *mhz, *band;
    const char *head, *text;    /* what is the matter, and what to do */
    int tone;
    int steps;                  /* 0..4: how far the receiver got; -1: not shown */
    int bars;                   /* 0..5, -1: no level measured */
    const char *level;          /* a word for them */
    const char *numbers;        /* for ui_mode Advanced, or NULL */
    const char *keys;           /* "^v|Channel|BACK|Exit", or NULL */
} page_status_t;

typedef struct {
    const char *channel, *mhz, *band;
    const char *head, *clock;
    int tone, bars, bad_card;
    const char *row[5];         /* antenna, gain, level, SD card, last recording; NULL or "": left out */
    const char *keys;           /* "OK|Record|BACK|Exit" */
} page_iq_t;

/* y, uv: a picture of w x h, NV12, lines `stride` apart */
void page_status(uint8_t *y, uint8_t *uv, int w, int h, int stride, const page_status_t *p);
void page_iq(uint8_t *y, uint8_t *uv, int w, int h, int stride, const page_iq_t *p);
#endif

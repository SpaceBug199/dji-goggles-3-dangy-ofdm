/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* The channel list's screen as its pages share it: palette, places, and what a page of the side list is.
 *
 * A page is one function and one line in SIDE[] (channels.c):
 *     { "Picture", 0, picture_page },
 * It gets the list's own open screen, draws over all of it (page_frame clears it), takes the keys until it is left, and
 * leaves the screen open. To go on over the live picture it sets OFDM_OVER_ENV (paths.h) to the argument its bar has in
 * channels' main() ("--picture") and returns PAGE_WATCH. */
#ifndef OPEN_OFDM_PAGES_H
#define OPEN_OFDM_PAGES_H

#include <stdint.h>

#include "tg_contract.h"
#include "tg_open_ofdm_contract.h"
#include "tg_ui.h"

/* UI colour palette */
#define C_BAR    0xff131313u
#define C_PANEL  0xff202020u
#define C_RULE   0xff7de3ffu
#define C_WHITE  0xffffffffu
#define C_GREY   0xff9a9a9au
#define C_DIM    0xff4a4a4au
#define C_SEL    0xff3c3c3cu
#define C_GREEN  0xff00ff00u
#define C_DGREEN 0xff008000u
#define C_AMBER  0xffffb000u

/* Where the page goes. Goggles 3: the whole screen, on the video plane. Goggles N3: its stock live view keeps the video plane
 * ("video plane busy"), so the page is a card over DJI's menu that core.display shows (tg_ui_open_popup, as the Analog mod's
 * channel page, tinkerglass-mod-analog#33). The card is the canvas' rectangle OX, OY, OW x OH; the rest is not shown. */
#define CH_POPUP (TG_TUNE_LAYOUT == 2)
#if CH_POPUP
#define OX      340             /* the library's card (ui_internal.h POP_*) */
#define OY      70
#define OW      1240
#define OH      940
#define BAR_H   84
#define PAN_X   OX
#define PAN_W   OW
#define SIDE_W  270
#define SIDE_PAD 36
#define PAGE_X  (PAN_X + SIDE_W + 30)
#define PAGE_W  (PAN_X + PAN_W - PAGE_X - 30)
#define CELL_W  ((PAGE_W - 40) / 3)
#define CELL_H  120
#define GRID_Y  (OY + 300)
#else
#define OX      0
#define OY      0
#define OW      TG_UI_W
#define OH      TG_UI_H
#define BAR_H   84
#define PAN_X   120
#define PAN_W   (TG_UI_W - 2 * PAN_X)
#define SIDE_W  440
#define SIDE_PAD 50
#define PAGE_X  (PAN_X + SIDE_W + 40)
#define PAGE_W  (PAN_X + PAN_W - PAGE_X - 40)
#define CELL_W  360
#define CELL_H  140
#define GRID_Y  360
#endif

typedef struct {
    const char *data_dir;       /* the mod's, "" if there is none */
    int alone;                  /* opened from the mod's settings: BACK closes it, there is no list behind */
} page_env_t;

enum {
    PAGE_LIST,                  /* back to the channel list */
    PAGE_WATCH,                 /* the channel last watched, now */
    PAGE_EXIT                   /* BACK held, or told to stop: all of it is closed */
};
typedef int (*page_fn)(tg_ui *ui, const page_env_t *env);

/* The empty page: the panel (or the N3's card) with its title and, at the foot, what the keys do */
static inline void page_frame(tg_ui *ui, const char *title, const char *keys) {
#if CH_POPUP
    tg_ui_rect(ui, OX, OY, OW, OH, 40, C_PANEL);
    tg_ui_rect(ui, OX + 30, OY + BAR_H, OW - 60, 2, 0, C_RULE);
#else
    tg_ui_rect(ui, 0, 0, TG_UI_W, TG_UI_H, 0, 0xff000000u);
    tg_ui_rect(ui, 0, 0, TG_UI_W, BAR_H, 0, C_BAR);
    tg_ui_rect(ui, PAN_X, BAR_H, PAN_W, TG_UI_H - BAR_H, 0, C_PANEL);
    tg_ui_rect(ui, PAN_X, BAR_H, 2, TG_UI_H - BAR_H, 0, C_RULE);
    tg_ui_rect(ui, PAN_X + PAN_W - 2, BAR_H, 2, TG_UI_H - BAR_H, 0, C_RULE);
#endif
    tg_ui_text(ui, TG_FONT_TITLE, OX + 40, OY + (BAR_H - tg_ui_line_height(ui, TG_FONT_TITLE)) / 2, title, C_WHITE);
    tg_ui_text(ui, TG_FONT_SMALL, PAN_X + 60, OY + OH - 70, keys, C_GREY);
}

/* picture.c: brightness, contrast, colour. The page, and the bar over the live picture (channels --picture) */
int picture_page(tg_ui *ui, const page_env_t *env);
int picture_bar(const page_env_t *env);

#endif /* OPEN_OFDM_PAGES_H */

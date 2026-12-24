/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* What a page of the channel list's side menu is. How it looks: kit.h.
 *
 * A page is one function and one line in SIDE[] (channels.c):
 *     { "Picture", 0, picture_page },
 * It gets the list's own open screen, draws over all of it (kit_page clears it), takes the keys until it is left, and
 * leaves the screen open. To go on over the live picture it sets OFDM_OVER_ENV (paths.h) to the argument its bar has in
 * channels' main() ("--picture") and returns PAGE_WATCH. */
#ifndef OPEN_OFDM_PAGES_H
#define OPEN_OFDM_PAGES_H

#include <stdint.h>

#include "tg_contract.h"
#include "tg_open_ofdm_contract.h"
#include "tg_ui.h"
#include "kit.h"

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

/* picture.c: brightness, contrast, colour. The page, and the bar over the live picture (channels --picture) */
int picture_page(tg_ui *ui, const page_env_t *env);
int picture_bar(const page_env_t *env);

#endif /* OPEN_OFDM_PAGES_H */

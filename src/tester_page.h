/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* The page Tester Logs (tester_page.c): in the channel list, and alone from the mod's settings (channels --tester-page) */
#ifndef OPEN_OFDM_TESTER_PAGE_H
#define OPEN_OFDM_TESTER_PAGE_H
#include "pages.h"
int tester_page(tg_ui *ui, const page_env_t *env);
/* key=value into dev.conf at path, the other lines kept; 0, or -1 with the file as it was */
int tester_dev_put(const char *path, const char *key, int value);
#endif

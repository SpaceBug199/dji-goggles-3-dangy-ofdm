/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* trim.c: the panel's pixel clock, moved by parts per million so that the panel follows the camera (genlock.h).
 * From the Analog mod (NOTICE). One at a time opens, sets and closes (panel_clock.c); trim_own() alone may be called from a
 * signal handler. */
#ifndef OFDM_TRIM_H
#define OFDM_TRIM_H
#include "../gen/tg_open_ofdm_contract.h"
int  trim_open(void);           /* 0: the clock can be moved, and runs at its own rate; -1: not the PLL that is known, nothing to do;
                                 * -2: it is, and could not be reached. Nothing was touched then */
void trim_set(double ppm);      /* faster by that much than its own rate; ignored beyond TRIM_MOST, and while not open */
void trim_own(void);            /* its own rate; one register write, may be called from a crash handler */
void trim_close(void);          /* its own rate, and unmapped */
#define TRIM_MOST ((double)TG_CLOCK_MOST_PPM)
#endif

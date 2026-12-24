/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Who may move the panel's clock (trim.h) and when: the setting panel_follow. The panel's thread moves it, DJI's camera view
 * takes the panel away from another thread, a crash handler puts it back from any. All but panel_clock_crash() take one
 * lock, inside of which nothing else is taken. Tested on a computer: test/panel_clock_test.c. */
#ifndef OFDM_PANEL_CLOCK_H
#define OFDM_PANEL_CLOCK_H

/* The viewer starts. mark: a file that is there while the clock may be moved. One left by a viewer that was killed: the clock gets its
 * own rate again, whatever `on` says. Without that file and with `on` 0 the registers are never looked at. Never on the N3 */
void panel_clock_start(const char *mark, int on);
/* 1: just opened, the clock can be moved from now on (once); 0: it was before, or it cannot be. Tried once a viewer */
int  panel_clock_open(void);
int  panel_clock_is_open(void);
/* 0: not moved, it is at its own rate: somebody else has the panel (or had since the last call: begin again from 0), or a crash */
int  panel_clock_set(double ppm);
/* Its own rate at once, and it stays so until panel_clock_take(): DJI gets the panel */
void panel_clock_give(void);
void panel_clock_take(void);
/* Its own rate at once; it may be moved again */
void panel_clock_own(void);
/* The viewer ends: its own rate, and the mark is gone */
void panel_clock_end(void);
/* From a signal handler: its own rate, and nobody moves it any more. The mark stays: the next viewer looks again */
void panel_clock_crash(void);
#endif

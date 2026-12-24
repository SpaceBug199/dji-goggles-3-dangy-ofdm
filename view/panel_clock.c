/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "panel_clock.h"
#include "trim.h"
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

/* given: DJI has the panel; anew: it had, since the last panel_clock_set() */
static struct { pthread_mutex_t mu; char mark[300]; int on, open, given, anew, crashed; } P = { .mu = PTHREAD_MUTEX_INITIALIZER };

static int crashed(void) { return __atomic_load_n(&P.crashed, __ATOMIC_SEQ_CST); }

void panel_clock_start(const char *mark, int on) {
    pthread_mutex_lock(&P.mu);
    snprintf(P.mark, sizeof P.mark, "%s", mark);
    P.on = on && !TG_PANEL_FIXED;
    if (!TG_PANEL_FIXED && access(P.mark, F_OK) == 0) {
        if (trim_open() == 0) {
            trim_close();
            unlink(P.mark);
            fprintf(stderr, "open_ofdm: panel clock: the last viewer was killed, at its own rate again\n");
        } else fprintf(stderr, "open_ofdm: panel clock: the last viewer was killed, it may still be moved: restart the goggles\n");
    }
    pthread_mutex_unlock(&P.mu);
}

int panel_clock_open(void) {
    int r = 0;
    pthread_mutex_lock(&P.mu);
    if (P.on && !P.open && !crashed()) {
        P.on = 0;                                           /* once, whatever comes of it */
        if (trim_open() == 0) {
            /* Only for a SIGKILL, so it need not reach the flash: after a power cut the PLL is as it was anyway */
            const int fd = open(P.mark, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
            if (fd < 0) { perror("open_ofdm: panel clock: not moved, no mark"); trim_close(); }
            else { close(fd); P.open = r = 1; P.anew = 0; }
        }
    }
    pthread_mutex_unlock(&P.mu);
    return r;
}

int panel_clock_is_open(void) {
    pthread_mutex_lock(&P.mu);
    const int r = P.open;
    pthread_mutex_unlock(&P.mu);
    return r;
}

int panel_clock_set(double ppm) {
    pthread_mutex_lock(&P.mu);
    const int ok = P.open && !P.given && !P.anew && !crashed();
    P.anew = 0;
    if (ok) {
        trim_set(ppm);
        /* The handler sets the flag first, then the clock: if its clock came before this one, the flag is seen here */
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        if (crashed()) trim_own();
    }
    pthread_mutex_unlock(&P.mu);
    return ok;
}

static void own(int given) {
    pthread_mutex_lock(&P.mu);
    if (P.open) trim_own();
    P.given |= given;
    P.anew = 1;
    pthread_mutex_unlock(&P.mu);
}
void panel_clock_give(void) { own(1); }
void panel_clock_own(void) { own(0); }

void panel_clock_take(void) {
    pthread_mutex_lock(&P.mu);
    P.given = 0;
    pthread_mutex_unlock(&P.mu);
}

void panel_clock_end(void) {
    pthread_mutex_lock(&P.mu);
    if (P.open) { trim_close(); if (!crashed()) unlink(P.mark); }
    P.open = P.on = 0;
    pthread_mutex_unlock(&P.mu);
}

void panel_clock_crash(void) {
    __atomic_store_n(&P.crashed, 1, __ATOMIC_SEQ_CST);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    trim_own();
}

/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Manual display timing over live video. The menu enables the gesture, never a pending panel restart. */
#ifndef OFDM_DISPLAY_SYNC_H
#define OFDM_DISPLAY_SYNC_H

#include "genlock.h"
#include "panel_first.h"

#define SYNC_HOLD_US   2000000u
#define SYNC_EXPIRE_US 6000000u
typedef struct { uint64_t down; int warned, ready; } sync_key_t;
enum { SYNC_NONE, SYNC_PICTURE, SYNC_WARN, SYNC_RELEASE, SYNC_REQUEST, SYNC_CANCEL };

/* EV_KEY press/release, or -1 on a timer. A lost release must never restart the panel. */
static inline int sync_key(sync_key_t *k, int value, uint64_t now) {
    if (value == 1) { *k = (sync_key_t){ .down = now }; return SYNC_NONE; }
    if (!k->down) return SYNC_NONE;
    const uint64_t held = now - k->down;
    if (held > SYNC_EXPIRE_US) { k->down = 0; return SYNC_CANCEL; }
    if (value == 0) {
        k->down = 0;
        if (held >= SYNC_HOLD_US && k->warned) return SYNC_REQUEST;
        return k->warned ? SYNC_CANCEL : SYNC_PICTURE;
    }
    if (!k->warned && held >= 500000u) { k->warned = 1; return SYNC_WARN; }
    if (!k->ready && held >= SYNC_HOLD_US) { k->ready = 1; return SYNC_RELEASE; }
    return SYNC_NONE;
}

/* A confirmed hold permits a bench camera without a DISARMED OSD. Never change the automatic ground state. */
static inline const char *sync_blocked(const genlock_t *g, const beam_t *b, int ground, int armed, int rec,
                                       uint64_t now, uint64_t request) {
    if (ground == 0 || armed == 1) return "RESYNC BLOCKED - ARMED";
    if (rec == REC_RUNS || rec == REC_WAITS) return "STOP DJI RECORDING FIRST";
    if (now - request > 250000u || g->t0 > (double)request) return "RESYNC EXPIRED";
    if (g->off || g->strays || g->away || g->wrong || g->would <= 0.0 || g->h <= 0 || g->v <= 0 ||
        g->m < (g->known ? GL_AGAIN : GL_FIRST) || b->steady < BEAM_STEADY)
        return "SYNC NOT READY";
    return NULL;
}

/* Same sign and wrap as slack= in the log. A free-running display has no fixed offset. */
static inline void sync_text(char *out, size_t n, const genlock_t *g, const beam_t *b) {
    if (!g->set || !g->m || g->wrong || g->away || g->strays || b->own <= 0.0 || b->steady < BEAM_STEADY) {
        snprintf(out, n, "SYNC --");
        return;
    }
    const long tenths = lround(gl_slack(g, b) / 100.0);
    snprintf(out, n, "SYNC %+.1f MS", tenths * 0.1);
}
#endif

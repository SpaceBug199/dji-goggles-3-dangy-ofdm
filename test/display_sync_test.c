/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* cc -O2 -Iview test/display_sync_test.c -lm -o t && ./t */
#include <assert.h>
#include "display_sync.h"

static void gesture(void) {
    sync_key_t k = { 0 };
    const uint64_t t = 5000000;
    assert(sync_key(&k, 0, t) == SYNC_NONE);
    assert(sync_key(&k, 1, t) == SYNC_NONE);
    assert(sync_key(&k, 0, t + 200000) == SYNC_PICTURE);
    sync_key(&k, 1, t);
    assert(sync_key(&k, -1, t + 600000) == SYNC_WARN);
    assert(sync_key(&k, 0, t + SYNC_HOLD_US - 1) == SYNC_CANCEL);
    sync_key(&k, 1, t);
    assert(sync_key(&k, -1, t + 600000) == SYNC_WARN);
    assert(sync_key(&k, -1, t + SYNC_HOLD_US) == SYNC_RELEASE);
    assert(sync_key(&k, -1, t + SYNC_HOLD_US + 100000) == SYNC_NONE);
    assert(sync_key(&k, 0, t + SYNC_HOLD_US + 200000) == SYNC_REQUEST);
    assert(sync_key(&k, 0, t + SYNC_HOLD_US + 300000) == SYNC_NONE);
    sync_key(&k, 1, t);
    sync_key(&k, -1, t + 600000);
    assert(sync_key(&k, -1, t + SYNC_EXPIRE_US + 1) == SYNC_CANCEL);
    assert(sync_key(&k, 0, t + SYNC_EXPIRE_US + 2) == SYNC_NONE);
}

int main(void) {
    gesture();
    /* A recovered 60 Hz signal with no DISARMED element and a 10.3 ms phase error. */
    const uint64_t now = 120000000, request = now - 50000;
    genlock_t g = { .T0 = 16667, .m = GL_SECONDS, .known = 1, .set = 1, .h = 3191, .v = 1241,
                    .req = 5240, .would = 5240 };
    beam_t b = { .own = g.T0, .steady = BEAM_STEADY, .at = gl_sync(&g) + 10300 };
    char text[24];
    sync_text(text, sizeof text, &g, &b);
    assert(!strcmp(text, "SYNC +10.3 MS"));
    for (int i = 0; i < GL_BAD; i++) gl_watch(&g, &b);
    assert(gl_panel(&g, &b, 1, -1, now) == GL_HELD);
    assert(!sync_blocked(&g, &b, -1, -1, REC_OFF, now, request));
    assert(!sync_blocked(&g, &b, 1, 0, REC_CELLS, now, request));
    assert(sync_blocked(&g, &b, 0, -1, REC_OFF, now, request));
    assert(sync_blocked(&g, &b, -1, 1, REC_OFF, now, request));
    assert(sync_blocked(&g, &b, -1, -1, REC_RUNS, now, request));
    assert(sync_blocked(&g, &b, 1, 0, REC_WAITS, now, request));
    assert(sync_blocked(&g, &b, 1, 0, REC_OFF, now, now - 1000000));
    b.at = gl_sync(&g) - 420;
    sync_text(text, sizeof text, &g, &b);
    assert(!strcmp(text, "SYNC -0.4 MS"));
    b.steady = 0;
    assert(sync_blocked(&g, &b, 1, 0, REC_OFF, now, request));
    sync_text(text, sizeof text, &g, &b);
    assert(!strcmp(text, "SYNC --"));
    b.steady = BEAM_STEADY;
    b.own = 0;
    sync_text(text, sizeof text, &g, &b);
    assert(!strcmp(text, "SYNC --"));
    g.m = 0;
    assert(sync_blocked(&g, &b, 1, 0, REC_OFF, now, request));
    puts("display_sync: ok");
}

/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Host test for venc_omx.c against an OpenMAX component of the test's own: the order of the standard's calls, pictures in
 * the right place of the buffers, sets that come alone, pictures in pieces; one that refuses, goes silent, reports an
 * error or answers in other structures ends the attempt, and is always given back. It says nothing about DJI's.
 * cc -O2 -D_GNU_SOURCE -Iview -Itest/host -o t test/venc_omx_test.c view/mov_write.c -lm -lpthread */
#define WAIT_MS 300
#include "../view/venc_omx.c"
#include "h264_pcm.h"
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d (%d): %s\n", __LINE__, M.bad, #c); fails++; } } while (0)
const venc_hal_t *venc_hal(int ienc, const char **why) { (void)ienc; *why = "none here"; return NULL; }

enum { W = 176, H = 90, STRIDE = 1024, SLICE = 96 };
enum { GOOD, PIECES, EXTRA, NO_FLAGS, NO_INIT, NO_HANDLE, SMALL, NO_SIZE, NO_IDLE, NO_BUFFER, OTHER_APP, SILENT, ERROR, LOSES, BADS };
static struct {
    int bad, inits, handles, state, asked, bufs, wrong;
    omx_comp_t c;
    omx_calls_t calls;
    void *app;
    omx_port_t port[2];
    omx_buf_t *in[64], *out[64];
    int n_in, n_out, seen, stop, sets;
    unsigned since, idr;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    pthread_t th;
    uint64_t sum[64];
} M;

static uint64_t sum_of(const uint8_t *y, const uint8_t *uv, int stride) {
    uint64_t h = 5;
    for (int l = 0; l < H; l++) for (int x = 0; x < W; x++) h = h * 31 + y[l * stride + x];
    for (int l = 0; l < H / 2; l++) for (int x = 0; x < W; x++) h = h * 31 + uv[l * stride + x];
    return h;
}
static omx_buf_t *pop(omx_buf_t **q, int *n) {                 /* waits; NULL at the end */
    pthread_mutex_lock(&M.mu);
    while (!*n && !M.stop) pthread_cond_wait(&M.cv, &M.mu);
    omx_buf_t *b = M.stop ? NULL : q[0];
    if (b) memmove(q, q + 1, (size_t)--*n * sizeof *q);
    pthread_mutex_unlock(&M.mu);
    return b;
}
static int give(const uint8_t *p, size_t n, uint32_t flags) {
    omx_buf_t *o = pop(M.out, &M.n_out);
    if (!o) return -1;
    if (n > o->room) { M.wrong++; n = o->room; }
    memcpy(o->data, p, n);
    if (flags & OMX_FLAG_EXTRA) {                              /* the sets behind the picture, after another kind of extra data */
        uint8_t sets[256], *at = o->data + ((n + 3) & ~(size_t)3);
        const uint32_t k = (uint32_t)h264_sets(sets, W, H), other[6] = { 24, 1, 1, 0x7f000002u, 4, 0x07010000u };
        const uint32_t x[5] = { (20 + k + 3) & ~3u, 1, 1, 0x7f000001u, k }, end[5] = { 20, 1, 1, 0, 0 };
        memcpy(at, other, 24); memcpy(at + 24, x, 20); memcpy(at + 44, sets, k); memcpy(at + 24 + x[0], end, 20);
    }
    o->filled = (uint32_t)n; o->offset = 0; o->flags = M.bad == NO_FLAGS ? flags & (OMX_FLAG_EOS | OMX_FLAG_CONFIG) : flags;
    M.calls.filled(&M.c, M.app, o);
    return 0;
}
static void *work(void *a) {
    (void)a;
    uint8_t *u = malloc(h264_room(W, H));
    for (omx_buf_t *b; (b = pop(M.in, &M.n_in));) {
        if (b->flags & OMX_FLAG_EOS) {
            M.calls.emptied(&M.c, M.app, b);
            give(u, 0, OMX_FLAG_EOS);
            M.calls.event(&M.c, M.app, OMX_EV_FLAG, 1, OMX_FLAG_EOS, NULL);
            continue;
        }
        if (M.bad == SILENT) continue;                         /* keeps it for ever */
        if (M.bad == ERROR && M.seen == 3) { M.calls.event(&M.c, M.app, OMX_EV_ERROR, 0x80001009u, 0, NULL); continue; }
        if (!M.sets++ && M.bad != EXTRA) { const size_t n = h264_sets(u, W, H); if (give(u, n, OMX_FLAG_CONFIG | OMX_FLAG_ENDOFFRAME)) break; }
        if (b->filled != STRIDE * SLICE * 3 / 2) M.wrong++;
        M.sum[M.seen & 63] = sum_of(b->data, b->data + STRIDE * SLICE, STRIDE);
        const size_t n = h264_whole(u, b->data, b->data + STRIDE * SLICE, STRIDE, W, H, M.idr++);
        M.seen++;
        M.calls.emptied(&M.c, M.app, b);
        if (M.bad == LOSES && M.seen == 5) continue;
        if (M.bad == PIECES) { if (give(u, n / 3, 0) || give(u + n / 3, n - n / 3, OMX_FLAG_ENDOFFRAME)) break; }
        else if (give(u, n, OMX_FLAG_ENDOFFRAME | OMX_FLAG_SYNC | (M.bad == EXTRA && M.seen == 1 ? OMX_FLAG_EXTRA : 0))) break;
    }
    free(u);
    return NULL;
}

static void settle(void) {                                     /* a state is there once its buffers are */
    const int want = M.asked, full = (int)(M.port[0].count + M.port[1].count);
    if (want < 0 || (want == OMX_ST_IDLE && M.state == OMX_ST_LOADED && M.bufs < full) || (want == OMX_ST_LOADED && M.bufs)) return;
    if (M.bad == NO_IDLE && want == OMX_ST_IDLE) return;
    if (want == OMX_ST_EXECUTING) { M.stop = 0; pthread_create(&M.th, NULL, work, NULL); }
    if (want == OMX_ST_IDLE && M.state == OMX_ST_EXECUTING) {
        pthread_mutex_lock(&M.mu); M.stop = 1; pthread_cond_broadcast(&M.cv); pthread_mutex_unlock(&M.mu);
        pthread_join(M.th, NULL);
    }
    M.state = want; M.asked = -1;
    M.calls.event(&M.c, M.app, OMX_EV_DONE, OMX_CMD_STATE, (uint32_t)want, NULL);
}
static int32_t c_command(void *c, uint32_t cmd, uint32_t st, void *d) {
    (void)c; (void)d;
    if (cmd != OMX_CMD_STATE || (st == OMX_ST_EXECUTING && M.state != OMX_ST_IDLE)) { M.wrong++; return -1; }
    M.asked = (int)st;
    settle();
    return 0;
}
static int32_t c_get(void *c, uint32_t ix, void *p) {
    (void)c;
    if (ix == OMX_IX_PORT) {
        omx_port_t *q = p;
        if (q->size != sizeof *q || q->version != OMX_VERSION || q->port > 1) { M.wrong++; return -1; }
        *q = M.port[q->port];
        return 0;
    }
    return ix == OMX_IX_AVC ? 0 : -1;
}
static int32_t c_set(void *c, uint32_t ix, void *p) {
    (void)c;
    if (ix != OMX_IX_PORT) return ix == OMX_IX_AVC && ((omx_avc_t *)p)->b_frames ? -1 : 0;
    omx_port_t *q = p;
    if (M.bad == NO_SIZE) return -1;
    const uint32_t bytes = q->bytes;
    if (!q->port && (q->v.color != OMX_COLOR_NV12 || q->v.stride != STRIDE)) M.wrong++;
    M.port[q->port] = *q;
    if (!q->port) { M.port[0].v.slice = SLICE; if (bytes < STRIDE * SLICE * 3 / 2) M.port[0].bytes = STRIDE * SLICE * 3 / 2; }
    return 0;
}
static int32_t c_alloc(void *c, omx_buf_t **b, uint32_t port, void *app, uint32_t bytes) {
    (void)c;
    if (M.bad == NO_BUFFER && M.bufs == 3) return (int32_t)0x80001000u;
    *b = calloc(1, sizeof **b);
    **b = (omx_buf_t){ .size = sizeof **b, .version = OMX_VERSION, .data = calloc(1, bytes), .room = bytes, .app = M.bad == OTHER_APP ? NULL : app, .in_port = port };
    M.bufs++;
    settle();
    return 0;
}
static int32_t c_free(void *c, uint32_t port, omx_buf_t *b) { (void)c; (void)port; free(b->data); free(b); M.bufs--; settle(); return 0; }
static int32_t queue(omx_buf_t **q, int *n, omx_buf_t *b) {
    if (M.state != OMX_ST_EXECUTING) { M.wrong++; return -1; }
    pthread_mutex_lock(&M.mu);
    q[(*n)++] = b;
    pthread_cond_broadcast(&M.cv);
    pthread_mutex_unlock(&M.mu);
    return 0;
}
static int32_t c_empty(void *c, omx_buf_t *b) { (void)c; return queue(M.in, &M.n_in, b); }
static int32_t c_fill(void *c, omx_buf_t *b) { (void)c; return queue(M.out, &M.n_out, b); }

static int32_t m_init(void) { if (M.bad == NO_INIT) return -1; M.inits++; return 0; }
static int32_t m_deinit(void) { M.inits--; return 0; }
static int32_t m_handle(void **h, char *name, void *app, omx_calls_t *calls) {
    if (M.bad == NO_HANDLE || strcmp(name, VENC_OMX_NAME)) return (int32_t)0x80001003u;
    M.c = (omx_comp_t){ .size = M.bad == SMALL ? 40 : sizeof(omx_comp_t) + 24, .version = OMX_VERSION, .command = c_command, .get = c_get, .set = c_set,
                        .alloc = c_alloc, .free = c_free, .empty = c_empty, .fill = c_fill };
    M.app = app; M.calls = *calls; M.handles++; M.state = OMX_ST_LOADED; M.asked = -1;
    for (uint32_t p = 0; p < 2; p++)
        M.port[p] = (omx_port_t){ .size = sizeof(omx_port_t), .version = OMX_VERSION, .port = p, .dir = p, .count = p ? 4 : 3, .count_min = 2, .bytes = 4096, .domain = 1 };
    *h = &M.c;
    return 0;
}
static int32_t m_free(void *h) { (void)h; if (M.bufs || M.state != OMX_ST_LOADED) M.wrong += M.bad != NO_IDLE; M.handles--; return 0; }
static const omx_core_t CORE = { m_init, m_deinit, m_handle, m_free };

static int g_whole, g_got;
static int taken(void *u, const uint8_t *p, size_t n) { (void)u; g_got++; if (mov_avc_key(p, n) == 1) g_whole++; return 0; }

/* n pictures through a component of that kind; returns whether all went well */
static int go_through(int bad, int n, uint64_t *sums) {
    memset(&M, 0, sizeof M);
    M.bad = bad;
    pthread_mutex_init(&M.mu, NULL); pthread_cond_init(&M.cv, NULL);
    g_whole = g_got = 0;
    void *e = NULL;
    const char *why = NULL;
    const venc_cfg_t c = { .w = W, .h = H, .rate_1000 = 60000, .bitrate = 6000000, .gop = 60, .out = taken };
    int r = venc_omx.open(&e, &c, &why);
    static uint8_t y[W * H * 3 / 2];
    for (int k = 0; !r && k < n; k++) {
        for (size_t i = 0; i < sizeof y; i++) y[i] = (uint8_t)(i * 7u + (size_t)k * 13u + (i >> 9));
        if (sums) sums[k] = sum_of(y, y + W * H, W);
        r = venc_omx.picture(e, y, y + W * H, W, &why);
    }
    if (!r) r = venc_omx.finish(e, &why);
    venc_omx.close(e);
    CHECK(!M.inits && !M.handles && !M.bufs && !M.wrong);      /* whatever happened */
    CHECK(!r == !why);
    if (r && venc_omx_talk) printf("%d: %s\n", bad, why);
    return !r;
}

int main(int argc, char **argv) {
    (void)argv;
    venc_omx_talk = argc > 1;
    venc_omx_core = &CORE;
    uint64_t sums[40];
    for (int b = GOOD; b <= NO_FLAGS; b++) {
        CHECK(go_through(b, 40, sums));
        CHECK(g_whole == 40 && M.seen == 40 && !memcmp(sums, M.sum, sizeof sums));
    }
    CHECK(go_through(GOOD, 1, NULL) && g_whole == 1);
    if (!venc_omx_talk && !freopen("/dev/null", "w", stderr)) return 2;
    for (int b = NO_FLAGS + 1; b < BADS; b++) CHECK(!go_through(b, 40, NULL));
    printf("%s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}

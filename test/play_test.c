/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* The player's reader (play.c): parts as one, the picture nearest to a time, steps to both sides, damage in the middle, and
 * times that go on however fast it plays. The screen is not touched.
 *   cc -O1 -std=gnu11 -D_GNU_SOURCE -Iview -I. -Igen -Itest/host -I<tinkerglass>/device/sdk -o t test/play_test.c view/upscale.c view/ofdm_blocks.c view/ofdm_tables.c view/ofdm_conceal.c view/settings.c -lm -lpthread */
#include <unistd.h>
#include <fcntl.h>
#if !defined(__linux__)
static int pipe2_(int p[2], int f) { (void)f; return pipe(p); }
#define pipe2 pipe2_
#endif
#include "../view/play.c"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
int screen_claims_ok;
int screen_open(int w, int h, int (*wait)(void)) { (void)w; (void)h; (void)wait; return -1; }
screen_buf_t *screen_get(void) { return NULL; }
int screen_push(screen_buf_t *b) { (void)b; return 0; }
void screen_close(void) { }

static char g_dir[200];
static const ofdm_mode_t *M = &OFDM_MODE_720P60;
#define N 300
static uint64_t t_of(int k) { return 7000000u + (uint64_t)k * 16683u + (uint64_t)(k % 3) * 900u + (k >= 200 ? 3000000u : 0u); }   /* 3 s without a signal */
static void make(int number, int split) {
    static uint8_t rec[1 << 20], c[OFDM_MAX_STREAM + 64];
    char p[300];
    FILE *f = NULL;
    for (int k = 0; k < N; k++) {
        if (k == 0 || k == split) { if (f) fclose(f); cells_part_name(p, sizeof p, g_dir, number, k ? 2 : 1); f = fopen(p, "wb"); }
        const uint32_t n = cells_put(rec, M, c, ofdm_mode_stream(M), NULL, 0, 0, 0, (uint32_t)k, t_of(k), 0, NULL);
        CHECK(f && fwrite(rec, 1, n, f) == n);
    }
    if (f) fclose(f);
}
static void finds(const src_t *s, int from_gap, int to_gap) {
    cells_rec_t h;
    for (int k = 0; k < N; k++) {
        if (k >= from_gap && k <= to_gap) continue;
        CHECK(src_seek(s, t_of(k) - t_of(0), &h) != UINT64_MAX);
        CHECK(llabs((long long)h.t_us - (long long)t_of(k)) < 6000);
    }
    CHECK(src_seek(s, 0, &h) != UINT64_MAX && h.t_us == t_of(0));
    CHECK(src_seek(s, 1000000000u, &h) != UINT64_MAX && h.t_us == t_of(N - 1));
    CHECK(src_seek(s, t_of(199) - t_of(0) + 1500000u, &h) != UINT64_MAX && h.t_us == t_of(199));       /* in the hole: the one before it */
}
int main(void) {
    snprintf(g_dir, sizeof g_dir, "/tmp/play_testXXXXXX");
    CHECK(mkdtemp(g_dir) != NULL);
    char p[300], q[300];
    src_t s;
    cells_rec_t h;
    cells_part_name(p, sizeof p, g_dir, 5, 1); cells_part_name(q, sizeof q, g_dir, 5, 2);
    make(5, 170);
    CHECK(src_open(&s, g_dir, 5) == 0 && s.n == 2 && s.t0 == t_of(0) && s.t1 == t_of(N - 1));
    finds(&s, 1, 0);
    uint64_t at = 0;                                            /* through all of it and back, over the parts */
    for (int k = 0; k < N; k++) { at = rec_find(&s, at, 1, &h); CHECK(at != UINT64_MAX && h.seq == (uint32_t)k); at += h.size; }
    CHECK(rec_find(&s, at, 1, &h) == UINT64_MAX);
    for (int k = N - 1; k >= 0; k--) { at = rec_find(&s, at, -1, &h); CHECK(at != UINT64_MAX && h.seq == (uint32_t)k); }
    CHECK(rec_find(&s, at, -1, &h) == UINT64_MAX);
    const uint32_t size = h.size;
    static uint8_t rec[CELLS_REC_MAX];
    CHECK(rec_read(&s, 0, rec) == 0 && rec_read(&s, 4096, rec) < 0);
    src_close(&s);

    /* pictures 60 to 64 overwritten, and the end cut off in the middle of a picture */
    const int fd = open(p, O_WRONLY);
    static uint8_t bad[1 << 20];
    memset(bad, 0x5a, sizeof bad);
    CHECK(fd >= 0 && pwrite(fd, bad, 5u * size, (off_t)60 * size) == (ssize_t)(5u * size));
    close(fd);
    CHECK(truncate(q, (off_t)130 * size - 5000) == 0);
    CHECK(src_open(&s, g_dir, 5) == 0 && s.t1 == t_of(N - 2));
    CHECK(rec_find(&s, (uint64_t)60 * size, 1, &h) == (uint64_t)65 * size);
    CHECK(rec_find(&s, (uint64_t)65 * size, -1, &h) == (uint64_t)59 * size);
    for (int k = 0; k < N - 1; k++) if (k < 60 || k > 64) CHECK(src_seek(&s, t_of(k) - t_of(0), &h) != UINT64_MAX && llabs((long long)h.t_us - (long long)t_of(k)) < 6000);
    src_close(&s);

    CHECK(truncate(p, 0) == 0 && src_open(&s, g_dir, 5) < 0);   /* nothing in it */
    CHECK(src_open(&s, g_dir, 6) < 0);
    play_t w = { .speed = 50, .base_us = 1000000, .base_t = 5000000 };
    CHECK(due(&w, 5100000) == 1200000 && due(&w, 4000000) == 1000000);
    w.speed = 400;
    CHECK(due(&w, 5100000) == 1025000);
    unlink(p); unlink(q); rmdir(g_dir);
    printf(fails ? "%d FAILED\n" : "play_test: ok\n", fails);
    return fails != 0;
}

/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* The picture's look (view/look.h): Natural changes nothing, the fast ways equal the plain ones, and the pictures of every way
 * through view/picstream.h (native, stretched, in strips, one or two threads, with broken blocks replaced and with OSD) are those
 * without a look, looked at afterwards; the settings that lead there.
 *   cc -O2 -ffast-math -std=gnu11 -Wall -Wextra -D_GNU_SOURCE -Iview -Igen -o t test/look_test.c view/settings.c view/ofdm_blocks.c view/ofdm_tables.c view/upscale.c view/ofdm_conceal.c -lm -lpthread
 * As the Goggles N3: with -DLOOK_N3=1 too. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(__APPLE__)
#include <pthread.h>
#define pthread_setname_np(thread, name) pthread_setname_np(name)
#endif
#include "picstream.h"
#include "settings.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static look_t built(int b, int c, int s, int g, int w) {
    const look_set_t v = { { b, c, s, g, w } };
    look_t l;
    look_build(&l, &v);
    return l;
}

static const look_set_t RECEIVED = { { 0, 100, 100, 100, 0 } };

static void tables(void) {
    look_t l;
    memset(&l, 0xa5, sizeof l);
    look_build(&l, &RECEIVED);
    CHECK(!l.on && !l.luma && !l.colour && l.gain == 128 && !l.off[0] && !l.off[1]);
    for (int i = 0; i < 256; i++) CHECK(l.y[i] == i);
    uint8_t uv[512];
    for (int i = 0; i < 512; i++) uv[i] = (uint8_t)(i / 2);
    look_colour(&l, uv, 512);                                   /* even if it were run */
    for (int i = 0; i < 512; i++) CHECK(uv[i] == i / 2);
    for (int i = LOOK_NATURAL + 1; i < LOOK_CUSTOM; i++) { look_build(&l, &LOOK_PRESET[i]); CHECK(l.on); }
    look_build(&l, &LOOK_PRESET[LOOK_NATURAL]);                 /* as received, on the N3 less colour and open shadows */
    CHECK(l.on == LOOK_N3);
    if (LOOK_N3) CHECK(l.y[0] == 8 && l.y[32] > 32 + 15 && l.y[255] == 255 && l.gain == 102 && !l.off[0] && !l.off[1]);

    int n = 0;
    for (int b = -40; b <= 40; b += 8) for (int c = 50; c <= 150; c += 10) for (int g = 60; g <= 160; g += 10) {
        l = built(b, c, 100, g, 0);
        int rises = 1;
        for (int i = 1; i < 256; i++) rises &= l.y[i] >= l.y[i - 1];
        CHECK(rises && !l.colour);
        n++;
    }
    CHECK(n == 11 * 11 * 11);
    l = built(40, 150, 100, 100, 0);  CHECK(l.y[255] == 255 && l.y[0] == 0 && l.y[128] == 168);
    l = built(-40, 150, 100, 100, 0); CHECK(l.y[0] == 0 && l.y[128] == 88);
    l = built(0, 100, 100, 60, 0);    CHECK(l.y[0] == 0 && l.y[255] == 255 && l.y[40] > 70);
    l = built(0, 100, 100, 160, 0);   CHECK(l.y[0] == 0 && l.y[255] == 255 && l.y[40] < 20);
    /* out of range counts as the end of it */
    const look_t far = built(900, 999, 999, 999, 99), end = built(40, 150, 200, 160, 10);
    CHECK(!memcmp(far.y, end.y, 256) && far.gain == end.gain && far.off[0] == end.off[0]);
    /* grey stays grey, without saturation all of it is; warmth pulls blue down and red up */
    uint8_t p[2] = { 128, 128 }, q[4] = { 10, 250, 90, 128 };
    l = built(0, 100, 200, 100, 0); look_colour(&l, p, 2); CHECK(p[0] == 128 && p[1] == 128 && !l.luma);
    l = built(0, 100, 0, 100, 0);   look_colour(&l, q, 4); CHECK(q[0] == 128 && q[1] == 128 && q[2] == 128 && q[3] == 128);
    l = built(0, 100, 0, 100, 5);   look_colour(&l, q, 4); CHECK(q[0] == 118 && q[1] == 138 && q[2] == 118 && q[3] == 138);
}

/* NEON (where there is) against the plain ways: every byte, every place in a line, odd ends, nothing beyond */
static void fast(void) {
    enum { W = 1440 + 96 };
    static uint8_t a[W * 12], b[W * 12];
    unsigned seed = 7;
    int n = 0;
    for (int s = 0; s <= 200; s += 10) for (int w = -10; w <= 10; w += 5) for (int k = 0; k < 4; k++) {
        const look_t l = built(k * 26 - 40, 50 + s / 2, s, 60 + s / 2, w);
        static const int WIDTH[] = { 720, 960, 1440, 718, 962, 34, 14 };
        const int width = WIDTH[n++ % 7];
        for (size_t i = 0; i < sizeof a; i++) { seed = seed * 1664525u + 1013904223u; a[i] = i < W ? (uint8_t)(i * 7) : (uint8_t)(seed >> 16); }
        for (int i = 0; i < 512; i++) a[W * 8 + i] = (uint8_t)(i / 2);      /* each value as Cb and as Cr */
        memcpy(b, a, sizeof a);
        look_rows(&l, a, a + W * 8, W, width, 8);
        if (l.luma) for (int i = 0; i < 8; i++) look_luma_c(&l, b + W * i, width);
        if (l.colour) for (int i = 8; i < 12; i++) look_colour_c(&l, b + W * i, width);
        CHECK(!memcmp(a, b, sizeof a));
    }
}

static void words(void) {
    unsigned seed = 5;
    for (int k = 0; k < 2000; k++) {
        look_set_t s, t;
        for (int i = 0; i < LOOK_VALUES; i++) { seed = seed * 1664525u + 1013904223u; s.v[i] = LOOK_FIELD[i].min + (int)((seed >> 12) % (unsigned)(LOOK_FIELD[i].max - LOOK_FIELD[i].min + 1)); }
        CHECK(look_pack(&s) != 0);
        t = look_unpack(look_pack(&s));
        CHECK(!memcmp(&s, &t, sizeof s));
        char text[256];
        CHECK(look_format(&s, text, sizeof text) > 0);
        look_parse(text, &t);
        CHECK(!memcmp(&s, &t, sizeof s));
    }
    look_set_t s;
    look_parse(NULL, &s);
    CHECK(!memcmp(&s, &RECEIVED, sizeof s));
    look_parse("contrast=\nbrightness=x\ngamma=9999999999999\nsaturation=-5\nwarmth=3\r\n", &s);
    CHECK(s.v[LOOK_CONTRAST] == 100 && s.v[LOOK_BRIGHTNESS] == 0 && s.v[LOOK_GAMMA] == 160 && s.v[LOOK_SATURATION] == 0 && s.v[LOOK_WARMTH] == 3);
    char tiny[20];
    CHECK(look_format(&s, tiny, sizeof tiny) < 0);
}

/* ---- the ways through picstream.h ---- */
enum { ST = 2048, FRAME = ST * 1090 * 3 / 2, UVAT = ST * 1090 };
static int g_osd;
static int over(void *ctx, uint8_t *y, int stride, int top, int n) {
    (void)ctx;
    if (!g_osd || top / n % 5 != 2) return 0;
    if (y) for (int l = 0; l < n; l++) memset(y + l * stride + 200, 201, 300);
    return 1;
}
static uint8_t *g_to;
static uint8_t g_src[ST * 1080], g_src_uv[ST * 540];
static int strip(void *ctx, int w, int from, int to, int dw, int d0, int d1) {
    (void)ctx;
    nv12_upscale(g_src + (size_t)from * ST, g_src_uv + (size_t)(from / 2) * ST, ST, w, to - from, g_to + (size_t)d0 * ST, g_to + UVAT + (size_t)(d0 / 2) * ST, ST, dw, d1 - d0);
    return 0;
}

/* A flat scene that moves a little, with single blocks broken and doubted, for Hide to work on */
static void scene(const ofdm_mode_t *m, unsigned k, uint8_t *c) {
    const size_t n = ofdm_mode_stream(m), rc = ofdm_mode_row_cells(m);
    memset(c, 0, n);
    unsigned s = k * 7919u + 1u;
    for (int r = 0; r < m->rows; r++) for (size_t i = 0; i < rc; i++) {
        s = s * 1664525u + 1013904223u;
        c[(size_t)r * rc + i] = (uint8_t)((i % 11 == 0 ? 3 + r % 5 : 0) + ((s >> 16) % 97 == 0 ? (s >> 24) & 15 : 0));
        if ((s >> 20) % 41 == 0) c[(size_t)r * rc + i] = (uint8_t)(((s >> 8) & 15) | OFDM_DOUBT_SIGN);
    }
}

static int one(pic_job_t *j, const ofdm_mode_t *m, uint8_t *cells, unsigned k, uint8_t *y, int fill) {
    static pic_slot_t s;
    memset(&s, 0, sizeof s);
    s.cells = cells; s.mode = m; s.n_cells = ofdm_mode_stream(m);
    s.word = (uint32_t)m->rows | PS_DONE;
    s.t_begin = 1000000u + k * 16667u;
    memset(y, 9, FRAME);
    g_to = y;
    return pic_job_run(j, &s, y, y + UVAT, ST, fill);
}

static void ways(void) {
    static uint8_t cells[OFDM_MAX_STREAM], raw[FRAME], got[FRAME], want[FRAME];
    uint32_t hidden = 0;
    int pictures = 0;
    for (int i = 0; i < OFDM_NUM_MODES; i++) for (int way = 0; way < 16; way++) {
        const ofdm_mode_t *m = OFDM_MODES[i];
        const int hide = way & 1, helper = way >> 1 & 1, kind = way >> 2;     /* native, 16:9, camera's shape, strips */
        const int fill = kind == 0 ? 0 : kind == 2 ? 1440 : 1920;
        if ((fill && (m->w >= fill || !bands_ok(m))) || (kind == 3 && helper)) continue;
        if (hide && helper) continue;           /* what Hide does then depends on which thread was first: nothing to compare */
        const look_t l = built(6, 115, 140, 75, -4), none = built(0, 100, 100, 100, 0);
        pic_job_t plain, look;
        pic_job_start(&plain, 0);
        pic_job_start(&look, helper);
        ofdm_conceal_t cp, cl;
        CHECK(ofdm_conceal_init(&cp) == 0 && ofdm_conceal_init(&cl) == 0);
        if (hide) { plain.conceal = &cp; look.conceal = &cl; }
        look.look = &l;
        look.over = over;
        const pic_hw_t hw = { .y = g_src, .uv = g_src_uv, .stride = ST, .strips = 9, .run = strip };
        if (kind == 3) look.hw = &hw;
        for (unsigned k = 0; k < 4; k++) {
            scene(m, k, cells);
            g_osd = k > 1;
            CHECK(one(&plain, m, cells, k, raw, 0));                    /* as received, broken blocks replaced */
            CHECK(one(&look, m, cells, k, got, fill));
            /* the look by the plain ways over that, then stretched, then the OSD */
            for (int r = 0; r < m->h; r++) look_luma_c(&l, raw + (size_t)r * ST, m->w);
            for (int r = 0; r < m->h / 2; r++) look_colour_c(&l, raw + UVAT + (size_t)r * ST, m->w);
            memset(want, 9, FRAME);
            const int lh = fill ? band_lines(m) : 8;
            for (int r = 0; r < m->rows; r++) {
                const uint8_t *sy = raw + (size_t)(8 * r) * ST, *su = raw + UVAT + (size_t)(4 * r) * ST;
                uint8_t *dy = want + (size_t)(lh * r) * ST, *du = want + UVAT + (size_t)(lh / 2 * r) * ST;
                if (fill) nv12_upscale(sy, su, ST, m->w, 8, dy, du, ST, fill, lh);
                else {
                    for (int q = 0; q < 8; q++) memcpy(dy + q * ST, sy + q * ST, (size_t)m->w);
                    for (int q = 0; q < 4; q++) memcpy(du + q * ST, su + q * ST, (size_t)m->w);
                }
                over(NULL, dy, ST, r * lh, lh);
            }
            const int same = !memcmp(got, want, FRAME);
            if (!same) printf("mode %d way %d picture %u\n", i, way, k);
            CHECK(same);
            /* a look that is Natural is no look */
            if (!hide && k == 3) {
                static uint8_t bare[FRAME];
                look.look = NULL;  CHECK(one(&look, m, cells, k, bare, fill));
                look.look = &none; CHECK(one(&look, m, cells, k, got, fill) && !memcmp(got, bare, FRAME));
            }
            pictures++;
        }
        hidden += cl.hidden + cl.coloured;
        CHECK(cl.hidden == cp.hidden && cl.coloured == cp.coloured);
        pic_job_stop(&plain);
        pic_job_stop(&look);
        ofdm_conceal_free(&cp);
        ofdm_conceal_free(&cl);
    }
    CHECK(pictures > 60 && hidden > 100);
    printf("look: %d pictures, %u blocks replaced under it\n", pictures, hidden);
}

/* ---- the settings ---- */
static ofdm_settings_t with(const char *cfg, const char *own) {
    const char *p = "look_test.conf", *q = "look_test.own";
    ofdm_settings_t s;
    FILE *f = fopen(p, "w");
    if (f) { fputs(cfg, f); fclose(f); }
    remove(q);
    if (own && (f = fopen(q, "w"))) { fputs(own, f); fclose(f); }
    ofdm_settings_dev_path = NULL;
    ofdm_settings_look_path = q;
    ofdm_settings_read(p, &s);
    remove(p);
    remove(q);
    return s;
}
static int is(const ofdm_settings_t *s, int look, int b, int c, int sat, int g, int w) {
    const look_set_t v = { { b, c, sat, g, w } };
    return s->look == look && !memcmp(&s->look_set, &v, sizeof v);
}
static int natural(const ofdm_settings_t *s) { return LOOK_N3 ? is(s, LOOK_NATURAL, 8, 100, 80, 85, 0) : is(s, LOOK_NATURAL, 0, 100, 100, 100, 0); }
static void settings(void) {
    const char *own = "brightness=10\ncontrast=120\nsaturation=80\ngamma=90\nwarmth=-3\n";
    ofdm_settings_t s = with("", own);                          CHECK(natural(&s));
    s = with("look=Natural\n", own);                            CHECK(natural(&s));
    s = with("look=Vivid\n", own);                              CHECK(s.look == LOOK_VIVID && !memcmp(&s.look_set, &LOOK_PRESET[LOOK_VIVID], sizeof s.look_set));
    s = with("look=Custom\naspect=Native (1:1)\n", own);        CHECK(is(&s, LOOK_CUSTOM, 10, 120, 80, 90, -3) && s.aspect == 1);
    s = with("look=Custom\n", NULL);                            CHECK(is(&s, LOOK_CUSTOM, 0, 100, 100, 100, 0));
    s = with("look=Custom\n", "brightness=99\ncontrast=1\n");   CHECK(is(&s, LOOK_CUSTOM, 40, 50, 100, 100, 0));
    s = with("look=Sepia\n", own);                              CHECK(natural(&s));
}

/* mod.json offers what the code knows, in its order */
static void manifest(void) {
    static char t[65536];
    char want[256] = "\"options\": [";
    FILE *f = fopen("mod.json", "r");
    if (!f) { printf("no mod.json here: its options are not compared\n"); return; }
    t[fread(t, 1, sizeof t - 1, f)] = 0;
    fclose(f);
    for (int i = 0; i < LOOK_PRESETS; i++) snprintf(want + strlen(want), sizeof want - strlen(want), "%s\"%s\"", i ? ", " : "", LOOK_NAME[i]);
    CHECK(strstr(t, "\"look\": {") && strstr(t, want));
}

static void speed(void) {
    static uint8_t y[1472 * 8], uv[1472 * 4];
    const look_t l = built(6, 95, 90, 75, 2);
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (int i = 0; i < 90 * 200; i++) look_rows(&l, y, uv, 1472, 960, 8);
    clock_gettime(CLOCK_MONOTONIC, &b);
    printf("look: %.3f ms a 720p60 picture on this computer\n", ((double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) * 1e-6) / 200);
}

int main(void) {
    ofdm_blocks_init();
    tables();
    fast();
    words();
    settings();
    manifest();
    ways();
    speed();
    if (fails) printf("%d failed\n", fails);
    else puts("look: all good");
    return fails != 0;
}

/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* cc -O1 -Wall -Wextra -Iview -o t test/osd_font_test.c -lm && ./t : the OSD's fonts, Betaflight's built in and HDZero's BMP */
#include <stdio.h>
#include <stdlib.h>
#include "../view/osd_font_file.h"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define W 1920
#define H 1080
static uint8_t a[H][W], b[H][W];

/* A font as HDZero's: character v has a white block at column v % 5, line v % 7 of its middle, black round it, and
 * character 0x90 is orange; the space and v % 11 == 3 are empty */
static int blank(int v) { return v == ' ' || v % 11 == 3; }
static void put(uint8_t *p, int n, uint32_t v) { while (n--) { *p++ = (uint8_t)v; v >>= 8; } }
static size_t font(uint8_t **out, int gw, int gh, int rim, int bg) {
    const int w = 16 * gw + 17 * rim, h = 32 * gh + 33 * rim, stride = (w * 3 + 3) & ~3;
    const size_t n = 54 + (size_t)stride * (size_t)h;
    uint8_t *f = calloc(1, n);
    memset(f + 54, bg, n - 54);
    f[0] = 'B'; f[1] = 'M'; put(f + 2, 4, (uint32_t)n); put(f + 10, 4, 54); put(f + 14, 4, 40);
    put(f + 18, 4, (uint32_t)w); put(f + 22, 4, (uint32_t)h); put(f + 26, 2, 1); put(f + 28, 2, 24);
    for (int y = 0; rim && y < h; y++) for (int x = 0; x < w; x++)          /* the lines between are never read */
        if (y % (gh + rim) < rim || x % (gw + rim) < rim) memset(f + 54 + (h - 1 - y) * stride + 3 * x, 0, 3);
    for (int v = 0; v < 512; v++) {
        if (blank(v)) continue;
        const int x0 = rim + v % 16 * (gw + rim) + 2 + v % 5 * 3, y0 = rim + v / 16 * (gh + rim) + 2 + v % 7 * 3;
        for (int y = 0; y < 8; y++) for (int x = 0; x < 6; x++) {
            uint8_t *p = f + 54 + (h - 1 - y0 - y) * stride + 3 * (x0 + x);
            const int rimmed = !y || y == 7 || !x || x == 5;
            if (rimmed) memset(p, 0, 3);
            else if (v == 0x90) { p[0] = 0; p[1] = 185; p[2] = 255; }
            else memset(p, 255, 3);
        }
    }
    *out = f;
    return n;
}

int main(void) {
    osd_src_t s;
    osd_sheet_t t;
    CHECK(osd_src_builtin(&s, 0) == 0 && osd_sheet_make(&t, &s, 36, 54, 235, 1) == 0);
    CHECK(!osd_sheet_shows(&t, ' '));
    static const uint8_t must[] = { 'A', 'z', '0', 0x01, 0x04, 0x06, 0x07, 0x0C, 0x0E, 0x60, 0x68, 0x6C, 0x70, 0x72, 0x73, 0x74, 0x7A, 0x7B, 0x80, 0x88, 0x90, 0x96, 0x97, 0x9A, 0x9B, 0x9C };
    for (size_t i = 0; i < sizeof must; i++) CHECK(osd_sheet_shows(&t, must[i]));

    /* the second page is not the first */
    memset(a, 100, sizeof a);
    for (int v = 256; v < 512; v++) { CHECK(!osd_sheet_shows(&t, (uint16_t)v)); osd_sheet_draw(&t, a[0], W, H, W, (v % 53) * 36, (v / 53) * 54, (uint16_t)v); }
    osd_sheet_draw(&t, a[0], W, H, W, 0, 0, 0xffff);
    int wrong = 0;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) wrong += a[y][x] != 100;
    CHECK(wrong == 0);

    /* exactly three times the font's size (53x20 cells): the middle of every dot is what the font says; clear stays */
    for (int c = 0; c < 256; c++) osd_sheet_draw(&t, a[0], W, H, W, (c % 53) * 36, (c / 53) * 54, (uint16_t)c);
    for (int c = 0; c < 256; c++) for (int y = 0; y < 18; y++) for (int x = 0; x < 12; x++) {
        const int d = osd_font_dot(c, x, y), is = a[(c / 53) * 54 + y * 3 + 1][(c % 53) * 36 + x * 3 + 1];
        wrong += d == 2 ? is < 225 : d == 0 ? is > 26 : is != 100;
    }
    CHECK(wrong == 0);
    for (int y = 5 * 54; y < H; y++) for (int x = 0; x < W; x++) wrong += a[y][x] != 100;        /* nothing beside the cells */
    CHECK(wrong == 0);

    /* in bands: the same picture as at once */
    memset(a, 60, sizeof a); memset(b, 60, sizeof b);
    for (int r = 0; r < 20; r++) for (int c = 0; c < 53; c++) osd_sheet_draw(&t, a[0], W, H, W, c * 36, r * 54, (uint16_t)((r * 53 + c) & 255));
    for (int top = 0; top < H; top += 12) for (int r = top / 54; r <= (top + 11) / 54; r++)
        for (int c = 0; c < 53; c++) osd_sheet_draw(&t, b[top], W, 12, W, c * 36, r * 54 - top, (uint16_t)((r * 53 + c) & 255));
    CHECK(!memcmp(a, b, sizeof a));
    osd_sheet_free(&t); osd_src_free(&s);

    /* another flight controller's: only the text, which is the same everywhere */
    CHECK(osd_src_builtin(&s, 1) == 0 && s.at['A'] >= 0 && s.at['_'] >= 0 && s.at[0x90] < 0 && s.at[0x01] < 0 && s.at[0x60] < 0);

    /* the sizes there are, and wild ones: never outside the picture (for the address sanitizer) */
    static const int size[][4] = { {1920,1080,50,18}, {1920,1080,53,20}, {960,720,50,18}, {720,536,50,18}, {1440,1080,53,20}, {40,40,50,18}, {1920,1080,10,5}, {1920,1080,30,16} };
    for (size_t i = 0; i < sizeof size / sizeof size[0]; i++) {
        const int w = size[i][0], h = size[i][1], cw = w / size[i][2], ch = h / size[i][3];
        const int no = cw < 1 || ch < 1 || cw > OSD_CELL_W || ch > OSD_CELL_H;
        CHECK((osd_sheet_make(&t, &s, cw, ch, 235, 1) < 0) == no);
        uint8_t *m = malloc((size_t)w * (size_t)h);
        memset(m, 77, (size_t)w * (size_t)h);
        for (int r = 0; r < size[i][3]; r++) for (int c = 0; c < size[i][2]; c++)
            for (int top = 0; top < h; top += 8) osd_sheet_draw(&t, m + top * w, w, h - top < 8 ? h - top : 8, w, c * cw, r * ch - top, (uint16_t)(r * 31 + c));
        free(m);
        osd_sheet_free(&t);
    }

    /* darker, and without the edge: the white as told, nothing black, and what is clear stays clear */
    osd_src_free(&s); osd_src_builtin(&s, 0);
    CHECK(osd_sheet_make(&t, &s, 36, 54, 125, 0) == 0);
    memset(a, 100, sizeof a);
    for (int c = 0; c < 256; c++) osd_sheet_draw(&t, a[0], W, H, W, (c % 53) * 36, (c / 53) * 54, (uint16_t)c);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) wrong += a[y][x] < 99 || a[y][x] > 125;
    for (int y = 0; y < 18; y++) for (int x = 0; x < 12; x++)
        wrong += osd_font_dot('A', x, y) == 2 && a['A' / 53 * 54 + y * 3 + 1]['A' % 53 * 36 + x * 3 + 1] < 118;
    CHECK(wrong == 0);
    osd_sheet_free(&t); osd_src_free(&s);

    /* HDZero's files, all four sizes: both pages, each character where it belongs, dot for dot at its own size */
    const char *why = NULL;
    for (int k = 0; k < 4; k++) {
        const int gw = k & 1 ? 24 : 36, gh = k & 1 ? 36 : 54;
        uint8_t *f;
        const size_t n = font(&f, gw, gh, k & 2 ? 6 : 0, 127);
        CHECK(osd_bmp_parse(f, n, &s, &why) == 0 && s.gw == gw && s.gh == gh);
        CHECK(osd_sheet_make(&t, &s, gw, gh, 235, 1) == 0);
        for (int v = 0; v < 512; v++) {
            CHECK(osd_sheet_shows(&t, (uint16_t)v) == !blank(v));
            memset(a, 100, 100 * W);
            osd_sheet_draw(&t, a[0], W, 100, W, 10, 0, (uint16_t)v);
            int bad = 0;
            for (int y = 0; y < 100; y++) for (int x = 0; x < 80; x++) {
                const int gx = x - 10 - 2 - v % 5 * 3, gy = y - 2 - v % 7 * 3, in = !blank(v) && gx >= 0 && gx < 6 && gy >= 0 && gy < 8;
                const int edge = gx == 0 || gx == 5 || gy == 0 || gy == 7, is = a[y][x];
                bad += !in ? is != 100 : edge ? is != 16 : v == 0x90 ? is < 160 || is > 200 : is != 235;
            }
            CHECK(bad == 0);
        }
        osd_sheet_free(&t);
        CHECK(osd_sheet_make(&t, &s, 38, 60, 235, 1) == 0);     /* 50x18 cells, and the smallest: something is there */
        osd_sheet_free(&t);
        CHECK(osd_sheet_make(&t, &s, 18, 30, 235, 1) == 0);
        osd_sheet_free(&t);
        CHECK(osd_sheet_make(&t, &s, gw, gh, 125, 0) == 0);         /* no edge: the orange one stays too */
        memset(a, 100, 100 * W);
        osd_sheet_draw(&t, a[0], W, 100, W, 0, 0, 0x90);
        CHECK(a[2 + 0x90 % 7 * 3][2 + 0x90 % 5 * 3] == 100 && a[3 + 0x90 % 7 * 3][3 + 0x90 % 5 * 3] > 90 && a[3 + 0x90 % 7 * 3][3 + 0x90 % 5 * 3] != 100);
        osd_sheet_free(&t); osd_src_free(&s);

        /* refused as a whole: cut short, longer than any, other depths, sizes and offsets; the smallest pieces */
        CHECK(osd_bmp_parse(f, n - 1, &s, &why) < 0 && !s.lum && why);
        for (size_t cut = 0; cut < 60; cut++) { uint8_t *c = malloc(cut + 1); memcpy(c, f, cut); CHECK(osd_bmp_parse(c, cut, &s, &why) < 0); free(c); }
        static const struct { int at, len; uint32_t v; } broken[] = { {0,1,'P'}, {10,4,53}, {10,4,55}, {10,4,0xffffffffu}, {14,4,12}, {18,4,385}, {18,4,0}, {18,4,0x80000000u},
            {22,4,1151}, {22,4,0u - 1152u}, {22,4,0u - 1728u}, {26,2,2}, {28,2,32}, {28,2,8}, {30,4,1} };
        for (size_t i = 0; i < sizeof broken / sizeof broken[0]; i++) {
            uint8_t was[4];
            memcpy(was, f + broken[i].at, 4);
            put(f + broken[i].at, broken[i].len, broken[i].v);
            CHECK(osd_bmp_parse(f, n, &s, &why) < 0 && !s.lum && !s.ink);
            memcpy(f + broken[i].at, was, 4);
        }
        CHECK(osd_bmp_parse(f, n, &s, &why) == 0);
        osd_src_free(&s);
        free(f);
        const size_t n2 = font(&f, gw, gh, k & 2 ? 6 : 0, 0);      /* a black background: boxes over the picture */
        CHECK(osd_bmp_parse(f, n2, &s, &why) < 0 && strstr(why, "background"));
        memset(f + 54, 127, n2 - 54);                               /* nothing in it */
        CHECK(osd_bmp_parse(f, n2, &s, &why) < 0);
        free(f);
    }

    /* which flight controller, which files */
    uint8_t st[15] = { 0x11, 'I', 'N', 'A', 'V' };
    CHECK(osd_fc_of(st, 0) == 0 && osd_fc_of(st, 1) == OSD_FC('I','N','A','V') && !osd_fc_bf(osd_fc_of(st, 1)));
    CHECK(osd_fc_bf(0) && osd_fc_bf(OSD_FC('B','T','F','L')) && osd_fc_bf(OSD_FC('Q','U','I','C')) && !osd_fc_bf(OSD_FC('A','R','D','U')));
    st[2] = '/'; CHECK(osd_fc_of(st, 1) == 0);
    st[2] = 0xff; CHECK(osd_fc_of(st, 1) == 0);
    char f[OSD_FONT_TRIES][OSD_NAME_MAX];
    CHECK(osd_font_names(OSD_FC('I','N','A','V'), "", f) == 3 && !strcmp(f[0], "INAV_FHD_000.bmp") && !strcmp(f[1], "INAV_000.bmp") && !strcmp(f[2], "font.bmp"));
    CHECK(osd_font_names(0, "Mine.BMP", f) == 2 && !strcmp(f[0], "Mine.BMP") && !strcmp(f[1], "font.bmp"));
    CHECK(osd_font_names(OSD_FC('E','M','U','F'), "../x.bmp", f) == 5 && !strcmp(f[0], "EMUF_FHD_000.bmp") && !strcmp(f[3], "BTFL_000.bmp"));
    CHECK(osd_font_names(OSD_FC('E','M','U','F'), "a.bmp", f) == OSD_FONT_TRIES);
    CHECK(!osd_font_name_ok("._BTFL_000.bmp") && !osd_font_name_ok("a.png") && !osd_font_name_ok(".bmp") && !osd_font_name_ok("a\\b.bmp"));
    printf("osd_font: %s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}

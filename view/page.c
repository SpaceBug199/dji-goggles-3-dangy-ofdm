// SPDX-License-Identifier: AGPL-3.0-or-later
#include "page.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ofdm_hud.h"
#include "tg_contract.h"

/* src/kit.h's */
#define BG     0x0e1316u
#define PANEL  0x182126u
#define RAISED 0x24303au
#define LINE   0x43525cu
#define TEXT   0xf4f7f8u
#define MUTED  0xb8c4cau
#define ACCENT 0x65d9efu
#define GOOD   0x65d68au
#define WARN   0xffd166u
#define BAD    0xff7777u
#define LEFT   96

/* ---- the UI's characters (tinkerglass device/lib/ui/font, gen_font.py): coverage, 0..255 a pixel ---- */
enum { F_BODY, F_STRONG, F_TITLE, FONTS };
typedef struct { uint8_t *b; size_t n; int count; } face_t;
typedef struct { int w, h, xo, yo, adv; const uint8_t *a; } glyph_t;
static face_t g_face[FONTS];

static void faces_load(void) {
    static const char *const NAME[FONTS] = { "body.tgf", "strong.tgf", "title.tgf" };
    const char *dir = getenv("TG_UI_FONTS"), *cur = getenv("TG_CURRENT_DIR");
    for (int i = 0; i < FONTS; i++) {
        char p[400];
        if (dir && *dir) snprintf(p, sizeof p, "%s/%s", dir, NAME[i]);
        else snprintf(p, sizeof p, "%s/%s/%s", cur && *cur ? cur : TG_PATH_CURRENT, TG_FILE_UI_FONTS, NAME[i]);
        FILE *f = fopen(p, "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        const long n = ftell(f);
        rewind(f);
        uint8_t *b = n >= 16 && n < (4 << 20) ? malloc((size_t)n) : NULL;
        const int ok = b && fread(b, 1, (size_t)n, f) == (size_t)n && !memcmp(b, "TGF1", 4) && (b[10] | b[11] << 8) <= (n - 16) / 20;
        fclose(f);
        if (!ok) { free(b); continue; }
        g_face[i] = (face_t){ b, (size_t)n, b[10] | b[11] << 8 };
    }
}
static int glyph(const face_t *f, uint32_t cp, glyph_t *g) {
    const size_t data = 16u + (size_t)f->count * 20u;
    for (int pass = 0; pass < 2; pass++, cp = '?')
        for (int i = 0; i < f->count; i++) {
            const uint8_t *e = f->b + 16 + (size_t)i * 20;
            if ((e[0] | e[1] << 8 | e[2] << 16 | (uint32_t)e[3] << 24) != cp) continue;
            const size_t off = data + (e[16] | e[17] << 8 | e[18] << 16 | (size_t)e[19] << 24);
            *g = (glyph_t){ e[4] | e[5] << 8, e[6] | e[7] << 8, (int16_t)(e[8] | e[9] << 8), (int16_t)(e[10] | e[11] << 8), e[12] | e[13] << 8, f->b + off };
            return off + (size_t)g->w * (size_t)g->h <= f->n;
        }
    return 0;
}
/* UTF-8 of two bytes is all that is used here ("·") */
static uint32_t next_char(const char **s) {
    const uint8_t *p = (const uint8_t *)*s;
    if ((p[0] & 0xe0) == 0xc0 && (p[1] & 0xc0) == 0x80) { *s += 2; return (uint32_t)(p[0] & 31) << 6 | (p[1] & 63); }
    *s += 1;
    return p[0] < 0x80 ? p[0] : '?';
}

/* ---- the plane, in the panel's measures ---- */
typedef struct { uint8_t *y, *uv; int w, h, stride, vw; float sx, sy; } pl_t;   /* vw: the panel's width for it; sx: pixels per panel pixel */

static hud_color_t yuv(uint32_t rgb) {                         /* BT.601, limited range, as the rest of the plane */
    const int r = rgb >> 16 & 255, g = rgb >> 8 & 255, b = rgb & 255;
    return (hud_color_t){ (uint8_t)(16 + (66 * r + 129 * g + 25 * b + 128) / 256), (uint8_t)(128 + (-38 * r - 74 * g + 112 * b) / 256),
                          (uint8_t)(128 + (112 * r - 94 * g - 18 * b) / 256) };
}
static pl_t plane(uint8_t *y, uint8_t *uv, int w, int h, int stride) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, faces_load);
    const int vw = w * 9 < h * 14 ? 1440 : 1920;
    return (pl_t){ y, uv, w, h, stride, vw, (float)w / (float)vw, (float)h / 1080.f };
}
static void put(const pl_t *p, int x, int y, hud_color_t c, hud_color_t bg, float cov) {
    if (x < 0 || y < 0 || x >= p->w || y >= p->h || cov <= 0.02f) return;
    p->y[(size_t)y * (size_t)p->stride + (size_t)x] = (uint8_t)((float)bg.y + ((float)c.y - (float)bg.y) * cov + 0.5f);
    if (cov < 0.4f) return;
    uint8_t *q = p->uv + (size_t)(y / 2) * (size_t)p->stride + (size_t)(x & ~1);
    q[0] = c.u; q[1] = c.v;
}
/* A box with round corners (r) on bg */
static void box(const pl_t *p, int x, int y, int w, int h, int r, uint32_t rgb, uint32_t under) {
    const hud_color_t c = yuv(rgb), bg = yuv(under);
    const int x0 = (int)((float)x * p->sx + 0.5f), x1 = (int)((float)(x + w) * p->sx + 0.5f), y0 = (int)((float)y * p->sy + 0.5f), y1 = (int)((float)(y + h) * p->sy + 0.5f);
    const int rx = (int)ceilf((float)r * p->sx), ry = (int)ceilf((float)r * p->sy);
    if (!r) { hud_fill(p->y, p->uv, p->w, p->h, p->stride, x0, y0, x1 - x0, y1 - y0, c); return; }
    hud_fill(p->y, p->uv, p->w, p->h, p->stride, x0, y0 + ry, x1 - x0, y1 - y0 - 2 * ry, c);
    hud_fill(p->y, p->uv, p->w, p->h, p->stride, x0 + rx, y0, x1 - x0 - 2 * rx, ry, c);
    hud_fill(p->y, p->uv, p->w, p->h, p->stride, x0 + rx, y1 - ry, x1 - x0 - 2 * rx, ry, c);
    for (int j = 0; j < ry; j++) for (int i = 0; i < rx; i++) {
        const float dx = (float)r - ((float)i + 0.5f) / p->sx, dy = (float)r - ((float)j + 0.5f) / p->sy;
        const float cov = fminf(1.f, fmaxf(0.f, ((float)r - sqrtf(fmaxf(dx, 0) * fmaxf(dx, 0) + fmaxf(dy, 0) * fmaxf(dy, 0))) * p->sx + 0.5f));
        put(p, x0 + i, y0 + j, c, bg, cov); put(p, x1 - 1 - i, y0 + j, c, bg, cov);
        put(p, x0 + i, y1 - 1 - j, c, bg, cov); put(p, x1 - 1 - i, y1 - 1 - j, c, bg, cov);
    }
}
static int text_w(int font, const char *s) {
    glyph_t g;
    int w = 0;
    if (!g_face[font].b) return hud_text_w(s, 4);
    while (*s) if (glyph(&g_face[font], next_char(&s), &g)) w += g.adv;
    return w;
}
/* The mean of a character's coverage under a pixel of the plane */
static float cover(const glyph_t *g, float x0, float y0, float x1, float y1) {
    const int ax = (int)floorf(x0), ay = (int)floorf(y0);
    float sum = 0;
    for (int y = ay; (float)y < y1; y++) {
        if (y < 0 || y >= g->h) continue;
        const float hy = fminf(y1, (float)y + 1.f) - fmaxf(y0, (float)y);
        for (int x = ax; (float)x < x1; x++)
            if (x >= 0 && x < g->w) sum += hy * (fminf(x1, (float)x + 1.f) - fmaxf(x0, (float)x)) * (float)g->a[y * g->w + x];
    }
    return sum / ((x1 - x0) * (y1 - y0) * 255.f);
}
/* Text with its line's top at x, y; its width */
static int text(const pl_t *p, int font, int x, int y, const char *s, uint32_t rgb, uint32_t under) {
    const hud_color_t c = yuv(rgb), bg = yuv(under);
    if (!g_face[font].b) {                                     /* the UI's fonts are not there: the plain letters */
        hud_text_c(p->y, p->uv, p->w, p->h, p->stride, (int)((float)x * p->sx), (int)((float)(y + 8) * p->sy), p->h > 800 ? 4 : 2, s, c);
        return text_w(font, s);
    }
    const float ux = 1.f / p->sx, uy = 1.f / p->sy;
    int pen = x;
    glyph_t g;
    while (*s) {
        if (!glyph(&g_face[font], next_char(&s), &g)) continue;
        const float gx = (float)(pen + g.xo), gy = (float)(y + g.yo);
        const int x0 = (int)floorf(gx * p->sx), x1 = (int)ceilf((gx + (float)g.w) * p->sx), y0 = (int)floorf(gy * p->sy), y1 = (int)ceilf((gy + (float)g.h) * p->sy);
        for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++)
            put(p, i, j, c, bg, cover(&g, (float)i * ux - gx, (float)j * uy - gy, (float)(i + 1) * ux - gx, (float)(j + 1) * uy - gy));
        pen += g.adv;
    }
    return pen - x;
}
/* Broken at spaces into lines of at most w; their number */
static int wrap(const pl_t *p, int font, int x, int y, int w, int line, int lines, const char *s, uint32_t rgb, uint32_t under) {
    int n = 0;
    while (*s && n < lines) {
        char t[200];
        size_t cut = 0;
        for (size_t i = 0; i < sizeof t - 1; i++) {
            if (s[i] && s[i] != ' ') { t[i] = s[i]; continue; }
            t[i] = 0;
            if (cut && text_w(font, t) > w) break;
            cut = i;
            if (!s[i]) break;
            t[i] = ' ';
        }
        if (!cut) cut = strnlen(s, sizeof t - 1);
        memcpy(t, s, cut);
        t[cut] = 0;
        text(p, font, x, y + n++ * line, t, rgb, under);
        s += cut + (s[cut] == ' ');
    }
    return n;
}
/* Arrow, w x h: up or down */
static void arrow(const pl_t *p, int x, int y, int up, uint32_t rgb, uint32_t under) {
    const hud_color_t c = yuv(rgb), bg = yuv(under);
    for (int j = (int)((float)y * p->sy); j < (int)((float)(y + 16) * p->sy); j++) for (int i = (int)((float)x * p->sx); i < (int)((float)(x + 20) * p->sx); i++) {
        const float v = ((float)j + 0.5f) / p->sy - (float)y, u = fabsf(((float)i + 0.5f) / p->sx - (float)(x + 10)), half = 10.f * (up ? v : 16.f - v) / 16.f;
        put(p, i, j, c, bg, fminf(1.f, fmaxf(0.f, (half - u) * p->sx + 0.5f)));
    }
}
/* "OK|Record|^v|Channel|BACK|Exit" at the foot */
static void keys(const pl_t *p, const char *s) {
    char t[160], *save = NULL;
    snprintf(t, sizeof t, "%s", s);
    int x = LEFT;
    for (char *k = strtok_r(t, "|", &save); k; k = strtok_r(NULL, "|", &save)) {
        const char *what = strtok_r(NULL, "|", &save);
        const int ud = !strcmp(k, "^v"), w = (ud ? 48 : text_w(F_BODY, k)) + 32;
        box(p, x, 1080 - 92, w, 52, 10, LINE, BG);
        box(p, x + 2, 1080 - 90, w - 4, 48, 8, RAISED, LINE);
        if (ud) { arrow(p, x + 16, 1080 - 74, 1, TEXT, RAISED); arrow(p, x + 44, 1080 - 74, 0, TEXT, RAISED); }
        else text(p, F_BODY, x + 16, 1080 - 86, k, TEXT, RAISED);
        x += w + 16;
        if (what) x += text(p, F_BODY, x, 1080 - 86, what, MUTED, BG) + 48;
    }
}
static void bars(const pl_t *p, int x, int y, int n, uint32_t under) {     /* 5 of them, on the line y */
    for (int i = 0; i < 5; i++) { const int h = 14 + 10 * i; box(p, x + 20 * i, y - h, 12, h, 3, i < n ? GOOD : LINE, under); }
}
/* The page's head, and the channel's card. The text's x at the right end of the card */
static void top(const pl_t *p, const char *title, const char *right, const char *channel, const char *mhz, const char *band) {
    const int w = p->vw - 2 * LEFT;
    box(p, 0, 0, p->vw, 1080, 0, BG, BG);
    text(p, F_TITLE, LEFT, 48, title, TEXT, BG);
    if (right) text(p, F_BODY, LEFT + w - text_w(F_BODY, right), 66, right, MUTED, BG);
    box(p, LEFT, 156, w, 168, 14, PANEL, BG);
    const int cw = text(p, F_TITLE, LEFT + 48, 204, channel, TEXT, PANEL);
    text(p, F_STRONG, LEFT + 48 + cw + 40, 192, mhz, TEXT, PANEL);
    if (band) text(p, F_BODY, LEFT + 48 + cw + 40, 244, band, MUTED, PANEL);
}
static uint32_t tone_of(int tone) { return tone == PAGE_WAIT ? WARN : tone == PAGE_BAD ? BAD : tone == PAGE_GOOD ? GOOD : TEXT; }

void page_status(uint8_t *y, uint8_t *uv, int w, int h, int stride, const page_status_t *s) {
    const pl_t pl = plane(y, uv, w, h, stride), *p = &pl;
    const int pw = p->vw - 2 * LEFT, right = LEFT + pw - 48;
    top(p, "OpenOFDM", s->right, s->channel, s->mhz, s->band);
    if (s->bars >= 0) {
        const int lw = s->level ? text_w(F_BODY, s->level) : 0;
        bars(p, right - 92, 268, s->bars, PANEL);
        if (s->level) text(p, F_BODY, right - 92 - 32 - lw, 220, s->level, MUTED, PANEL);
    }
    text(p, F_TITLE, LEFT, 388, s->head, tone_of(s->tone), BG);
    if (s->text) wrap(p, F_BODY, LEFT, 476, pw < 1300 ? pw : 1300, 50, 3, s->text, MUTED, BG);
    if (s->steps >= 0) {
        static const char *const NAME[4] = { "Radio", "Signal", "Lock", "Picture" };
        const int bw = (pw - 3 * 24) / 4;
        for (int i = 0; i < 4; i++) {
            box(p, LEFT + i * (bw + 24), 656, bw, 12, 6, i < s->steps ? s->steps == 4 ? GOOD : ACCENT : LINE, BG);
            text(p, F_BODY, LEFT + i * (bw + 24), 684, NAME[i], i < s->steps ? TEXT : MUTED, BG);
        }
    }
    if (s->numbers) text(p, F_BODY, LEFT, 780, s->numbers, MUTED, BG);
    if (s->keys) keys(p, s->keys);
}

void page_iq(uint8_t *y, uint8_t *uv, int w, int h, int stride, const page_iq_t *s) {
    static const char *const NAME[5] = { "Antenna", "Gain", "Level", "SD card", "Last recording" };
    const pl_t pl = plane(y, uv, w, h, stride), *p = &pl;
    const int pw = p->vw - 2 * LEFT;
    top(p, "IQ recorder", "Raw radio samples, no picture", s->channel, s->mhz, s->band);
    text(p, F_TITLE, LEFT, 388, s->head, tone_of(s->tone), BG);
    if (s->clock) text(p, F_TITLE, LEFT + pw - text_w(F_TITLE, s->clock), 388, s->clock, TEXT, BG);
    for (int i = 0, at = 496; i < 5; i++) {
        if (!s->row[i] || !s->row[i][0]) continue;
        text(p, F_BODY, LEFT, at, NAME[i], MUTED, BG);
        int x = LEFT + 340;
        if (i == 2) { bars(p, x, at + 42, s->bars, BG); x += 124; }
        text(p, F_BODY, x, at, s->row[i], i == 3 && s->bad_card ? WARN : TEXT, BG);
        at += 72;
    }
    keys(p, s->keys);
}

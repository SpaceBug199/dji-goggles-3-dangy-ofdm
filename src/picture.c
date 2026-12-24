/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * picture.c — how the picture looks: brightness, contrast, saturation, gamma, warmth, and presets of them (view/look.h).
 *
 * Two screens of the same settings:
 *   the page "Picture" in the channel list, and "Picture and colours" in the mod's settings (--picture-page), with a drawn sample of what they do, as no channel is open there;
 *   the bar at the foot of the live picture (channels --picture): the joystick pushed right over the picture opens it
 *   (view/view.c), or the page's "Adjust over the live picture". A popup of core.display, as the Analog mod's quick
 *   bar: the picture goes on around it, and the buttons are the bar's while it is up.
 *
 * Every change counts at once: the preset goes into the mod's setting `look`, Custom's values into
 * data/open_ofdm/picture.conf, and the viewer looks for both five times a second. Moving a value makes a Custom of the
 * preset that was shown.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tgc.h"
#include "pages.h"
#include "paths.h"
#include "../view/look.h"

#define IDLE_MS 15000                   /* the bar closes by itself */

typedef struct {
    int look;                           /* LOOK_* */
    look_set_t set, own;                /* shown; Custom's */
    look_set_t kept;                    /* Custom's as the file has them */
    int unsafe;                         /* the file was written without waiting for the flash */
    int failed;                         /* the last change could not be stored */
    char path[TGC_PATH_MAX];
} pic_t;

/* ---- the settings ---- */
static const char *mod_id(void) {
    const char *m = getenv("TG_MOD_ID");
    return m && *m ? m : "open_ofdm";
}

static void pic_show(pic_t *p) { p->set = p->look == LOOK_CUSTOM ? p->own : LOOK_PRESET[p->look]; }

static void pic_load(pic_t *p, const page_env_t *env) {
    char t[512] = "", v[TGC_CFG_VALUE];
    memset(p, 0, sizeof *p);
    snprintf(p->path, sizeof p->path, "%s/%s", env->data_dir, LOOK_FILE);
    if (tgc_read(p->path, t, sizeof t) < 0) t[0] = 0;
    look_parse(t, &p->own);
    p->kept = p->own;
    if (tgc_cfg_get(mod_id(), "look", v, sizeof v) >= 0)
        for (int i = 0; i < LOOK_PRESETS; i++) if (!strcmp(v, LOOK_NAME[i])) p->look = i;
    pic_show(p);
}

/* Custom's values. While they are being moved without fsync, a key held down writes some 20 a second; pic_done() waits */
static int own_write(pic_t *p, int wait) {
    char t[256], tmp[TGC_PATH_MAX + 16];
    const int n = look_format(&p->own, t, sizeof t);
    if (n < 0) return -1;
    if (wait) return tgc_write_atomic(p->path, t, (size_t)n, 0644);
    snprintf(tmp, sizeof tmp, "%s.new", p->path);
    FILE *f = fopen(tmp, "we");
    if (!f) return -1;
    const int ok = fwrite(t, 1, (size_t)n, f) == (size_t)n;
    if (fclose(f) != 0 || !ok || rename(tmp, p->path) != 0) { remove(tmp); return -1; }
    return 0;
}

static void pic_store(pic_t *p, int look_too) {
    p->failed = 0;
    if (memcmp(&p->own, &p->kept, sizeof p->own)) {     /* first: with "Custom" the viewer reads it */
        if (own_write(p, 0) < 0) p->failed = 1;
        else { p->kept = p->own; p->unsafe = 1; }
    }
    if (look_too) {
        const char *k = "look", *v = LOOK_NAME[p->look];
        if (tgc_cfg_set(mod_id(), 1, &k, &v, NULL, NULL, 0) < 0) p->failed = 1;
    }
    if (p->failed) tgc_log('W', "open_ofdm", "picture: not stored");
}

static void pic_done(pic_t *p) {
    if (p->unsafe && own_write(p, 1) < 0) tgc_log('W', "open_ofdm", "picture: %s not stored", LOOK_FILE);
    p->unsafe = 0;
    tgc_log('I', "open_ofdm", "picture: %s, brightness %+d, contrast %d, saturation %d, gamma %d, warmth %+d", LOOK_NAME[p->look],
            p->set.v[LOOK_BRIGHTNESS], p->set.v[LOOK_CONTRAST], p->set.v[LOOK_SATURATION], p->set.v[LOOK_GAMMA], p->set.v[LOOK_WARMTH]);
}

static void pic_preset(pic_t *p, int look) {
    if (look == p->look) return;
    p->look = look;
    pic_show(p);
    pic_store(p, 1);
}

/* what: 0 the look, 1.. a value (LOOK_FIELD[what - 1]) */
static void pic_step(pic_t *p, int what, int dir) {
    if (what == 0) { pic_preset(p, (p->look + dir + LOOK_PRESETS) % LOOK_PRESETS); return; }
    const int f = what - 1, v = look_clamp(f, p->set.v[f] + dir * LOOK_FIELD[f].step);
    if (v == p->set.v[f]) return;
    const int was = p->look;
    p->set.v[f] = v;
    p->own = p->set;
    p->look = LOOK_CUSTOM;
    pic_store(p, was != LOOK_CUSTOM);
}

static void value_text(const pic_t *p, int f, char *out, size_t n) {
    if (f == LOOK_GAMMA) snprintf(out, n, "%d.%02d", p->set.v[f] / 100, p->set.v[f] % 100);
    else snprintf(out, n, LOOK_FIELD[f].neutral ? "%d%s" : p->set.v[f] ? "%+d%s" : "%d%s", p->set.v[f], LOOK_FIELD[f].unit);
}

/* A value's place in its range, filled from where it is neutral */
static void slider(tg_ui *ui, int x, int y, int w, int h, const pic_t *p, int f) {
    const look_field_t *d = &LOOK_FIELD[f];
    const int zero = w * (d->neutral - d->min) / (d->max - d->min), at = w * (p->set.v[f] - d->min) / (d->max - d->min);
    tg_ui_rect(ui, x, y, w, h, h / 2, K_LINE);
    const int a = at < zero ? at : zero, b = at < zero ? zero : at;
    if (b > a) tg_ui_rect(ui, x + a, y, b - a, h, 0, K_ACCENT);
    tg_ui_rect(ui, x + zero - 1, y - 5, 3, h + 10, 0, K_MUTED);
    tg_ui_rect(ui, x + at - h, y - h / 2, 2 * h, 2 * h, h, K_TEXT);
}

/* ---- the page ---- */
enum { R_LOOK, R_VALUES, R_LIVE = R_VALUES + LOOK_VALUES, R_RESET, ROWS };

/* A sample in Y, Cb, Cr at x, y of w x h: sky, trees with their shadow, a field, a gate, colour bars, a grey ramp */
static void sample(int x, int y, int w, int h, int *Y, int *cb, int *cr) {
    const int u = x * 100 / w, v = y * 100 / h;
    if (v >= 86) { *Y = x * 255 / (w - 1); *cb = *cr = 128; return; }                                   /* ramp */
    if (v >= 74) {                                                                                      /* bars, 75 % */
        static const uint8_t B[7][3] = { { 191, 128, 128 }, { 170, 32, 143 }, { 134, 160, 32 }, { 112, 64, 48 }, { 79, 192, 208 }, { 57, 96, 223 }, { 22, 223, 113 } };
        const uint8_t *b = B[u * 7 / 100 > 6 ? 6 : u * 7 / 100];
        *Y = b[0]; *cb = b[1]; *cr = b[2];
        return;
    }
    const int gx = u - 66, gate = v > 24 && v < 62 && gx >= -14 && gx <= 14 && (gx < -9 || gx > 9 || v < 32);
    if (gate) { *Y = (x + y) * 12 / w % 2 ? 215 : 95; *cb = *Y > 200 ? 128 : 100; *cr = *Y > 200 ? 128 : 205; return; }
    const int edge = 40 - 7 * ((u / 6) % 2) - (u % 6 < 3 ? u % 6 : 6 - u % 6);
    if (v < edge) { *Y = 150 + v * 2; *cb = 158 - v / 2; *cr = 112 + v / 4; return; }                   /* sky */
    if (v < 52) { *Y = 24 + (v - edge) / 2 + (x / 3 + y / 5) % 9; *cb = 122; *cr = 122; return; }       /* trees */
    *Y = 78 + (v - 52) * 2 + (x / 5 + y / 3) % 7; *cb = 104; *cr = 124;                                 /* field */
}

static uint8_t clip8(int v) { return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }

static void draw_sample(tg_ui *ui, int x0, int y0, int w, int h, const look_t *l) {
    uint32_t *px = tg_ui_pixels(ui);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int Y, cb, cr;
            sample(x, y, w, h, &Y, &cb, &cr);
            uint8_t c[3] = { clip8(Y), clip8(cb), clip8(cr) };
            if (l && l->on) { look_luma_c(l, c, 1); look_colour_c(l, c + 1, 2); }
            const int b = c[1] - 128, r = c[2] - 128;                   /* JPEG's matrix, as tools/cells.c */
            px[(size_t)(y0 + y) * TG_UI_W + (size_t)(x0 + x)] = 0xff000000u | (uint32_t)clip8(c[0] + (1436 * r >> 10)) << 16 |
                (uint32_t)clip8(c[0] - ((352 * b + 731 * r) >> 10)) << 8 | clip8(c[0] + (1815 * b >> 10));
        }
}

/* before: the sample as received, to compare */
static void draw_page(tg_ui *ui, const pic_t *p, int sel, int alone, int before) {
    const int w = CH_POPUP ? 640 : 880, gap = 10, rh = (K_END - K_TOP + gap) / ROWS, h = rh - gap, pad = CH_POPUP ? 20 : 28;
    const int sx = K_X + w + (CH_POPUP ? 36 : 56), sw = K_X + K_W - sx, sh = sw * 9 / 16;
    kit_page(ui, "Picture", "");
    for (int r = 0; r < ROWS; r++) {
        const int y = K_TOP + r * rh, on = r == sel, ty = kit_mid(ui, TG_FONT_STRONG, y, h), right = K_X + w - pad;
        char v[24];
        kit_row(ui, K_X, y, w, h, on, K_PANEL);
        kit_text(ui, TG_FONT_STRONG, K_X + pad, ty, w - 2 * pad - 40, r == R_LOOK ? "Look" : r == R_LIVE ? "Adjust over live picture" : r == R_RESET ? "Reset picture" : LOOK_FIELD[r - R_VALUES].label,
                 on ? K_TEXT : K_MUTED);
        if (r == R_LOOK) kit_choice(ui, K_X + 260, right, y, h, LOOK_NAME[p->look], on, K_TEXT);
        else if (r < R_LIVE) {
            slider(ui, K_X + pad + 260, y + h / 2 - 6, w - 260 - 2 * pad - 130, 12, p, r - R_VALUES);
            value_text(p, r - R_VALUES, v, sizeof v);
            kit_right(ui, TG_FONT_STRONG, right, ty, v, K_TEXT);
        } else if (r == R_LIVE) kit_tri(ui, right - 12, y + h / 2, 13, KIT_RIGHT, on ? K_ACCENT : K_OFF);
    }
    look_t l;
    look_build(&l, &p->set);
    draw_sample(ui, sx, K_TOP, sw, sh, before ? NULL : &l);
    int y = K_TOP + sh + 24;
    kit_text(ui, TG_FONT_STRONG, sx, y, sw, before ? "As received" : LOOK_NAME[p->look], before ? K_WARN : K_TEXT);
    y = kit_wrap(ui, TG_FONT_BODY, sx, y + 50, sw, 2, "A drawn sample, not your camera.", K_MUTED) + 24;
    if (p->failed) kit_wrap(ui, TG_FONT_BODY, sx, y, sw, 2, "Could not be stored.", K_WARN);
    else kit_wrap(ui, TG_FONT_BODY, sx, y, sw, 4, "While watching, push the joystick right to change the live picture.", K_MUTED);
    char keys[96];
    snprintf(keys, sizeof keys, "%s|BACK|%s", sel < R_LIVE ? before ? "<>|Change|OK|Show changed" : "<>|Change|OK|Show original" : sel == R_LIVE ? "OK|Open the channel" : "OK|Reset", alone ? "Close" : "Channels");
    kit_keys(ui, keys);
    tg_ui_present(ui);
}

int picture_page(tg_ui *ui, const page_env_t *env) {
    pic_t p;
    int sel = 0, ret = PAGE_LIST, before = 0;
    pic_load(&p, env);
    draw_page(ui, &p, sel, env->alone, before);
    for (;;) {
        const int k = tg_ui_key(ui, 1000);
        if (k == TG_UI_EXIT) { ret = PAGE_EXIT; break; }
        if (k == TG_UI_BACK) break;
        if (k == TG_UI_NONE) continue;
        const int was = before;
        before = 0;
        if (k == TG_UI_UP && sel > 0) sel--;
        else if (k == TG_UI_DOWN && sel < ROWS - 1) sel++;
        else if ((k == TG_UI_LEFT || k == TG_UI_RIGHT) && sel < R_LIVE) pic_step(&p, sel, k == TG_UI_RIGHT ? 1 : -1);
        else if (k == TG_UI_OK && sel < R_LIVE) before = !was;
        else if (k == TG_UI_OK && sel == R_RESET) pic_preset(&p, LOOK_NATURAL);
        else if (k == TG_UI_OK && sel == R_LIVE) { setenv(OFDM_OVER_ENV, "--picture", 1); ret = PAGE_WATCH; break; }
        draw_page(ui, &p, sel, env->alone, before);
    }
    pic_done(&p);
    return ret;
}

/* ---- the bar over the live picture ---- */
enum { T_LOOK, T_VALUES, T_RESET = T_VALUES + LOOK_VALUES, TILES };
#define TILE_W  232
#define TILE_H  122
#define TGAP    12
#define TPAD    20
#define FOOT_H  66
#define PBAR_W  (TILES * TILE_W + (TILES - 1) * TGAP + 2 * TPAD)
#define PBAR_H  (TILE_H + 2 * TPAD + FOOT_H)
#define PBAR_X  ((TG_UI_W - PBAR_W) / 2)
#define PBAR_Y  (TG_UI_H - PBAR_H - 34)

static void draw_bar(tg_ui *ui, const pic_t *p, int sel) {
    kit_fill(ui, PBAR_X, PBAR_Y, PBAR_W, PBAR_H, 0);
    tg_ui_rect(ui, PBAR_X, PBAR_Y, PBAR_W, PBAR_H, K_R_BIG, 0xe60e1316u);
    for (int i = 0; i < TILES; i++) {
        const int x = PBAR_X + TPAD + i * (TILE_W + TGAP), y = PBAR_Y + TPAD, on = i == sel, f = i - T_VALUES;
        char v[24] = "";
        kit_row(ui, x, y, TILE_W, TILE_H, on, K_PANEL);
        kit_centre(ui, TG_FONT_BODY, x, TILE_W, y + 6, i == T_LOOK ? "Look" : i == T_RESET ? "Reset" : LOOK_FIELD[f].label, K_MUTED);
        if (i == T_LOOK || i == T_RESET) snprintf(v, sizeof v, "%s", i == T_LOOK ? LOOK_NAME[p->look] : "Picture");
        else value_text(p, f, v, sizeof v);
        kit_centre(ui, TG_FONT_STRONG, x, TILE_W, y + 50, v, i == T_RESET && !on ? K_MUTED : K_TEXT);
        if (i != T_LOOK && i != T_RESET) slider(ui, x + 28, y + TILE_H - 20, TILE_W - 56, 8, p, f);
    }
    if (p->failed) tg_ui_text(ui, TG_FONT_BODY, PBAR_X + TPAD, PBAR_Y + PBAR_H - 66, "Could not be stored", K_WARN);
    else kit_keys_at(ui, PBAR_X + TPAD, PBAR_Y + PBAR_H - 68, sel == T_RESET ? "<>|Choose|OK|Reset|BACK|Close" : "<>|Choose|^v|Change|BACK|Close");
    tg_ui_present(ui);
}

int picture_bar(const page_env_t *env) {
    tg_ui *ui = tg_ui_open_popup_at("open_ofdm_picture", PBAR_X, PBAR_Y, PBAR_W, PBAR_H);
    if (!ui) return 1;
    tg_ui_key_sounds(ui);
    tg_ui_key_sound(ui, TG_UI_RIGHT);   /* the push that opened it */
    pic_t p;
    int sel = 0;
    pic_load(&p, env);
    draw_bar(ui, &p, sel);
    int64_t last = tgc_mono_ms();
    for (;;) {
        const int k = tg_ui_key(ui, 250);
        if (k == TG_UI_EXIT || k == TG_UI_BACK) break;
        if (k == TG_UI_NONE) {
            if (tgc_mono_ms() - last > IDLE_MS) break;
            continue;
        }
        last = tgc_mono_ms();
        if (k == TG_UI_LEFT && sel > 0) sel--;
        else if (k == TG_UI_RIGHT && sel < TILES - 1) sel++;
        else if ((k == TG_UI_UP || k == TG_UI_DOWN) && sel < T_RESET) pic_step(&p, sel, k == TG_UI_UP ? 1 : -1);
        else if (k == TG_UI_OK && sel == T_RESET) pic_preset(&p, LOOK_NATURAL);
        draw_bar(ui, &p, sel);
    }
    kit_close(ui);
    pic_done(&p);
    return 0;
}

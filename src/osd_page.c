/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * osd_page.c — the page "OSD" of the channel list: the flight controller's OSD, its characters and font, size, place,
 * brightness, and what of it is not shown, with a sample drawn by the viewer's own code (view/osd_draw.h).
 *
 * OSD on or off and its characters are the mod's settings `osd` and `osd_font`; all else is data/open_ofdm/osd.conf
 * (view/osd_look.h), which the viewer looks at once a second.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tgc.h"
#include "osd_page.h"
#include "../view/osd_card.h"
#include "../view/osd_draw.h"

static const char *const CHARS[] = { "Letters only", "With symbols", "Betaflight font", "Font from SD card" };     /* mod.json */
#define NCHARS 4
static const char *const EL_LABEL[OSD_EL_COUNT] = { "Satellites", "GPS position", "Altitude", "Home distance", "Home arrow", "Speed",
    "Distance flown", "Battery voltage", "Current", "mAh used", "Timers", "Link quality", "RSSI" };
#define FONTS_MAX 64

typedef struct {
    int         on, chars;
    osd_look_t  look, kept;             /* shown; as the file has it */
    int         unsafe, failed;         /* written without waiting for the flash; the last change could not be stored */
    char        path[TGC_PATH_MAX];
    int         nfonts;                 /* on the card */
    char        fonts[FONTS_MAX][OSD_NAME_MAX];
    /* the sample */
    osd_skin_t  skin;
    osd_src_t   src;
    char        src_is[OSD_NAME_MAX + 8];   /* what src was made for */
    char        note[96], bad[96];      /* the font it is drawn with; one that was refused, and why */
    int         crop_x, crop_y;         /* the part that is shown in full size */
} op_t;

static const char *g_card = OSD_CARD;
static int (*g_card_there)(const char *) = osd_card_there;      /* host tests put theirs */
static uint8_t g_luma[TG_UI_W * TG_UI_H];

/* ---- the settings ---- */
static const char *mod_id(void) {
    const char *m = getenv("TG_MOD_ID");
    return m && *m ? m : "open_ofdm";
}

static int by_name(const void *a, const void *b) { return strcasecmp((const char *)a, (const char *)b); }
static void fonts_list(op_t *p) {
    char dir[300];
    snprintf(dir, sizeof dir, "%s/%s", g_card, OSD_FONTS);
    p->nfonts = 0;
    DIR *d = g_card_there(g_card) ? opendir(dir) : NULL;
    if (!d) return;
    for (struct dirent *e; p->nfonts < FONTS_MAX && (e = readdir(d));)
        if (osd_font_name_ok(e->d_name)) snprintf(p->fonts[p->nfonts++], OSD_NAME_MAX, "%s", e->d_name);
    closedir(d);
    qsort(p->fonts, (size_t)p->nfonts, OSD_NAME_MAX, by_name);
}

static void op_load(op_t *p, const page_env_t *env) {
    char t[OSD_CONF_MAX] = "", v[TGC_CFG_VALUE];
    memset(p, 0, sizeof *p);
    p->on = 1;
    snprintf(p->path, sizeof p->path, "%s/%s", env->data_dir, OSD_CONF_FILE);
    if (tgc_read(p->path, t, sizeof t) < 0) t[0] = 0;
    osd_look_read(&p->look, t);
    p->kept = p->look;
    if (tgc_cfg_get(mod_id(), "osd", v, sizeof v) >= 0) p->on = strcmp(v, "0") != 0;
    if (tgc_cfg_get(mod_id(), "osd_font", v, sizeof v) >= 0)
        for (int i = 0; i < NCHARS; i++) if (!strcmp(v, CHARS[i])) p->chars = i;
    fonts_list(p);
}

/* While a value is being moved without fsync, a key held down writes some 20 a second; op_done() waits */
static int look_store(op_t *p, int wait) {
    char t[OSD_CONF_MAX], tmp[TGC_PATH_MAX + 16];
    const int n = osd_look_write(&p->look, t, sizeof t);
    if (n < 0 || (size_t)n >= sizeof t) return -1;
    if (wait) return tgc_write_atomic(p->path, t, (size_t)n, 0644);
    snprintf(tmp, sizeof tmp, "%s.new", p->path);
    FILE *f = fopen(tmp, "we");
    if (!f) return -1;
    const int ok = fwrite(t, 1, (size_t)n, f) == (size_t)n;
    if (fclose(f) != 0 || !ok || rename(tmp, p->path) != 0) { remove(tmp); return -1; }
    return 0;
}
static void op_store(op_t *p) {
    if (!memcmp(&p->look, &p->kept, sizeof p->look)) return;
    p->failed = look_store(p, 0) < 0;
    if (p->failed) tgc_log('W', "open_ofdm", "osd: %s not stored", OSD_CONF_FILE);
    else { p->kept = p->look; p->unsafe = 1; }
}
static void op_setting(op_t *p, const char *key, const char *value) {
    p->failed = tgc_cfg_set(mod_id(), 1, &key, &value, NULL, NULL, 0) < 0;
    if (p->failed) tgc_log('W', "open_ofdm", "osd: setting %s not stored", key);
}
static void op_done(op_t *p) {
    if (p->unsafe && look_store(p, 1) < 0) tgc_log('W', "open_ofdm", "osd: %s not stored", OSD_CONF_FILE);
    osd_src_free(&p->src);
    osd_sheet_free(&p->skin.sheet);
}

/* ---- the rows ---- */
enum { R_ON, R_CHARS, R_FONT, R_SIZE, R_X, R_Y, R_BRIGHT, R_OUTLINE, R_ELEMENTS, R_AREAS, R_RESET, ROWS };
static const char *const LABEL[ROWS] = { "OSD", "Characters", "Font file", "Size", "Left / right", "Up / down", "Brightness", "Black edge",
                                         "Hide elements", "Hide areas", "Back to normal" };

/* The sizes in the order LEFT and RIGHT go through them: HDZero's, then percent */
static int size_step(int size, int dir) {
    if (size == OSD_SIZE_HDZERO) return dir > 0 ? OSD_SIZE_MIN : size;
    const int to = size + dir * 5;
    return to < OSD_SIZE_MIN ? OSD_SIZE_HDZERO : to > OSD_SIZE_FULL ? OSD_SIZE_FULL : to;
}
static int within(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void font_step(op_t *p, int dir) {
    int at = 0;                                     /* 0: by the flight controller */
    for (int i = 0; i < p->nfonts; i++) if (!strcmp(p->look.font, p->fonts[i])) at = i + 1;
    const char *const to = (at = (at + dir + p->nfonts + 1) % (p->nfonts + 1)) ? p->fonts[at - 1] : "";
    char name[OSD_NAME_MAX];
    snprintf(name, sizeof name, "%s", to);
    memset(p->look.font, 0, sizeof p->look.font);   /* compared whole */
    snprintf(p->look.font, sizeof p->look.font, "%s", name);
    if (p->look.font[0] && p->chars != OSD_FONT_FILE) op_setting(p, "osd_font", CHARS[p->chars = OSD_FONT_FILE]);   /* or it would not be seen */
}

static void op_step(op_t *p, int row, int dir) {
    osd_look_t *const l = &p->look;
    p->failed = 0;
    switch (row) {
    case R_ON:      p->on = !p->on; op_setting(p, "osd", p->on ? "1" : "0"); return;
    case R_CHARS:   p->chars = (p->chars + dir + NCHARS) % NCHARS; op_setting(p, "osd_font", CHARS[p->chars]); return;
    case R_FONT:    font_step(p, dir); break;
    case R_SIZE:    l->size = size_step(l->size, dir); break;
    case R_X:       l->x = within(l->x + dir * 10, -OSD_X_MAX, OSD_X_MAX); break;
    case R_Y:       l->y = within(l->y + dir * 10, -OSD_Y_MAX, OSD_Y_MAX); break;
    case R_BRIGHT:  l->bright = within(l->bright + dir * 5, OSD_BRIGHT_MIN, 100); break;
    case R_OUTLINE: l->outline = !l->outline; break;
    default: return;
    }
    op_store(p);
}

static void row_text(const op_t *p, int r, char *out, size_t n) {
    const osd_look_t *l = &p->look;
    out[0] = 0;
    if (r == R_ON) snprintf(out, n, "%s", p->on ? "On" : "Off");
    else if (r == R_CHARS) snprintf(out, n, "%s", CHARS[p->chars]);
    else if (r == R_FONT) snprintf(out, n, "%s", l->font[0] ? l->font : "By flight controller");
    else if (r == R_SIZE) { if (l->size == OSD_SIZE_HDZERO) snprintf(out, n, "As HDZero"); else snprintf(out, n, l->size == OSD_SIZE_FULL ? "Full" : "%d %%", l->size); }
    else if (r == R_X) snprintf(out, n, l->x ? "%d %s" : "0", abs(l->x), l->x < 0 ? "left" : "right");
    else if (r == R_Y) snprintf(out, n, l->y ? "%d %s" : "0", abs(l->y), l->y < 0 ? "up" : "down");
    else if (r == R_BRIGHT) snprintf(out, n, "%d %%", l->bright);
    else if (r == R_OUTLINE) snprintf(out, n, "%s", l->outline ? "On" : "Off");
    else if (r == R_ELEMENTS || r == R_AREAS) {
        const int k = __builtin_popcount(r == R_ELEMENTS ? l->hide : l->areas);
        if (k) snprintf(out, n, "%d hidden", k); else snprintf(out, n, "None");
    }
}

/* ---- the sample ---- */
static void put(ofdm_osd_t *o, int r, int c, const char *s) { while (*s) o->cell[r][c++] = (uint8_t)*s++; }
/* A Betaflight OSD on 53x20 */
static void sample_grid(ofdm_osd_t *o) {
    memset(o, 0, sizeof *o);
    o->cols = 53; o->rows = 20;
    put(o, 1, 2, "\x1e\x1f" "14"); put(o, 1, 22, "\x7f" "42.5\x0c"); put(o, 1, 42, "\x7b" "9:100");
    put(o, 3, 2, "\x89" " 47.0000000"); put(o, 4, 2, "\x98" "  8.0000000"); put(o, 3, 42, "\x01" "-61");
    put(o, 6, 26, "\x68"); put(o, 7, 23, "\x11" "128\x0c"); put(o, 9, 25, "\x72\x73\x74");
    put(o, 12, 21, "LOW BATTERY"); put(o, 16, 2, "\x70" " 87\x9e"); put(o, 16, 42, "\x71" "1.2\x7d");
    put(o, 17, 2, "\x92" "15.2\x06"); put(o, 17, 12, "\x92" "3.80\x06"); put(o, 17, 42, "\x9c" "03:27");
    put(o, 18, 2, "12.4\x9a"); put(o, 18, 12, "640\x07"); put(o, 18, 42, "ACRO");
}

/* The font the sample is drawn with; read again only when another is asked for */
static void sample_font(op_t *p) {
    char want[sizeof p->src_is], names[OSD_FONT_TRIES][OSD_NAME_MAX];
    snprintf(want, sizeof want, "%d/%s", p->chars == OSD_FONT_FILE, p->chars == OSD_FONT_FILE ? p->look.font : "");
    if (!strcmp(want, p->src_is)) return;
    snprintf(p->src_is, sizeof p->src_is, "%s", want);
    osd_src_free(&p->src);
    osd_sheet_free(&p->skin.sheet);
    p->note[0] = p->bad[0] = 0;
    if (p->chars == OSD_FONT_FILE) {
        const int there = g_card_there(g_card), tries = there ? osd_font_names(OSD_FC('B', 'T', 'F', 'L'), p->look.font, names) : 0;
        for (int i = 0; i < tries; i++) {
            char path[300];
            const char *why = NULL;
            size_t n = 0;
            snprintf(path, sizeof path, "%s/%s/%s", g_card, OSD_FONTS, names[i]);
            uint8_t *b = osd_read_whole(path, &n);
            const int ok = b && osd_bmp_parse(b, n, &p->src, &why) == 0;
            free(b);
            if (ok) { snprintf(p->note, sizeof p->note, "%s", names[i]); return; }
            if (why && !p->bad[0]) snprintf(p->bad, sizeof p->bad, "Refused: %s", why);
        }
        snprintf(p->note, sizeof p->note, there ? "No font for it on the card: built-in" : "No SD card: built-in font");
    }
    if (osd_src_builtin(&p->src, 0) < 0) p->src_is[0] = 0;
}

static void draw_sample(tg_ui *ui, op_t *p, int x0, int y0, int w, int part) {
    const int by = TG_UI_W / w, sw = TG_UI_W / by, sh = TG_UI_H / by;
    uint32_t *const px = tg_ui_pixels(ui);
    for (int y = 0; y < TG_UI_H; y++) memset(g_luma + (size_t)y * TG_UI_W, y < 480 ? 150 - y / 12 : 60 + (y - 480) / 12, TG_UI_W);
    p->crop_x = 0; p->crop_y = TG_UI_H - part;
    if (p->on) {
        ofdm_osd_t o;
        sample_grid(&o);
        const osd_geom_t g = osd_geom(TG_UI_W, TG_UI_H, o.cols, o.rows, &p->look);
        p->crop_x = g.x0; p->crop_y = within(g.y0 + 16 * g.ch, 0, TG_UI_H - part);      /* the last four rows */
        p->skin.chars = p->chars;
        sample_font(p);
        if (p->chars && p->src.lum && (p->skin.sheet.cw != g.cw || p->skin.sheet.ch != g.ch || !p->skin.sheet.px ||
                                       p->skin.look.bright != p->look.bright || p->skin.look.outline != p->look.outline)) {
            osd_sheet_free(&p->skin.sheet);
            osd_sheet_make(&p->skin.sheet, &p->src, g.cw, g.ch, osd_luma(&p->look), p->look.outline);
        }
        p->skin.look = p->look;
        osd_prepare(&o, 1, &p->look);
        osd_draw_rows(g_luma, TG_UI_W, TG_UI_W, TG_UI_H, &o, &p->skin, 0, TG_UI_H, 1);
    }
    for (int y = 0; y < sh; y++)
        for (int x = 0; x < sw; x++) {
            int sum = 0;
            for (int k = 0; k < by * by; k++) sum += g_luma[(size_t)(y * by + k / by) * TG_UI_W + (size_t)(x * by + k % by)];
            const uint32_t v = (uint32_t)(sum / (by * by));
            px[(size_t)(y0 + y) * TG_UI_W + (size_t)(x0 + x)] = 0xff000000u | v << 16 | v << 8 | v;
        }
    /* as large as in the picture: the corner with the battery */
    for (int y = 0; y < part; y++)
        for (int x = 0; x < sw; x++) {
            const uint32_t v = g_luma[(size_t)(p->crop_y + y) * TG_UI_W + (size_t)(p->crop_x + x)];
            px[(size_t)(y0 + sh + 60 + y) * TG_UI_W + (size_t)(x0 + x)] = 0xff000000u | v << 16 | v << 8 | v;
        }
    tg_ui_text(ui, TG_FONT_SMALL, x0, y0 + sh + 60 - tg_ui_line_height(ui, TG_FONT_SMALL) - 6, "Bottom left, full size", C_GREY);
}

/* ---- the screens ---- */
static void fit(tg_ui *ui, int right, int left, int y, const char *s, uint32_t c) {      /* set to the right, smaller if it is long */
    const int font = tg_ui_text_width(ui, TG_FONT_STRONG, s) <= right - left ? TG_FONT_STRONG : TG_FONT_SMALL;
    char t[OSD_NAME_MAX];
    snprintf(t, sizeof t, "%s", s);
    for (size_t n = strlen(t); n > 4 && tg_ui_text_width(ui, font, t) > right - left; n--) snprintf(t + n - 4, 4, "...");
    tg_ui_text(ui, font, right - tg_ui_text_width(ui, font, t), y + (tg_ui_line_height(ui, TG_FONT_STRONG) - tg_ui_line_height(ui, font)) / 2, t, c);
}

static void small(tg_ui *ui, int x, int y, int w, const char *s, uint32_t c) {
    char t[96];
    snprintf(t, sizeof t, "%s", s);
    for (size_t n = strlen(t); n > 4 && tg_ui_text_width(ui, TG_FONT_SMALL, t) > w; n--) snprintf(t + n - 4, 4, "...");
    if (t[0]) tg_ui_text(ui, TG_FONT_SMALL, x, y, t, c);
}

static void draw_page(tg_ui *ui, op_t *p, int sel) {
    const int x = PAN_X + (CH_POPUP ? 40 : 60), w = CH_POPUP ? 620 : 860, rh = CH_POPUP ? 66 : 76, top = OY + BAR_H + (CH_POPUP ? 20 : 36);
    const int sx = x + w + 50, sw = CH_POPUP ? 480 : 640, lh = tg_ui_line_height(ui, TG_FONT_SMALL);
    page_frame(ui, "OSD", "UP/DOWN  choose     LEFT/RIGHT  change     BACK  channel list");
    for (int r = 0; r < ROWS; r++) {
        const int y = top + r * rh, on = r == sel, ty = y + (rh - 6 - tg_ui_line_height(ui, TG_FONT_STRONG)) / 2;
        const int opens = r == R_ELEMENTS || r == R_AREAS;
        char v[OSD_NAME_MAX];
        row_text(p, r, v, sizeof v);
        if (on) tg_ui_rect(ui, x - 20, y, w + 40, rh - 6, 0, C_SEL);
        tg_ui_text(ui, TG_FONT_STRONG, x, ty, LABEL[r], on ? C_WHITE : C_GREY);
        if (r == R_RESET) { if (on) fit(ui, x + w, x + w - 60, ty, "OK", C_RULE); continue; }
        if (!opens) tg_ui_text(ui, TG_FONT_STRONG, x + (CH_POPUP ? 250 : 340), ty, "<", on ? C_RULE : C_DIM);
        tg_ui_text(ui, TG_FONT_STRONG, x + w - 18, ty, ">", on ? C_RULE : C_DIM);
        fit(ui, x + w - 34, x + (CH_POPUP ? 280 : 370), ty, v, r == R_FONT && p->chars != OSD_FONT_FILE ? C_GREY : C_WHITE);
    }
    tg_ui_text(ui, TG_FONT_SMALL, sx, top, "A sample, not your quad's OSD", C_GREY);
    draw_sample(ui, p, sx, top + lh + 8, sw, CH_POPUP ? 180 : 220);
    const int below = top + lh + 8 + sw * 9 / 16 + 60 + (CH_POPUP ? 180 : 220) + 16;
    if (p->failed) small(ui, sx, below, sw, "Could not be stored", C_AMBER);
    else if (p->on) {
        small(ui, sx, below, sw, p->bad, C_AMBER);
        small(ui, sx, below + (p->bad[0] ? lh + 4 : 0), sw, p->note, C_GREY);
    }
    tg_ui_present(ui);
}

/* What is not shown: the elements in two columns, or the nine areas as they lie on the picture. PAGE_LIST: back */
static int hide_page(tg_ui *ui, op_t *p, int areas) {
    const int n = areas ? 9 : OSD_EL_COUNT, cols = areas ? 3 : 2, x = PAN_X + (CH_POPUP ? 40 : 60), w = PAN_W - (CH_POPUP ? 80 : 120);
    const int cw = w / cols, rh = areas ? (CH_POPUP ? 180 : 200) : (CH_POPUP ? 84 : 92), top = OY + BAR_H + 90;
    unsigned *const set = areas ? &p->look.areas : &p->look.hide;
    for (int sel = 0;;) {
        page_frame(ui, areas ? "OSD: HIDE AREAS" : "OSD: HIDE ELEMENTS", "Joystick  choose     OK  show or hide     BACK  OSD");
        tg_ui_text(ui, TG_FONT_SMALL, x, OY + BAR_H + 30, areas ? "Nothing is shown there, warnings neither. With any flight controller." :
                   "Known by Betaflight's symbols, not with INAV or ArduPilot: hide areas there.", C_GREY);
        for (int i = 0; i < n; i++) {
            static const char *const AREA[9] = { "Top left", "Top", "Top right", "Left", "Middle", "Right", "Bottom left", "Bottom", "Bottom right" };
            const int cx = x + i % cols * cw, y = top + i / cols * rh, gone = *set >> i & 1u, h = rh - 8;
            const int ty = y + (h - tg_ui_line_height(ui, TG_FONT_STRONG)) / 2;
            tg_ui_rect(ui, cx, y, cw - 8, h, 0, i == sel ? C_SEL : areas ? C_BAR : C_PANEL);
            tg_ui_text(ui, TG_FONT_STRONG, cx + 20, ty, areas ? AREA[i] : EL_LABEL[i], gone ? C_GREY : C_WHITE);
            const char *const s = gone ? "Hidden" : "Shown";
            tg_ui_text(ui, TG_FONT_SMALL, cx + cw - 28 - tg_ui_text_width(ui, TG_FONT_SMALL, s),
                       y + (h - tg_ui_line_height(ui, TG_FONT_SMALL)) / 2 + (areas ? 50 : 0), s, gone ? C_AMBER : C_GREEN);
        }
        if (p->failed) tg_ui_text(ui, TG_FONT_SMALL, x, OY + OH - 110, "Could not be stored", C_AMBER);
        tg_ui_present(ui);
        const int k = tg_ui_key(ui, -1);
        if (k == TG_UI_EXIT) return PAGE_EXIT;
        if (k == TG_UI_BACK) return PAGE_LIST;
        if (k == TG_UI_UP && sel >= cols) sel -= cols;
        else if (k == TG_UI_DOWN && sel + cols < n) sel += cols;
        else if (k == TG_UI_LEFT && sel % cols) sel--;
        else if (k == TG_UI_RIGHT && sel % cols < cols - 1 && sel + 1 < n) sel++;
        else if (k == TG_UI_OK) { *set ^= 1u << sel; op_store(p); }
    }
}

int osd_page(tg_ui *ui, const page_env_t *env) {
    static op_t p;                      /* large */
    int sel = 0, ret = PAGE_LIST;
    op_load(&p, env);
    draw_page(ui, &p, sel);
    for (;;) {
        const int k = tg_ui_key(ui, -1);
        if (k == TG_UI_EXIT) { ret = PAGE_EXIT; break; }
        if (k == TG_UI_BACK) break;
        if (k == TG_UI_NONE) continue;
        if (k == TG_UI_UP && sel > 0) sel--;
        else if (k == TG_UI_DOWN && sel < ROWS - 1) sel++;
        else if (k == TG_UI_OK || k == TG_UI_RIGHT || k == TG_UI_LEFT) {
            if ((sel == R_ELEMENTS || sel == R_AREAS) && k != TG_UI_LEFT) {
                if (hide_page(ui, &p, sel == R_AREAS) == PAGE_EXIT) { ret = PAGE_EXIT; break; }
            } else if (sel == R_RESET) {
                if (k == TG_UI_OK) { p.look = OSD_LOOK_DEFAULT; op_store(&p); }     /* osd.conf's: the two settings stay */
            } else op_step(&p, sel, k == TG_UI_LEFT ? -1 : 1);
        }
        draw_page(ui, &p, sel);
    }
    op_done(&p);
    return ret;
}

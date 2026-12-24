/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* kit.h: how OpenOFDM's own screens look, in one place: colours, places, what is in focus, what the keys do. All pages use
 * these and nothing of their own, so that a row, a button or a question looks and works the same everywhere.
 *
 * Made for goggles: seen through lenses, moved with a joystick. Text that has to be read is never smaller than
 * TG_FONT_BODY; TG_FONT_SMALL is for tags only. One thing is in focus, always drawn the same way
 * (kit_focus); a state ("last", "Hidden") is a word, never only a colour. */
#ifndef OPEN_OFDM_KIT_H
#define OPEN_OFDM_KIT_H
#include <fcntl.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#if defined(__linux__) && !defined(TG_HOST)
#include <linux/input.h>
#include <sys/ioctl.h>
#endif

#include "tg_contract.h"
#include "tg_open_ofdm_contract.h"
#include "tg_ui.h"

#define K_BG     0xff0e1316u
#define K_PANEL  0xff182126u
#define K_RAISED 0xff24303au
#define K_LINE   0xff43525cu
#define K_TEXT   0xfff4f7f8u
#define K_MUTED  0xffb8c4cau
#define K_OFF    0xff78868eu
#define K_ACCENT 0xff65d9efu
#define K_FOCUS  0xff164049u
#define K_GOOD   0xff65d68au
#define K_WARN   0xffffd166u
#define K_BAD    0xffff7777u
#define K_BADBG  0xff4a2024u

#define K_R      14                     /* corners: of rows, cards, buttons */
#define K_R_BIG  28                     /* of panels that lie over something */

/* Where a page goes. Goggles 3: the whole screen, on the video plane. Goggles N3: its stock live view keeps the video plane
 * ("video plane busy"), so the page is a card over DJI's menu that core.display shows (tg_ui_open_popup, as the Analog mod's
 * channel page, tinkerglass-mod-analog#33). The card is the canvas' rectangle OX, OY, OW x OH; the rest is not shown. */
#define CH_POPUP (TG_TUNE_LAYOUT == 2)
#if CH_POPUP
#define OX      340                     /* the library's card (ui_internal.h POP_*) */
#define OY      70
#define OW      1240
#define OH      940
#define K_X     (OX + 48)
#define K_W     (OW - 96)
#define K_HEAD  (OY + 28)
#define K_TOP   (OY + 124)
#define K_FOOT  (OY + OH - 74)
#else
#define OX      0
#define OY      0
#define OW      TG_UI_W
#define OH      TG_UI_H
#define K_X     96
#define K_W     (TG_UI_W - 2 * K_X)
#define K_HEAD  48
#define K_TOP   156
#define K_FOOT  984
#endif
#define K_END   (K_FOOT - 28)           /* the content's last line */

/* ---- text ---- */
static inline int kit_w(tg_ui *ui, int font, const char *s) { return tg_ui_text_width(ui, font, s); }
static inline int kit_mid(tg_ui *ui, int font, int y, int h) { return y + (h - tg_ui_line_height(ui, font)) / 2 + 2; }
/* Within w: what is too long ends in dots. The width it took */
static inline int kit_text(tg_ui *ui, int font, int x, int y, int w, const char *s, uint32_t c) {
    char t[256];
    snprintf(t, sizeof t, "%s", s);
    for (size_t n = strlen(t); n > 4 && kit_w(ui, font, t) > w; n--) {
        while (n > 5 && ((unsigned char)t[n - 4] & 0xc0u) == 0x80u) n--;       /* not into a character */
        snprintf(t + n - 4, 4, "...");
    }
    return t[0] ? tg_ui_text(ui, font, x, y, t, c) : 0;
}
static inline void kit_right(tg_ui *ui, int font, int right, int y, const char *s, uint32_t c) { if (s[0]) tg_ui_text(ui, font, right - kit_w(ui, font, s), y, s, c); }
static inline void kit_centre(tg_ui *ui, int font, int x, int w, int y, const char *s, uint32_t c) { if (s[0]) tg_ui_text(ui, font, x + (w - kit_w(ui, font, s)) / 2, y, s, c); }
/* Broken at spaces, `most` lines at the most; where the next line would be */
static inline int kit_wrap(tg_ui *ui, int font, int x, int y, int w, int most, const char *s, uint32_t c) {
    char t[256];
    for (int l = 0; *s && l < most; l++) {
        size_t fit = 0;
        for (size_t n = 1; n < sizeof t && s[n - 1]; n++) {
            if (s[n] && s[n] != ' ') continue;
            memcpy(t, s, n); t[n] = 0;
            if (fit && kit_w(ui, font, t) > w) break;
            fit = n;
        }
        if (!fit) fit = strlen(s) < sizeof t ? strlen(s) : sizeof t - 1;
        if (l == most - 1) { kit_text(ui, font, x, y, w, s, c); y += tg_ui_line_height(ui, font); break; }
        memcpy(t, s, fit); t[fit] = 0;
        kit_text(ui, font, x, y, w, t, c);
        y += tg_ui_line_height(ui, font);
        for (s += fit; *s == ' ';) s++;
    }
    return y;
}

/* ---- shapes ---- */
static inline void kit_dot(tg_ui *ui, int x, int y, uint32_t c, int cover) {     /* cover: of 16 */
    if (x < 0 || y < 0 || x >= TG_UI_W || y >= TG_UI_H || !cover) return;
    uint32_t *const p = tg_ui_pixels(ui) + (size_t)y * TG_UI_W + x, d = *p;
    uint32_t o = 0;
    for (int s = 0; s < 24; s += 8) o |= ((((c >> s) & 255u) * (uint32_t)cover + ((d >> s) & 255u) * (uint32_t)(16 - cover)) / 16u) << s;
    const uint32_t a = d >> 24, b = 255u * (uint32_t)cover / 16u;
    *p = o | (a > b ? a : b) << 24;
}
enum { KIT_LEFT, KIT_RIGHT, KIT_UP, KIT_DOWN };
/* A triangle that points somewhere, r from its middle to its tip */
static inline void kit_tri(tg_ui *ui, int cx, int cy, int r, int to, uint32_t c) {
    for (int y = -r; y < r; y++) for (int x = -r; x < r; x++) {
        int in = 0;
        for (int k = 0; k < 16; k++) {
            const int fx = 8 * x + 2 * (k & 3) + 1, fy = 8 * y + 2 * (k >> 2) + 1, R = 8 * r;
            const int along = to == KIT_RIGHT ? fx : to == KIT_LEFT ? -fx : to == KIT_DOWN ? fy : -fy, across = to == KIT_LEFT || to == KIT_RIGHT ? fy : fx;
            in += along > -R * 6 / 10 && (across < 0 ? -across : across) * 16 < (R - along) * 10;
        }
        kit_dot(ui, cx + x, cy + y, c, in);
    }
}
static inline void kit_fill(tg_ui *ui, int x, int y, int w, int h, uint32_t c) {      /* sharp corners, and through what was there: also clears */
    uint32_t *const px = tg_ui_pixels(ui);
    for (int l = y < 0 ? 0 : y; l < y + h && l < TG_UI_H; l++) for (int k = x < 0 ? 0 : x; k < x + w && k < TG_UI_W; k++) px[(size_t)l * TG_UI_W + (size_t)k] = c;
}
/* The one look of what the keys act on */
static inline void kit_focus(tg_ui *ui, int x, int y, int w, int h) {
    tg_ui_rect(ui, x, y, w, h, K_R, K_FOCUS);
    tg_ui_outline(ui, x, y, w, h, K_R, 5, K_ACCENT);
}
/* rest: its colour without the focus, 0: none */
static inline void kit_row(tg_ui *ui, int x, int y, int w, int h, int on, uint32_t rest) {
    if (on) kit_focus(ui, x, y, w, h);
    else if (rest) tg_ui_rect(ui, x, y, w, h, K_R, rest);
}
/* A word in a small frame; its width */
static inline int kit_tag(tg_ui *ui, int x, int y, const char *s, uint32_t c) {
    const int w = kit_w(ui, TG_FONT_SMALL, s) + 24, h = tg_ui_line_height(ui, TG_FONT_SMALL) + 4;
    tg_ui_outline(ui, x, y, w, h, h / 2, 2, c);
    tg_ui_text(ui, TG_FONT_SMALL, x + 12, y + 3, s, c);
    return w;
}
static inline void kit_bar(tg_ui *ui, int x, int y, int w, int h, int part, int of, uint32_t c) {
    tg_ui_rect(ui, x, y, w, h, h / 2, K_LINE);
    const int f = of > 0 ? (int)((int64_t)w * (part < 0 ? 0 : part > of ? of : part) / of) : 0;
    if (f >= h) tg_ui_rect(ui, x, y, f, h, h / 2, c);
}
static inline void kit_scroll(tg_ui *ui, int x, int y, int h, int first, int shown, int n) {
    if (n <= shown) return;
    const int k = h * shown / n < 40 ? 40 : h * shown / n;
    tg_ui_rect(ui, x, y, 8, h, 4, K_PANEL);
    tg_ui_rect(ui, x, y + (h - k) * first / (n - shown), 8, k, 4, K_MUTED);
}
static inline void kit_button(tg_ui *ui, int x, int y, int w, int h, const char *s, int on, int bad) {
    if (on && bad) { tg_ui_rect(ui, x, y, w, h, K_R, K_BADBG); tg_ui_outline(ui, x, y, w, h, K_R, 5, K_BAD); }
    else kit_row(ui, x, y, w, h, on, K_RAISED);
    kit_centre(ui, TG_FONT_STRONG, x, w, kit_mid(ui, TG_FONT_STRONG, y, h), s, on ? K_TEXT : K_MUTED);
}
/* On or off, as a switch with its word before it, set to the right */
static inline void kit_switch(tg_ui *ui, int right, int y, int h, int is) {
    const int w = 76, k = 40, x = right - w, t = y + (h - k) / 2;
    tg_ui_rect(ui, x, t, w, k, k / 2, is ? K_ACCENT : K_LINE);
    tg_ui_rect(ui, is ? x + w - k + 5 : x + 5, t + 5, k - 10, k - 10, (k - 10) / 2, is ? K_BG : K_MUTED);
    kit_right(ui, TG_FONT_STRONG, x - 18, kit_mid(ui, TG_FONT_STRONG, y, h), is ? "On" : "Off", is ? K_TEXT : K_MUTED);
}
/* One of several values, set to the right; in focus with the two arrows that change it */
static inline void kit_choice(tg_ui *ui, int left, int right, int y, int h, const char *s, int on, uint32_t c) {
    const int font = kit_w(ui, TG_FONT_STRONG, s) <= right - left - 80 ? TG_FONT_STRONG : TG_FONT_BODY;
    char t[256];
    snprintf(t, sizeof t, "%s", s);
    for (size_t n = strlen(t); n > 4 && kit_w(ui, font, t) > right - left - 80; n--) snprintf(t + n - 4, 4, "...");
    const int w = kit_w(ui, font, t);
    kit_tri(ui, right - 12, y + h / 2, 13, KIT_RIGHT, on ? K_ACCENT : K_MUTED);
    kit_tri(ui, right - 40 - w - 28, y + h / 2, 13, KIT_LEFT, on ? K_ACCENT : K_MUTED);
    tg_ui_text(ui, font, right - 40 - w, kit_mid(ui, font, y, h), t, c);
}

/* ---- the page ---- */
/* Empty, with its title and, at the right, what it is about */
static inline void kit_page(tg_ui *ui, const char *title, const char *about) {
#if CH_POPUP
    tg_ui_rect(ui, OX, OY, OW, OH, 40, K_BG);
#else
    kit_fill(ui, 0, 0, TG_UI_W, TG_UI_H, K_BG);
#endif
    const int w = tg_ui_text(ui, TG_FONT_TITLE, K_X, K_HEAD, title, K_TEXT);
    if (about && about[0]) {
        const int room = K_W - w - 60, tw = kit_w(ui, TG_FONT_BODY, about), y = K_HEAD + tg_ui_line_height(ui, TG_FONT_TITLE) - tg_ui_line_height(ui, TG_FONT_BODY) - 6;
        kit_text(ui, TG_FONT_BODY, K_X + K_W - (tw < room ? tw : room), y, room, about, K_MUTED);
    }
}
/* What the keys do, "OK|Watch|<>|Change|BACK|Close": a key's cap, then its word. <> ^v and <>^v are the joystick */
static inline void kit_keys_at(tg_ui *ui, int x, int y, const char *s) {
    const int h = 52;
    char t[64];
    for (int word = 0; *s; word = !word) {
        size_t n = strcspn(s, "|");
        snprintf(t, sizeof t, "%.*s", (int)n, s);
        s += n + (s[n] == '|');
        if (word) { x += tg_ui_text(ui, TG_FONT_BODY, x + 14, kit_mid(ui, TG_FONT_BODY, y, h) - 1, t, K_MUTED) + 14 + 48; continue; }
        const int stick = strchr("<>^", t[0]) != NULL, w = stick ? 24 + 30 * (int)strlen(t) : kit_w(ui, TG_FONT_BODY, t) + 32;
        tg_ui_rect(ui, x, y, w, h, 10, K_RAISED);
        tg_ui_outline(ui, x, y, w, h, 10, 2, K_LINE);
        if (!stick) tg_ui_text(ui, TG_FONT_BODY, x + 16, kit_mid(ui, TG_FONT_BODY, y, h) - 1, t, K_TEXT);
        else for (int i = 0; t[i]; i++) kit_tri(ui, x + 27 + 30 * i, y + h / 2, 11, t[i] == '<' ? KIT_LEFT : t[i] == '>' ? KIT_RIGHT : t[i] == '^' ? KIT_UP : KIT_DOWN, K_TEXT);
        x += w;
    }
}
static inline void kit_keys(tg_ui *ui, const char *s) { kit_keys_at(ui, K_X, K_FOOT, s); }

/* A panel over the page, which goes dark behind it: a question, or a word while something is done */
#define KIT_ASK_W (CH_POPUP ? 960 : 1080)
#define KIT_ASK_H 460
#define KIT_ASK_X (OX + (OW - KIT_ASK_W) / 2)
#define KIT_ASK_Y (OY + (OH - KIT_ASK_H) / 2)
/* A question or a notice over whatever is on the screen: a popup of just its size. Tried again: core.display's word that
 * it is shown sometimes does not come (seen 2026-12-24, while Analog drew its picture) */
static inline tg_ui *kit_open_note(const char *app) {
    tg_ui *ui = NULL;
    for (int i = 0; i < 4 && !ui; i++) {
        if (i) usleep(300 * 1000);
        ui = tg_ui_open_popup_at(app, KIT_ASK_X, KIT_ASK_Y, KIT_ASK_W, KIT_ASK_H);
    }
    if (ui) kit_fill(ui, KIT_ASK_X, KIT_ASK_Y, KIT_ASK_W, KIT_ASK_H, 0);      /* its corners are round */
    return ui;
}
static inline void kit_dim(tg_ui *ui) {
    uint32_t *const px = tg_ui_pixels(ui);
    for (size_t i = 0; i < (size_t)TG_UI_W * TG_UI_H; i++) px[i] = (px[i] & 0xff000000u) | ((px[i] >> 2) & 0x3f3f3fu);
}
static inline void kit_panel(tg_ui *ui, const char *title, const char *text) {
    tg_ui_rect(ui, KIT_ASK_X, KIT_ASK_Y, KIT_ASK_W, KIT_ASK_H, K_R_BIG, K_PANEL);
    tg_ui_outline(ui, KIT_ASK_X, KIT_ASK_Y, KIT_ASK_W, KIT_ASK_H, K_R_BIG, 2, K_LINE);
    kit_wrap(ui, kit_w(ui, TG_FONT_TITLE, title) <= KIT_ASK_W - 96 ? TG_FONT_TITLE : TG_FONT_STRONG, KIT_ASK_X + 48, KIT_ASK_Y + 40, KIT_ASK_W - 96, 2, title, K_TEXT);
    kit_wrap(ui, TG_FONT_BODY, KIT_ASK_X + 48, KIT_ASK_Y + 144, KIT_ASK_W - 96, 3, text, K_MUTED);
}
static inline void kit_note(tg_ui *ui, const char *title, const char *text, const char *keys) {
    kit_panel(ui, title, text);
    if (keys) kit_keys_at(ui, KIT_ASK_X + 48, KIT_ASK_Y + KIT_ASK_H - 86, keys);
    tg_ui_present(ui);
}
/* 1: yes, 0: no (or BACK), -1: leave everything. With bad (something is lost) No is in focus first */
static inline int kit_ask(tg_ui *ui, const char *title, const char *text, const char *yes, const char *no, int bad) {
    const int bw = (KIT_ASK_W - 96 - 32) / 2, x = KIT_ASK_X + 48, y = KIT_ASK_Y + KIT_ASK_H - 140;
    kit_dim(ui);
    for (int on = !bad;;) {
        kit_panel(ui, title, text);
        kit_button(ui, x, y, bw, 92, no, !on, 0);
        kit_button(ui, x + bw + 32, y, bw, 92, yes, on, bad);
        tg_ui_present(ui);
        const int k = tg_ui_key(ui, -1);
        if (k == TG_UI_EXIT) return -1;
        if (k == TG_UI_BACK) return 0;
        if (k == TG_UI_OK) return on;
        if (k == TG_UI_LEFT) on = 0;
        else if (k == TG_UI_RIGHT) on = 1;
    }
}

/* A picture (0xffRRGGBB) of sw x sh at x, y in w x h, with round corners */
static inline void kit_image(tg_ui *ui, int x, int y, int w, int h, const uint32_t *src, int sw, int sh, int r) {
    uint32_t *const px = tg_ui_pixels(ui);
    for (int l = 0; l < h; l++) for (int k = 0; k < w; k++) {
        const int cx = k < r ? r - k : k >= w - r ? k - (w - r - 1) : 0, cy = l < r ? r - l : l >= h - r ? l - (h - r - 1) : 0;
        if (cx && cy && cx * cx + cy * cy > r * r) continue;
        const int fx = (int)((int64_t)k * ((sw - 1) * 256) / (w - 1)), fy = (int)((int64_t)l * ((sh - 1) * 256) / (h - 1));
        const int ix = fx >> 8, iy = fy >> 8, ax = fx & 255, ay = fy & 255, jx = ix + 1 < sw ? ix + 1 : ix, jy = iy + 1 < sh ? iy + 1 : iy;
        const uint32_t a = src[iy * sw + ix], b = src[iy * sw + jx], c = src[jy * sw + ix], d = src[jy * sw + jx];
        uint32_t o = 0xff000000u;
        for (int s = 0; s < 24; s += 8) {
            const int t = (int)((a >> s) & 255u) * (256 - ax) + (int)((b >> s) & 255u) * ax, u = (int)((c >> s) & 255u) * (256 - ax) + (int)((d >> s) & 255u) * ax;
            o |= (uint32_t)((t * (256 - ay) + u * ay) >> 16) << s;
        }
        px[(size_t)(y + l) * TG_UI_W + (size_t)(x + k)] = o;
    }
}

/* A page acts when a key goes down. Were it closed at once, DJI's UI would get the key coming up and open its menu */
static inline void kit_keys_up(void) {
#if defined(__linux__) && !defined(TG_HOST)
    static const struct { const char *dev; int code; } K[] = {
        { TG_KEY_OK_DEV, TG_KEY_OK_CODE }, { TG_KEY_BACK_DEV, TG_KEY_BACK_CODE }, { TG_KEY_UP_DEV, TG_KEY_UP_CODE },
        { TG_KEY_DOWN_DEV, TG_KEY_DOWN_CODE }, { TG_KEY_LEFT_DEV, TG_KEY_LEFT_CODE }, { TG_KEY_RIGHT_DEV, TG_KEY_RIGHT_CODE } };
    for (int i = 0, down = 1; i < 150 && down; i++) {          /* 3 s at most */
        down = 0;
        for (size_t k = 0; k < sizeof K / sizeof K[0]; k++) {
            char p[64];
            uint8_t bits[KEY_MAX / 8 + 1] = { 0 };
            snprintf(p, sizeof p, "%s/%s", TG_PATH_INPUT_DIR, K[k].dev);
            const int fd = open(p, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
            if (fd < 0) continue;
            if (ioctl(fd, EVIOCGKEY(sizeof bits), bits) >= 0) down |= bits[K[k].code / 8] >> (K[k].code & 7) & 1;
            close(fd);
        }
        if (down || i) usleep(20000);                          /* once more after it came up: it is on its way to the readers */
    }
#endif
}
static inline void kit_close(tg_ui *ui) { kit_keys_up(); tg_ui_close(ui); }
#endif

/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * recordings.c — the lossless recordings on the card: a list with small pictures, the one in focus moving beside it. OK
 * watches it ("open_ofdm_view play", view/play.c); at the right also "Make MP4" ("open_ofdm_view convert",
 * view/convert_run.h; BACK stops it) and "Delete".
 *
 * In the channel list on the Goggles 3, and on the mod's page. On the N3, where neither the video encoder nor the player
 * was tried yet, only with convert= in data/open_ofdm/dev.conf (docs/RECORDINGS.md).
 *   --from-channels    BACK goes back to the channel list
 *   --at 6             back from the player, on this one; --unplayable 6: which could not show it
 *   --bar 6            the player's controls, a popup over its picture (view/play.h says what the two tell each other)
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/prctl.h>
#endif

#include "tg_contract.h"
#include "tg_open_ofdm_contract.h"
#include "tg_ui.h"
#include "tgc.h"
#include "paths.h"
#include "../view/cells_file.h"
#include "../view/cells_list.h"
#include "../view/convert_run.h"
#include "../view/dev_conf.h"
#include "../view/play.h"
#include "kit.h"

#define MOST     200
#define TERM_MS  8000                   /* a conversion that was told to stop ends within this, else it is ended */
#define FROM_ENV "OPEN_OFDM_REC_FROM"   /* "channels": where BACK goes, kept over the player */

typedef struct { char state[16], kind[8], file[64], why[128]; int percent, left; } now_t;

static const char *folder(void) {
#ifdef TG_HOST
    if (getenv("OFDM_CELLS_DIR")) return getenv("OFDM_CELLS_DIR");
#endif
    return CELLS_FOLDER;
}
static void backend(char *out, size_t n) {
    char p[300], text[4096];
    const char *data = getenv("TG_DATA_DIR");
    snprintf(out, n, "auto");
    if (data && *data) snprintf(p, sizeof p, "%s/%s", data, OFDM_DEV_FILE);
    else snprintf(p, sizeof p, "%s", OFDM_DEV_PATH);
    if (tgc_read(p, text, sizeof text) >= 0) ofdm_conf_value(text, "convert", out, n);
    if (!*out || !strcmp(out, "1")) snprintf(out, n, "auto");
}

/* Why the list is empty. With a computer on the USB port the card is the computer's, not the goggles' (as in stock) */
static const char *empty(const char **hint) {
    struct stat a, b;
    char lun[300];
    *hint = NULL;
    if (stat(CELLS_CARD, &a) == 0 && stat(CELLS_CARD "/..", &b) == 0 && a.st_dev != b.st_dev) return "No lossless recording on the card.";
    if (tgc_read(CELLS_USB_LUN, lun, sizeof lun) > 0 && lun[0] != '\n') {
        *hint = "Unplug the USB cable, then the list fills by itself.";
        return "The computer has the SD card.";
    }
    return "No SD card.";
}

/* ---- small pictures: "open_ofdm_view thumbs" makes them, one after the other, those in sight first ---- */
#define KEEP   16                       /* recordings whose picture is kept */
#define SHOTS  8                        /* pictures of the one in focus, shown in turn */
#define SMALL_W 224
#define SMALL_H 126
typedef struct {
    pid_t    pid;
    int      in, out;
    int      asked, permille;           /* one at a time; asked < 0: none */
    size_t   got;                       /* bytes of the answer */
    union { thumb_t t; uint8_t b[sizeof(thumb_t) + THUMB_W * THUMB_H * 4]; } a;
    struct { int number, ok, ms; unsigned used; uint32_t px[SMALL_W * SMALL_H]; } keep[KEEP];
    unsigned clock;
    int      focus, n, tried;           /* the pictures of this one: so many are there, so many were asked for */
    uint32_t shot[SHOTS][THUMB_W * THUMB_H];
} thumbs_t;
static thumbs_t g_th;

static void thumbs_start(thumbs_t *t) {
    int to[2], from[2];
    char bin[256];
    t->pid = -1; t->in = t->out = -1; t->asked = -1; t->focus = -1;
    for (int i = 0; i < KEEP; i++) t->keep[i].number = -1;
    if (pipe(to) < 0) return;
    if (pipe(from) < 0) { close(to[0]); close(to[1]); return; }
    fcntl(to[1], F_SETFD, FD_CLOEXEC); fcntl(from[0], F_SETFD, FD_CLOEXEC);
    t->pid = fork();
    if (t->pid == 0) {
        dup2(to[0], 0); dup2(from[1], 1);
        close(to[0]); close(from[1]);
        execl(ofdm_view_bin(bin, sizeof bin), "open_ofdm_view", "thumbs", "--dir", folder(), (char *)NULL);
        _exit(127);
    }
    close(to[0]); close(from[1]);
    t->out = to[1]; t->in = from[0];
    fcntl(t->in, F_SETFL, O_NONBLOCK);
}
static void thumbs_stop(thumbs_t *t) {
    if (t->out >= 0) close(t->out);
    if (t->in >= 0) close(t->in);
    if (t->pid > 0) { kill(t->pid, SIGTERM); waitpid(t->pid, NULL, 0); }
    t->pid = -1; t->in = t->out = -1; t->asked = -1;
}
static int kept(const thumbs_t *t, int number) {
    for (int i = 0; i < KEEP; i++) if (t->keep[i].number == number) return i;
    return -1;
}
static void smaller(const uint32_t *s, uint32_t *d) {
    for (int y = 0; y < SMALL_H; y++) for (int x = 0; x < SMALL_W; x++) {
        uint32_t sum[3] = { 0, 0, 0 };
        for (int k = 0; k < 4; k++) {
            const uint32_t p = s[((2 * y + (k >> 1)) * THUMB_H / (2 * SMALL_H)) * THUMB_W + (2 * x + (k & 1)) * THUMB_W / (2 * SMALL_W)];
            for (int c = 0; c < 3; c++) sum[c] += p >> (8 * c) & 255u;
        }
        d[y * SMALL_W + x] = 0xff000000u | (sum[2] / 4) << 16 | (sum[1] / 4) << 8 | sum[0] / 4;
    }
}
static void thumbs_ask(thumbs_t *t, int number, int permille) {
    char l[40];
    const int n = snprintf(l, sizeof l, "%d %d\n", number, permille);
    if (write(t->out, l, (size_t)n) != n) { thumbs_stop(t); return; }
    t->asked = number; t->permille = permille; t->got = 0;
}
/* A step of the work: takes what came, asks for the next. 1: there is something new to draw */
static int thumbs_go(thumbs_t *t, const cells_item_t *it, int n, int first, int rows, int sel) {
    int news = 0;
    if (t->pid <= 0) return 0;
    if (n && t->focus != it[sel].number) { t->focus = it[sel].number; t->n = t->tried = 0; }
    while (t->asked >= 0) {
        const size_t head = sizeof(thumb_t), all = t->got >= head && t->a.t.ok ? sizeof t->a : head;
        if (t->got < all) {
            const ssize_t k = read(t->in, t->a.b + t->got, all - t->got);
            if (k < 0 && (errno == EAGAIN || errno == EINTR)) return news;
            if (k <= 0) { thumbs_stop(t); return news; }
            t->got += (size_t)k;
            continue;
        }
        const uint32_t *const px = (const uint32_t *)(const void *)(t->a.b + head);
        if (t->a.t.magic != THUMB_MAGIC || t->a.t.w != THUMB_W || t->a.t.h != THUMB_H) { thumbs_stop(t); return news; }
        int i = kept(t, t->asked);
        if (i < 0) {
            i = 0;
            for (int k = 1; k < KEEP; k++) if (t->keep[k].used < t->keep[i].used) i = k;
            t->keep[i].number = t->asked; t->keep[i].ok = t->a.t.ok; t->keep[i].ms = t->a.t.ms; t->keep[i].used = ++t->clock;
            if (t->a.t.ok) smaller(px, t->keep[i].px);
        }
        if (t->asked == t->focus && t->a.t.ok && t->n < SHOTS) memcpy(t->shot[t->n++], px, sizeof t->shot[0]);
        t->asked = -1;
        news = 1;
    }
    if (!n) return news;
    if (!t->tried) { thumbs_ask(t, t->focus, 100); t->tried = 1; return news; }
    for (int i = first; i < n && i < first + rows; i++) if (kept(t, it[i].number) < 0) { thumbs_ask(t, it[i].number, 100); return news; }
    if (t->tried < SHOTS && t->n) { thumbs_ask(t, t->focus, 100 + 800 * t->tried / (SHOTS - 1)); t->tried++; }
    return news;
}

/* ---- the page ---- */
#define ROWS    5                       /* in view */
#define LIST_W  (CH_POPUP ? 560 : 860)
#define ROW_GAP 12
#define ROW_H   ((K_END - K_TOP + ROW_GAP) / ROWS - ROW_GAP)
#define SIDE_X  (K_X + LIST_W + (CH_POPUP ? 36 : 56))
#define SIDE_W  (K_X + K_W - SIDE_X)
#define SHOT_H  (SIDE_W * 9 / 16)
#define ACT_H   (CH_POPUP ? 84 : 92)
enum { A_WATCH, A_CONVERT, A_DELETE, ACTIONS };

typedef struct {
    cells_item_t it[MOST];
    int  n, sel, first, act;            /* act: the action in focus, -1: the list */
    int  turn;                          /* which picture of the one in focus */
    char how[16], said[160];            /* the backend; a line about what was just done */
    int  bad;                           /* said is no good news */
} page_t;

static void size_text(char *out, size_t n, double bytes) {
    if (bytes >= 1e9) snprintf(out, n, "%.1f GB", bytes * 1e-9); else snprintf(out, n, "%.0f MB", bytes * 1e-6);
}
static void time_text(char *out, size_t n, int ms) { snprintf(out, n, "%d:%02d", (ms + 500) / 60000, (ms + 500) / 1000 % 60); }

static void draw_row(tg_ui *ui, const page_t *p, int i, int y) {
    const cells_item_t *const it = &p->it[i];
    const int on = i == p->sel, h = ROW_H - 28, w = h * 16 / 9, x = K_X + 14, tx = x + w + 28, k = kept(&g_th, it->number), right = K_X + LIST_W - 28;
    char s[80], b[24];
    kit_row(ui, K_X, y, LIST_W, ROW_H, on && p->act < 0, on ? K_RAISED : K_PANEL);
    if (k >= 0 && g_th.keep[k].ok) kit_image(ui, x, y + 14, w, h, g_th.keep[k].px, SMALL_W, SMALL_H, 8);
    else tg_ui_rect(ui, x, y + 14, w, h, 8, K_BG);
    snprintf(s, sizeof s, "OFDM_%04d", it->number);
    const int block = tg_ui_line_height(ui, TG_FONT_STRONG) + tg_ui_line_height(ui, TG_FONT_BODY), ty = y + (ROW_H - block) / 2;
    const int nw = tg_ui_text(ui, TG_FONT_STRONG, tx, ty, s, on ? K_TEXT : K_MUTED);
    const char *const tag = it->video == 1 ? "MP4" : it->video ? "MOV" : NULL;
    if (tag) kit_tag(ui, CH_POPUP ? tx + nw + 16 : right - kit_w(ui, TG_FONT_SMALL, tag) - 24, ty + 3, tag, K_GOOD);
    size_text(b, sizeof b, (double)it->bytes);
    if (k >= 0 && g_th.keep[k].ok) { char t[16]; time_text(t, sizeof t, g_th.keep[k].ms); snprintf(s, sizeof s, "%s  \xc2\xb7  %s", t, b); }
    else snprintf(s, sizeof s, "%s%s", b, k >= 0 ? "  \xc2\xb7  damaged" : "");
    kit_text(ui, TG_FONT_BODY, tx, ty + tg_ui_line_height(ui, TG_FONT_STRONG), right - tx, s, K_MUTED);
}
static void draw_shot(tg_ui *ui, const page_t *p) {
    if (g_th.n && g_th.focus == p->it[p->sel].number) { kit_image(ui, SIDE_X, K_TOP, SIDE_W, SHOT_H, g_th.shot[p->turn % g_th.n], THUMB_W, THUMB_H, K_R); return; }
    tg_ui_rect(ui, SIDE_X, K_TOP, SIDE_W, SHOT_H, K_R, K_PANEL);
    const int k = kept(&g_th, p->it[p->sel].number), none = g_th.pid <= 0 || (k >= 0 && !g_th.keep[k].ok);
    kit_centre(ui, TG_FONT_BODY, SIDE_X, SIDE_W, kit_mid(ui, TG_FONT_BODY, K_TOP, SHOT_H), none ? "No picture of it" : "Loading...", K_MUTED);
}
static void draw_page(tg_ui *ui, const page_t *p, int keys) {
    char s[120] = "", b[24];
    struct statvfs v;
    if (p->n && statvfs(folder(), &v) == 0) {
        size_text(b, sizeof b, (double)v.f_bavail * (double)v.f_frsize);
        snprintf(s, sizeof s, CH_POPUP ? "%s free" : "%s free on the SD card", b);
    }
    kit_page(ui, "Recordings", s);
    if (!p->n) {
        const char *hint, *why = empty(&hint);
        kit_centre(ui, TG_FONT_TITLE, K_X, K_W, OY + OH / 2 - 100, why, K_TEXT);
        kit_centre(ui, TG_FONT_BODY, K_X, K_W, OY + OH / 2, hint ? hint : "Set Recording to Lossless or Both, then record while you watch a channel.", K_MUTED);
        kit_keys(ui, "BACK|Close");
        tg_ui_present(ui);
        return;
    }
    for (int i = p->first; i < p->n && i < p->first + ROWS; i++) draw_row(ui, p, i, K_TOP + (i - p->first) * (ROW_H + ROW_GAP));
    kit_scroll(ui, K_X + LIST_W + 14, K_TOP, K_END - K_TOP, p->first, ROWS, p->n);
    draw_shot(ui, p);
    if (!keys) return;                                         /* the caller goes on below the picture */
    const char *const label[ACTIONS] = { "Watch", !strcmp(p->how, "mjpeg") ? "Export MOV" : p->it[p->sel].video ? "Export MP4 again" : "Export MP4", "Delete" };
    int y = K_TOP + SHOT_H + 20;
    for (int i = 0; i < ACTIONS; i++, y += ACT_H + 10) {
        const int on = p->act == i, bad = i == A_DELETE;
        if (on && bad) { tg_ui_rect(ui, SIDE_X, y, SIDE_W, ACT_H, K_R, K_BADBG); tg_ui_outline(ui, SIDE_X, y, SIDE_W, ACT_H, K_R, 5, K_BAD); }
        else kit_row(ui, SIDE_X, y, SIDE_W, ACT_H, on, K_PANEL);
        if (i == A_WATCH) kit_tri(ui, SIDE_X + 44, y + ACT_H / 2, 15, KIT_RIGHT, on ? K_ACCENT : K_MUTED);
        kit_text(ui, TG_FONT_STRONG, SIDE_X + (i == A_WATCH ? 76 : 28), kit_mid(ui, TG_FONT_STRONG, y, ACT_H), SIDE_W - 56, label[i], on ? K_TEXT : bad ? K_BAD : K_MUTED);
    }
    if (p->said[0]) kit_text(ui, TG_FONT_BODY, K_X, K_FOOT, K_W, p->said, p->bad ? K_WARN : K_GOOD);
    else if (p->act < 0) kit_keys(ui, "OK|Watch|>|More|BACK|Close");
    else kit_keys(ui, p->act == A_WATCH ? "OK|Watch|BACK|List" : p->act == A_CONVERT ? "OK|Export|BACK|List" : "OK|Delete|BACK|List");
    tg_ui_present(ui);
}

/* ---- the conversion ---- */
static void look(const char *state, now_t *w) {
    char b[600], v[16];
    if (tgc_read(state, b, sizeof b) < 0) return;
    now_t t = { .left = -1 };
    ofdm_conf_value(b, "state", t.state, sizeof t.state);
    ofdm_conf_value(b, "kind", t.kind, sizeof t.kind);
    ofdm_conf_value(b, "file", t.file, sizeof t.file);
    ofdm_conf_value(b, "why", t.why, sizeof t.why);
    if (ofdm_conf_value(b, "percent", v, sizeof v)) t.percent = atoi(v);
    if (ofdm_conf_value(b, "left", v, sizeof v)) t.left = atoi(v);
    *w = t;
}
static void draw_run(tg_ui *ui, const page_t *p, const now_t *w, int stopping) {
    char s[160];
    const int y = K_TOP + SHOT_H + 24, lh = tg_ui_line_height(ui, TG_FONT_BODY), hot = !strcmp(w->state, "wait");
    draw_page(ui, p, 0);
    kit_text(ui, TG_FONT_STRONG, SIDE_X, y, SIDE_W, stopping ? "Stopping..." : !strcmp(w->kind, "MOV") ? "Exporting MOV (Motion JPEG)" : "Exporting MP4", K_TEXT);
    snprintf(s, sizeof s, "%d %%", w->percent);
    kit_right(ui, TG_FONT_STRONG, SIDE_X + SIDE_W, y, s, K_TEXT);
    kit_bar(ui, SIDE_X, y + lh + 14, SIDE_W, 20, w->percent, 100, hot ? K_WARN : K_ACCENT);
    if (hot) snprintf(s, sizeof s, "Too hot: it goes on when the goggles cooled down.");
    else if (w->left >= 0 && w->percent > 0) snprintf(s, sizeof s, w->left < 60 ? "%d s left" : "%d min %02d s left", w->left < 60 ? w->left : w->left / 60, w->left % 60);
    else snprintf(s, sizeof s, "Working out how long it takes...");
    const int to = kit_wrap(ui, TG_FONT_BODY, SIDE_X, y + lh + 50, SIDE_W, 2, s, hot ? K_WARN : K_TEXT);
    kit_wrap(ui, TG_FONT_BODY, SIDE_X, to + 12, SIDE_W, 2, "Keep the goggles on. The original recording stays.", K_MUTED);
    if (!stopping) kit_keys(ui, "BACK|Stop");
    tg_ui_present(ui);
}

/* Runs it to its end; -1: the page is to close too */
static int convert(tg_ui *ui, page_t *p) {
    const int number = p->it[p->sel].number;
    char state[300], file[40], bin[256];
    const char *run = getenv("TG_RUN_DIR");
    now_t w = { .left = -1 };
    snprintf(state, sizeof state, "%s/" CONVERT_STATE, run && *run ? run : "/tmp");
    snprintf(file, sizeof file, "OFDM_%04d.cells", number);
    snprintf(w.file, sizeof w.file, "%s", file);
    unlink(state);
    const pid_t me = getpid(), pid = fork();
    if (pid == 0) {
#if defined(__linux__)
        prctl(PR_SET_PDEATHSIG, SIGTERM);                      /* never on without its page */
#endif
        if (getppid() != me) _exit(1);
        execl(ofdm_view_bin(bin, sizeof bin), "open_ofdm_view", "convert", "--file", file, "--dir", folder(), "--backend", p->how, (char *)NULL);
        _exit(127);
    }
    int st = 0, leave = 0;
    int64_t told = 0;
    while (pid > 0) {
        const pid_t r = waitpid(pid, &st, WNOHANG);
        look(state, &w);
        if (r == pid || r < 0) break;
        draw_run(ui, p, &w, told != 0);
        const int k = tg_ui_key(ui, 300);
        if (!told && (k == TG_UI_EXIT || k == TG_UI_BACK)) {
            const int stop = k == TG_UI_EXIT ? -1 : kit_ask(ui, "Stop the export?", "The unfinished video is deleted. The original recording stays.", "Stop export", "Continue", 1);
            if (stop) { kill(pid, SIGTERM); told = tgc_mono_ms(); leave = stop < 0; }
        }
        if (told && tgc_mono_ms() - told > TERM_MS) kill(pid, SIGKILL);      /* (what it leaves goes at the next start) */
    }
    if (strcmp(w.state, "done") && strcmp(w.state, "stopped") && strcmp(w.state, "failed")) {
        snprintf(w.state, sizeof w.state, told ? "stopped" : "failed");
        snprintf(w.why, sizeof w.why, pid < 0 || (WIFEXITED(st) && WEXITSTATUS(st) == 127) ? "the converter did not start"
                                    : WIFEXITED(st) && WEXITSTATUS(st) == 3 ? "another one runs" : "the converter broke off");
    }
    tgc_log(!strcmp(w.state, "done") ? 'I' : 'W', "open_ofdm_convert", "%s: %s %s %s", file, w.state, w.file, w.why);
    p->bad = !!strcmp(w.state, "done");
    if (!p->bad) snprintf(p->said, sizeof p->said, "Done: %s is on the SD card, in the folder OpenOFDM.", w.file);
    else if (!strcmp(w.state, "stopped")) snprintf(p->said, sizeof p->said, "Export stopped. The original recording stays.");
    else snprintf(p->said, sizeof p->said, "Not exported: %s.", w.why[0] ? w.why : "it ended without a word");
    return leave ? -1 : 0;
}

/* ---- deleting: the recording's own files, never its video ---- */
static int delete(tg_ui *ui, page_t *p) {                      /* -1: the page is to close too */
    const cells_item_t it = p->it[p->sel];
    char title[60], text[200], b[24], f[400];
    size_text(b, sizeof b, (double)it.bytes);
    snprintf(title, sizeof title, "Delete OFDM_%04d?", it.number);
    snprintf(text, sizeof text, "%s are freed on the SD card. %s This cannot be undone.", b,
             it.video == 1 ? "Its MP4 stays." : it.video ? "Its MOV stays." : "There is no video of it yet.");
    const int yes = kit_ask(ui, title, text, "Delete", "Keep", 1);
    if (yes <= 0) return yes;
    int bad = 0;
    for (int k = it.parts; k >= 1 && !bad; k--) {              /* the first part last: what is left stays in the list */
        cells_part_name(f, sizeof f, folder(), it.number, k);
        bad = unlink(f) != 0;
    }
    p->bad = bad;
    if (bad) snprintf(p->said, sizeof p->said, "Not deleted: %s.", strerror(errno));
    else snprintf(p->said, sizeof p->said, "OFDM_%04d is deleted.", it.number);
    tgc_log(bad ? 'W' : 'I', "open_ofdm_recordings", "%s", p->said);
    return 0;
}

/* ---- the player's controls: a popup over its picture ---- */
#define BAR_W   1240
#define BAR_H   214
#define BAR_X   ((TG_UI_W - BAR_W) / 2)
#define BAR_Y   (TG_UI_H - BAR_H - 50)
#define BAR_MS  3000                    /* it goes this long after the last key, while the video runs */
#define HELD_MS 350                     /* keys closer than this are one that is held */
static const int SPEED[] = { 25, 50, 100, 200, 400 };
typedef struct { long long at, all; int paused, speed, ended, there; } play_now_t;

static void draw_bar(tg_ui *ui, const play_now_t *w, int number, int shown) {
    char s[64], a[16], b[16];
    kit_fill(ui, BAR_X, BAR_Y, BAR_W, BAR_H, 0);
    if (!shown) { tg_ui_present(ui); return; }
    const int x = BAR_X + 40, right = BAR_X + BAR_W - 40, y = BAR_Y + 22;
    tg_ui_rect(ui, BAR_X, BAR_Y, BAR_W, BAR_H, K_R_BIG, 0xf50e1316u);
    if (w->paused || w->ended) { tg_ui_rect(ui, x + 2, y + 8, 10, 32, 3, K_WARN); tg_ui_rect(ui, x + 20, y + 8, 10, 32, 3, K_WARN); }
    else kit_tri(ui, x + 16, y + 24, 17, KIT_RIGHT, K_ACCENT);
    time_text(a, sizeof a, (int)w->at); time_text(b, sizeof b, (int)w->all);
    snprintf(s, sizeof s, "%s / %s", a, b);
    const int tw = tg_ui_text(ui, TG_FONT_STRONG, x + 56, y, s, K_TEXT);
    snprintf(s, sizeof s, "OFDM_%04d", number);
    tg_ui_text(ui, TG_FONT_BODY, x + 56 + tw + 40, y, s, K_MUTED);
    if (w->ended) snprintf(s, sizeof s, "Finished");
    else if (w->speed != 100) snprintf(s, sizeof s, w->speed < 100 ? w->speed == 25 ? "%s1/4 speed" : "%s1/2 speed" : w->speed == 200 ? "%s2x speed" : "%s4x speed", w->paused ? "Paused, " : "");
    else snprintf(s, sizeof s, "%s", w->paused ? "Paused" : "");
    kit_right(ui, TG_FONT_STRONG, right, y, s, K_WARN);
    kit_bar(ui, x, BAR_Y + 96, right - x, 16, (int)(w->at / 10), (int)(w->all / 10), K_ACCENT);
    const int dot = w->all > 0 ? (int)((right - x - 16) * (w->at > w->all ? w->all : w->at) / w->all) : 0;
    tg_ui_rect(ui, x + dot - 7, BAR_Y + 89, 30, 30, 15, K_TEXT);
    /* each key keeps its place, whatever it does now */
    static const int COL[4] = { 0, 250, 510, 790 };
    const char *const key[4] = { w->ended ? "OK|Replay" : w->paused ? "OK|Play" : "OK|Pause", w->ended ? "<|5 sec" : "<>|5 sec",
                                 w->ended ? NULL : w->paused ? "^v|1 frame" : "^v|Speed", "BACK|Recordings" };
    for (int i = 0; i < 4; i++) if (key[i]) kit_keys_at(ui, x + COL[i], BAR_Y + 144, key[i]);
    tg_ui_present(ui);
}
static void say(const char *s) { if (write(1, s, strlen(s)) < 0) exit(0); }
static int bar(int number) {
    signal(SIGPIPE, SIG_IGN);
    fcntl(0, F_SETFL, O_NONBLOCK);
    tg_ui *ui = tg_ui_open_popup_at("open_ofdm_player", BAR_X, BAR_Y, BAR_W, BAR_H);
    if (!ui) return 1;
    play_now_t w = { .speed = 100, .there = 0 }, drawn = w;
    char in[256], out[40];
    size_t have = 0;
    int shown = 1, was = -1, held = 0, last = TG_UI_NONE;
    int64_t key = tgc_mono_ms();
    for (;;) {
        const ssize_t k = read(0, in + have, sizeof in - 1 - have);
        if (k == 0) break;                                     /* the player is gone */
        if (k > 0) {
            char *l = in, *e;
            in[have += (size_t)k] = 0;
            for (; (e = strchr(l, '\n')); l = e + 1)
                if (sscanf(l, "at %lld %lld %d %d %d", &w.at, &w.all, &w.paused, &w.speed, &w.ended) == 5) w.there = 1;
            memmove(in, l, have = strlen(l));
            if (have >= sizeof in - 1) have = 0;
        }
        const int64_t now = tgc_mono_ms();
        shown = w.paused || w.ended || now - key < BAR_MS;
        if (shown != was || (shown && memcmp(&w, &drawn, sizeof w))) { draw_bar(ui, &w, number, shown); was = shown; drawn = w; }
        const int c = tg_ui_key(ui, 40);
        if (c == TG_UI_NONE) continue;
        held = c == last && tgc_mono_ms() - key < HELD_MS ? held + 1 : 0;
        key = tgc_mono_ms(); last = c;
        if (c == TG_UI_BACK || c == TG_UI_EXIT) { say("quit\n"); break; }
        if (c == TG_UI_OK) say("pause\n");
        else if (c == TG_UI_LEFT || c == TG_UI_RIGHT) {        /* held: in larger steps, at most a fiftieth of it at once */
            long long by = held < 8 ? 5000 : held < 24 ? 10000 : 30000;
            if (held >= 8 && by > w.all / 50 && w.all / 50 > 1000) by = w.all / 50;
            snprintf(out, sizeof out, "by %lld\n", c == TG_UI_LEFT ? -by : by);
            say(out);
        } else if (c == TG_UI_UP || c == TG_UI_DOWN) {
            const int up = c == TG_UI_UP;
            if (w.paused) { say(up ? "frame 1\n" : "frame -1\n"); continue; }
            int i = 0;
            while (i < 4 && SPEED[i] < w.speed) i++;
            i = up ? i < 4 ? i + 1 : 4 : i ? i - 1 : 0;
            if (SPEED[i] == w.speed) continue;
            w.speed = SPEED[i];                                /* its answer comes later than the next key */
            snprintf(out, sizeof out, "speed %d\n", SPEED[i]);
            say(out);
        }
    }
    kit_close(ui);
    return 0;
}

/* The mod's page also has it on the N3 */
static int allowed(void) {
    char p[300], text[4096], v[16];
    const char *data = getenv("TG_DATA_DIR");
    if (TG_CAPS_WIDE) return 1;
    if (data && *data) snprintf(p, sizeof p, "%s/%s", data, OFDM_DEV_FILE);
    else snprintf(p, sizeof p, "%s", OFDM_DEV_PATH);
    return tgc_read(p, text, sizeof text) >= 0 && ofdm_conf_value(text, "convert", v, sizeof v) && v[0] && strcmp(v, "0");
}

static void load(page_t *p, int number) {
    p->n = cells_list(folder(), p->it, MOST);
    if (p->sel >= p->n) p->sel = p->n ? p->n - 1 : 0;
    for (int i = 0; i < p->n; i++) if (p->it[i].number == number) p->sel = i;
}
static void in_view(page_t *p) {
    if (p->first > p->sel) p->first = p->sel;
    if (p->first < p->sel - ROWS + 1) p->first = p->sel - ROWS + 1;
    if (p->first > p->n - ROWS) p->first = p->n - ROWS;
    if (p->first < 0) p->first = 0;
}

int main(int argc, char **argv) {
    static page_t p = { .act = -1 };
    const char *const from = getenv(FROM_ENV);
    const int arg = argc > 2 ? atoi(argv[2]) : -1;
    int back = from && !strcmp(from, "channels"), watch = -1;
    char bin[256], no[16];
    if (argc > 1 && !strcmp(argv[1], "--bar")) return bar(arg);
    if (argc > 1 && !strcmp(argv[1], "--from-channels")) { setenv(FROM_ENV, "channels", 1); back = 1; }
    const int more = allowed();
    tg_ui *ui = NULL;
    /* DJI's live view or the player before may keep the video plane for a moment */
    for (int i = 0; more && i < 6 && !(ui = CH_POPUP ? tg_ui_open_popup("open_ofdm_recordings") : tg_ui_open("open_ofdm_recordings")); i++) usleep(500 * 1000);
    if (!ui) {
        if (!(ui = kit_open_note("open_ofdm_notice"))) return 1;
        kit_note(ui, more ? "Recordings cannot open" : "This needs the Goggles 3", more ? "Another picture is on the screen. Close it, then try again." :
                 "On these goggles, take the SD card to a computer to see the recordings.", "OK|Close");
        tg_ui_key(ui, 6000);
        kit_close(ui);
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    tg_ui_key_sounds(ui);
    backend(p.how, sizeof p.how);
    load(&p, arg);
    if (argc > 2 && !strcmp(argv[1], "--unplayable")) { snprintf(p.said, sizeof p.said, "OFDM_%04d cannot be shown.", arg); p.bad = 1; }
    thumbs_start(&g_th);
    int64_t turned = tgc_mono_ms(), listed = turned;
    for (int draw = 1, k; watch < 0;) {
        in_view(&p);
        draw |= thumbs_go(&g_th, p.it, p.n, p.first, ROWS, p.sel);
        const int64_t now = tgc_mono_ms();
        if (g_th.n > 1 && now - turned > 700) { p.turn++; turned = now; draw = 1; }
        if (!p.n && now - listed > 1000) { load(&p, -1); listed = now; draw = 1; }                          /* the card came */
        if (draw) draw_page(ui, &p, 1);
        draw = 0;
        k = tg_ui_key(ui, g_th.asked >= 0 ? 15 : 100);
        if (k == TG_UI_NONE) continue;
        if (k == TG_UI_EXIT) { back = 0; break; }
        p.said[0] = 0;
        draw = 1;
        if (!p.n) { if (k == TG_UI_BACK || k == TG_UI_LEFT) break; continue; }
        if (p.act < 0) {
            if (k == TG_UI_BACK || k == TG_UI_LEFT) break;
            if (k == TG_UI_UP && p.sel > 0) { p.sel--; p.turn = 0; turned = now; }
            else if (k == TG_UI_DOWN && p.sel + 1 < p.n) { p.sel++; p.turn = 0; turned = now; }
            else if (k == TG_UI_RIGHT) p.act = A_WATCH;
            else if (k == TG_UI_OK) watch = p.it[p.sel].number;
            continue;
        }
        if (k == TG_UI_BACK || k == TG_UI_LEFT) p.act = -1;
        else if (k == TG_UI_UP && p.act > 0) p.act--;
        else if (k == TG_UI_DOWN && p.act < ACTIONS - 1) p.act++;
        else if (k == TG_UI_OK && p.act == A_WATCH) watch = p.it[p.sel].number;
        else if (k == TG_UI_OK) {
            const int number = p.it[p.sel].number;
            if ((p.act == A_CONVERT ? convert(ui, &p) : delete(ui, &p)) < 0) { back = 0; break; }
            p.act = -1;
            load(&p, number);
        }
    }
    thumbs_stop(&g_th);
    kit_close(ui);
    if (watch >= 0) {
        snprintf(no, sizeof no, "%d", watch);
        execl(ofdm_view_bin(bin, sizeof bin), "open_ofdm_view", "play", "--number", no, "--dir", folder(), (char *)NULL);
        return 1;
    }
    if (!back) return 0;
    unsetenv(FROM_ENV);
    setenv(OFDM_SIDE_ENV, "1", 1);
    execl(ofdm_bin(bin, sizeof bin, "channels"), "channels", (char *)NULL);
    return 1;
}

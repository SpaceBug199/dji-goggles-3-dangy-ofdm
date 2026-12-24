/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * convert.c — a lossless recording to a video, on the goggles: the recordings on the card, the last one first; OK converts
 * one ("open_ofdm_view convert", view/convert_run.h, does the work), BACK stops it. A card over DJI's menu on both goggles.
 *
 * In the channel list on the Goggles 3; on the N3, where the video encoder was not tried yet, only with convert= in
 * data/open_ofdm/dev.conf (docs/CONVERT.md). --from-channels: BACK goes back there.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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

#define C_PANEL  0xff202020u
#define C_RULE   0xff7de3ffu
#define C_WHITE  0xffffffffu
#define C_GREY   0xff9a9a9au
#define C_DIM    0xff4a4a4au
#define C_SEL    0xff3c3c3cu
#define C_GREEN  0xff00ff00u
#define C_AMBER  0xffffb000u

#define X0       340                    /* the library's card (ui_internal.h POP_*) */
#define Y0       70
#define CW       1240
#define CH       940
#define TX       (X0 + 60)
#define TW       (CW - 120)
#define ROW_H    104
#define ROWS     6                      /* in view */
#define MOST     200
#define TERM_MS  8000                   /* a conversion that was told to stop ends within this, else it is ended */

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

/* About how long: by its first picture's size and the camera's rate, as all are alike */
static int seconds_of(const cells_item_t *it) {
    char p[400];
    cells_rec_t h;
    cells_part_name(p, sizeof p, folder(), it->number, 1);
    FILE *f = fopen(p, "rb");
    const int ok = f && fread(&h, sizeof h, 1, f) == 1 && h.magic == CELLS_MAGIC && h.size >= CELLS_ALIGN;
    if (f) fclose(f);
    if (!ok) return -1;
    const double ns = h.period_ns >= 1000000u && h.period_ns <= 100000000u ? h.period_ns : h.h >= 1000 ? 33333333.0 : h.h >= 700 ? 16666667.0 : 11111111.0;
    return (int)((double)it->bytes / h.size * ns * 1e-9 + 0.5);
}

static void card(tg_ui *ui, const char *title, const char *keys) {
    tg_ui_rect(ui, X0, Y0, CW, CH, 40, C_PANEL);
    tg_ui_text(ui, TG_FONT_TITLE, TX, Y0 + 36, title, C_WHITE);
    tg_ui_rect(ui, X0 + 30, Y0 + 110, CW - 60, 2, 0, C_RULE);
    tg_ui_text(ui, TG_FONT_SMALL, TX, Y0 + CH - 64, keys, C_GREY);
}
static const char *makes(const char *how) {
    return !strcmp(how, "h264") ? "Makes an MP4 (H.264) next to the recording, which stays."
         : !strcmp(how, "auto") ? "Makes an MP4 (H.264); a MOV (Motion JPEG) if these goggles cannot. The recording stays."
                                : "Makes a MOV (Motion JPEG), not an MP4, next to the recording, which stays.";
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

static void draw_list(tg_ui *ui, const cells_item_t *it, const int *secs, int n, int sel, const char *how) {
    card(ui, "Convert a recording", n ? "OK  convert     UP/DOWN  another one     BACK  close" : "BACK  close");
    tg_ui_text(ui, TG_FONT_SMALL, TX, Y0 + 130, makes(how), C_GREY);
    if (!n) {
        const char *hint, *why = empty(&hint);
        tg_ui_text(ui, TG_FONT_BODY, TX, Y0 + 240, why, C_WHITE);
        if (hint) tg_ui_text(ui, TG_FONT_SMALL, TX, Y0 + 310, hint, C_GREY);
    }
    const int first = sel < ROWS ? 0 : sel - ROWS + 1;
    for (int i = first; i < n && i < first + ROWS; i++) {
        const int y = Y0 + 190 + (i - first) * (ROW_H + 8);
        char s[120], t[24] = "";
        if (i == sel) tg_ui_rect(ui, TX - 24, y, TW + 48, ROW_H, 12, C_SEL);
        snprintf(s, sizeof s, "%sOFDM_%04d", i ? "" : "Last recording: ", it[i].number);
        tg_ui_text(ui, TG_FONT_STRONG, TX, y + 10, s, i == sel ? C_WHITE : C_GREY);
        if (secs[i] >= 0) snprintf(t, sizeof t, "%d:%02d min, ", secs[i] / 60, secs[i] % 60);
        snprintf(s, sizeof s, "%s%.0f MB%s", t, it[i].bytes * 1e-6, it[i].video == 1 ? ", has an MP4" : it[i].video ? ", has a MOV" : "");
        tg_ui_text(ui, TG_FONT_SMALL, TX, y + 14 + tg_ui_line_height(ui, TG_FONT_STRONG), s, it[i].video ? C_GREEN : C_GREY);
    }
    if (n > ROWS) {
        char s[32];
        snprintf(s, sizeof s, "%d / %d", sel + 1, n);
        tg_ui_text(ui, TG_FONT_SMALL, X0 + CW - 60 - tg_ui_text_width(ui, TG_FONT_SMALL, s), Y0 + CH - 64, s, C_GREY);
    }
    tg_ui_present(ui);
}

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
static void draw_run(tg_ui *ui, const now_t *w, int stopping) {
    char s[160];
    const int y = Y0 + 330;
    snprintf(s, sizeof s, "Converting to %s", !strcmp(w->kind, "MP4") ? "MP4 (H.264)" : !strcmp(w->kind, "MOV") ? "MOV (Motion JPEG)" : "video");
    card(ui, s, stopping ? "Stopping..." : "BACK  stop");
    tg_ui_text(ui, TG_FONT_STRONG, TX, Y0 + 220, w->file, C_WHITE);
    tg_ui_rect(ui, TX, y, TW, 36, 6, C_DIM);
    if (w->percent > 0) tg_ui_rect(ui, TX, y, TW * w->percent / 100, 36, 6, C_RULE);
    if (!strcmp(w->state, "wait")) snprintf(s, sizeof s, "%d %%     The goggles are hot: waiting until they cooled down", w->percent);
    else if (w->left >= 0) snprintf(s, sizeof s, "%d %%     %d:%02d min left", w->percent, w->left / 60, w->left % 60);
    else snprintf(s, sizeof s, "%d %%", w->percent);
    tg_ui_text(ui, TG_FONT_BODY, TX, y + 60, s, !strcmp(w->state, "wait") ? C_AMBER : C_WHITE);
    tg_ui_text(ui, TG_FONT_SMALL, TX, y + 170, "Leave the goggles on. Watching or recording cannot run beside it.", C_GREY);
    tg_ui_present(ui);
}
static int draw_end(tg_ui *ui, const now_t *w) {               /* the key that closed it */
    const int ok = !strcmp(w->state, "done"), stopped = !strcmp(w->state, "stopped");
    char s[200];
    card(ui, ok ? "Done" : stopped ? "Stopped" : "Not converted", "OK or BACK  the recordings");
    if (ok) snprintf(s, sizeof s, "%s", w->file);
    else if (stopped) snprintf(s, sizeof s, "Nothing was kept of the video.");
    else snprintf(s, sizeof s, "%c%s.", w->why[0] ? w->why[0] & ~0x20 : 'E', w->why[0] ? w->why + 1 : "nded without a word");
    tg_ui_text(ui, TG_FONT_STRONG, TX, Y0 + 260, s, ok ? C_GREEN : C_AMBER);
    tg_ui_text(ui, TG_FONT_BODY, TX, Y0 + 340, ok ? "On the SD card, in the folder OpenOFDM." : "The recording is as it was.", C_WHITE);
    if (ok && !strcmp(w->kind, "MOV"))
        tg_ui_text(ui, TG_FONT_SMALL, TX, Y0 + 420, "Motion JPEG: large, and not every phone or app plays it.", C_GREY);
    tg_ui_present(ui);
    for (;;) { const int k = tg_ui_key(ui, -1); if (k == TG_UI_OK || k == TG_UI_BACK || k == TG_UI_LEFT || k == TG_UI_EXIT) return k; }
}

/* Runs it to its end; returns the key that closed the last page */
static int convert(tg_ui *ui, int number, const char *how) {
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
        execl(ofdm_view_bin(bin, sizeof bin), "open_ofdm_view", "convert", "--file", file, "--dir", folder(), "--backend", how, (char *)NULL);
        _exit(127);
    }
    int st = 0, leave = 0;
    int64_t told = 0;
    while (pid > 0) {
        const pid_t r = waitpid(pid, &st, WNOHANG);
        look(state, &w);
        if (r == pid || r < 0) break;
        draw_run(ui, &w, told != 0);
        const int k = tg_ui_key(ui, 300);
        if (!told && (k == TG_UI_EXIT || (k == TG_UI_BACK && tg_ui_dialog(ui, "Stop converting?", "Nothing is kept of the video; the recording stays.", "Stop", "Go on", 1) == 1))) {
            kill(pid, SIGTERM);
            told = tgc_mono_ms();
            leave = k == TG_UI_EXIT;
        }
        if (told && tgc_mono_ms() - told > TERM_MS) kill(pid, SIGKILL);      /* (what it leaves goes at the next start) */
    }
    if (strcmp(w.state, "done") && strcmp(w.state, "stopped") && strcmp(w.state, "failed")) {
        snprintf(w.state, sizeof w.state, told ? "stopped" : "failed");
        snprintf(w.why, sizeof w.why, pid < 0 || (WIFEXITED(st) && WEXITSTATUS(st) == 127) ? "the converter did not start"
                                    : WIFEXITED(st) && WEXITSTATUS(st) == 3 ? "another one runs" : "the converter broke off");
    }
    tgc_log(!strcmp(w.state, "done") ? 'I' : 'W', "open_ofdm_convert", "%s: %s %s %s", file, w.state, w.file, w.why);
    return leave ? TG_UI_EXIT : draw_end(ui, &w);
}

int main(int argc, char **argv) {
    const int back = argc > 1 && !strcmp(argv[1], "--from-channels");
    static cells_item_t it[MOST];
    static int secs[MOST];
    char how[16], bin[256];
    backend(how, sizeof how);
    tg_ui *ui = tg_ui_open_popup("open_ofdm_convert");
    if (!ui) return 1;
    tg_ui_key_sounds(ui);
    int k = TG_UI_NONE;
    while (k != TG_UI_EXIT) {
        const int n = cells_list(folder(), it, MOST);
        for (int i = 0; i < n; i++) secs[i] = seconds_of(&it[i]);
        int sel = 0, go = 0;
        while (!go) {
            draw_list(ui, it, secs, n, sel, how);
            k = tg_ui_key(ui, n ? -1 : 1000);
            if (!n && k == TG_UI_NONE && (go = cells_list(folder(), it, 1) > 0)) break;      /* the card came */
            if (k == TG_UI_UP && sel > 0) sel--;
            else if (k == TG_UI_DOWN && sel + 1 < n) sel++;
            else if (k == TG_UI_OK && n) go = 1;
            else if (k == TG_UI_BACK || k == TG_UI_LEFT || k == TG_UI_EXIT) break;
        }
        if (!go) break;
        if (!n) continue;
        k = convert(ui, it[sel].number, how);
    }
    tg_ui_close(ui);
    if (!back || k == TG_UI_EXIT) return 0;
    execl(ofdm_bin(bin, sizeof bin, "channels"), "channels", (char *)NULL);
    return 1;
}

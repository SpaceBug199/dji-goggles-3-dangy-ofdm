/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * channels.c — OpenOFDM channel picker for the tinkerglass console: a side list (Scan, the two bands, and pages such as
 * Picture: SIDE[], pages.h), the scan's line, and the band's channels as cards (R1-R4 | R5-R8 | E1 F1 F2 F4, or
 * L1-L4 | L5-L8) with what the last scan heard there. How it looks: kit.h.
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
#include <sys/file.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tg_contract.h"
#include "tg_open_ofdm_contract.h"
#include "tg_status.h"
#include "tg_ui.h"
#include "tgc.h"
#include "paths.h"
#include "pages.h"
#include "osd_page.h"
#include "analog.h"
#include "../view/ch_memo.h"
#include "../view/ofdm_channels.h"
#include "../view/scan_pick.h"
#include "testplan.h"
#include "../view/dev_conf.h"
#include "tester_page.h"
#include "../view/camera_view.h"

#define NUM_CH OFDM_NUM_CH

typedef struct {
    int dbm;
    int hit;        /* 0 = none, 1 = OFDM narrow (17M), 2 = OFDM wide (27M) */
    int scanned;
    double side;    /* scan_pick.h */
} ch_row_t;

/* the two band pages, column by column as the goggles show them; a label not in OFDM_CH is below the radio's range */
static const char *const PAGE[2][3][4] = {
    { { "R1", "R2", "R3", "R4" }, { "R5", "R6", "R7", "R8" }, { "E1", "F1", "F2", "F4" } },
    { { "L1", "L2", "L3", "L4" }, { "L5", "L6", "L7", "L8" }, { NULL, NULL, NULL, NULL } },
};
static const int PAGE_COLS[2] = { 3, 2 };

/* The side list, top to bottom: the scan, the band pages, then pages of their own (pages.h), one line each */
enum { PAGE_RECORDINGS = PAGE_EXIT + 1 };     /* recordings.c, a program of its own, takes over */
static int recordings_open(tg_ui *ui, const page_env_t *env) { (void)ui; (void)env; return PAGE_RECORDINGS; }
typedef struct {
    const char *label;
    int     band;       /* the band page it shows in PAGE, 1 on; 0: none */
    page_fn open;       /* the page OK (or RIGHT) opens */
} side_t;
#define SIDE_TOP \
    { "Scan",     0, NULL }, \
    { "Raceband", 1, NULL }, \
    { "Lowband",  2, NULL }, \
    { "Picture",  0, picture_page }, \
    { "OSD",      0, osd_page }
static const side_t SIDE_ALL[] = {
    SIDE_TOP,
    { "Recordings", 0, recordings_open },       /* on the N3 only with convert= in dev.conf (docs/CONVERT.md) */
    { "Tester Logs", 0, tester_page },          /* the last line, always */
};
static const side_t SIDE_NO_REC[] = { SIDE_TOP, { "Tester Logs", 0, tester_page } };
#define NSIDE_ALL ((int)(sizeof SIDE_ALL / sizeof SIDE_ALL[0]))
#define NSIDE_NO_REC ((int)(sizeof SIDE_NO_REC / sizeof SIDE_NO_REC[0]))
static const side_t *SIDE = TG_CAPS_WIDE ? SIDE_ALL : SIDE_NO_REC;     /* the lines shown */
static int g_side = TG_CAPS_WIDE ? NSIDE_ALL : NSIDE_NO_REC;            /* how many of them */
static void side_recordings(int on) { SIDE = on ? SIDE_ALL : SIDE_NO_REC; g_side = on ? NSIDE_ALL : NSIDE_NO_REC; }
static int side_of_band(int page) {
    for (int k = 0; k < g_side; k++) if (SIDE[k].band == page + 1) return k;
    return 0;
}

static int g_iq;                /* the list of the IQ recorder, or (g_iq_net) of the IQ stream */
static int g_iq_net;

static int ch_of_label(const char *l) {
    if (!l) return -1;
    for (int i = 0; i < NUM_CH; i++) if (strcmp(OFDM_CH[i].label, l) == 0) return i;
    return -1;
}

static int read_saved_freq(const char *conf_path) {
    char buf[1024];
    int freq = 0, band;
    if (tgc_read(conf_path, buf, sizeof buf) >= 0) ch_conf_get(buf, &freq, &band);
    return freq ? freq : TG_OPEN_OFDM_DEFAULT_FREQ;
}

/* the file's other keys stay, and its band while the channel does (ch_memo.h) */
static void save_freq(const char *conf_path, const char *label, int freq_mhz) {
    char old[1024] = "", out[1200];
    if (tgc_read(conf_path, old, sizeof old) < 0) old[0] = 0;
    const int n = ch_conf_merge(out, sizeof out, old, label, freq_mhz, 0);
    if (n > 0) tgc_write_atomic(conf_path, out, (size_t)n, 0644);
}

static void read_mod_cfg(const char *cfg_path, char *band, size_t blen, int *gain, int *osd, int *open_found) {
    snprintf(band, blen, "auto");
    *gain = 12;
    *osd = 1;
    *open_found = 0;
    char buf[1024];
    if (!cfg_path || tgc_read(cfg_path, buf, sizeof buf) < 0) return;
    if (strstr(buf, "band=Wide")) snprintf(band, blen, "wide");
    else if (strstr(buf, "band=Narrow")) snprintf(band, blen, "narrow");
    else if (strstr(buf, "band=Auto")) snprintf(band, blen, "auto");
    const char *gp = strstr(buf, "gain=");
    if (gp) *gain = atoi(gp + 5);
    const char *op = strstr(buf, "osd=");
    if (op) *osd = atoi(op + 4);
    *open_found = strstr(buf, "scan_open=1") != NULL;
}

/* rows[] in OFDM_CH order; returns how many channels the file had */
static int load_rows(ch_row_t rows[NUM_CH], const char *scan_path) {
    for (int i = 0; i < NUM_CH; i++) rows[i] = (ch_row_t){ .dbm = -120 };
    char buf[4096];
    if (!scan_path || tgc_read(scan_path, buf, sizeof buf) <= 0) return 0;
    int got = 0;
    for (char *p = buf; *p;) {
        char *eol = strchr(p, '\n');
        if (eol) *eol = 0;
        char lbl[16]; int fq = 0, dbm = -120, hit = 0; double c17 = 0, c27 = 0, side = SCAN_NO_SIDE;
        if (sscanf(p, "%15s %d %d %lf %lf %d %lf", lbl, &fq, &dbm, &c17, &c27, &hit, &side) >= 3) {
            int i = ofdm_ch_index(fq);
            if (i >= 0) { rows[i] = (ch_row_t){ .dbm = dbm, .hit = hit, .scanned = 1, .side = side }; got++; }
        }
        if (!eol) break;
        p = eol + 1;
    }
    /* A VTX close by overloads the receiver and shows on channels 40-80 MHz away too (on the goggles, 2026-12-12: R1
     * at -40 dBm, R2/E1/L8 at -45..-53 with as much cyclic prefix): only hits near the strongest count */
    int best = -200;
    for (int i = 0; i < NUM_CH; i++) if (rows[i].hit && rows[i].dbm > best) best = rows[i].dbm;
    for (int i = 0; i < NUM_CH; i++) if (rows[i].hit && rows[i].dbm < best - 12) rows[i].hit = 0;
    return got;
}

static int level_of(const ch_row_t *r) {
    if (!r->scanned) return 0;
    return r->dbm > -45 ? 5 : r->dbm > -55 ? 4 : r->dbm > -65 ? 3 : r->dbm > -75 ? 2 : r->dbm > -85 ? 1 : 0;
}

/* ---- the screen ---- */
typedef struct {
    int page;               /* 0 Raceband, 1 Lowband */
    int focus;              /* 0 sidebar, 1 grid */
    int side;               /* sidebar row */
    int col, row;           /* grid cell */
    int saved_freq, gain;
    const char *band;       /* "narrow" / "wide" */
    int open_found;         /* setting: a single transmitter found is opened */
    int scanning, done, total;
    char status[80];
} view_t;

#define SIDE_W   (CH_POPUP ? 250 : 352)
#define SIDE_H   (CH_POPUP ? 88 : 96)
#define SIDE_GAP (CH_POPUP ? 12 : 16)
#define GRID_X   (K_X + SIDE_W + (CH_POPUP ? 24 : 32))
#define GRID_W   (K_X + K_W - GRID_X)
#define GAP      (CH_POPUP ? 16 : 24)
#define GRID_Y   (K_TOP + 96)
#define CELL_W   ((GRID_W - 2 * GAP) / 3)
#define CELL_H   ((K_END - GRID_Y - 3 * 16) / 4)

static void draw_bars(tg_ui *ui, int right, int bottom, int level, uint32_t c) {
    for (int i = 0; i < 5; i++) {
        const int h = 14 + i * 8;
        tg_ui_rect(ui, right - (5 - i) * 15 + 5, bottom - h, 10, h, 3, i < level ? c : K_LINE);
    }
}

/* A channel: its name and what is on it, then the frequency and how strong */
static void draw_cell(tg_ui *ui, const view_t *v, const ch_row_t rows[NUM_CH], int c, int r) {
    const char *lbl = PAGE[v->page][c][r];
    if (!lbl) return;
    const int x = GRID_X + c * (CELL_W + GAP), y = GRID_Y + r * (CELL_H + 16), i = ch_of_label(lbl), pad = CH_POPUP ? 18 : 28;
    const int on = v->focus == 1 && v->col == c && v->row == r, small = CELL_H < 140;
    const ch_row_t *row = i >= 0 ? &rows[i] : NULL;
    const int hit = row && row->hit;
    const int top = y + (small ? 2 : 10), low = y + CELL_H - tg_ui_line_height(ui, TG_FONT_BODY) - (small ? 8 : 12), right = x + CELL_W - pad;
    char t[32];
    kit_row(ui, x, y, CELL_W, CELL_H, on, row ? K_PANEL : 0);
    if (!on && hit) tg_ui_outline(ui, x, y, CELL_W, CELL_H, K_R, 2, K_GOOD);
    const int lw = tg_ui_text(ui, TG_FONT_TITLE, x + pad, top, lbl, !row ? K_OFF : K_TEXT);
    if (!row) { kit_text(ui, TG_FONT_BODY, x + pad, low, CELL_W - 2 * pad, CH_POPUP ? "Not usable" : "Below the radio's range", K_OFF); return; }
    if (OFDM_CH[i].freq_mhz == v->saved_freq) kit_tag(ui, x + pad + lw + 16, top + 20, CH_POPUP ? "Last" : "Last watched", on ? K_TEXT : K_MUTED);
    if (row->scanned) draw_bars(ui, right, top + 60, level_of(row), hit ? K_GOOD : K_MUTED);
    snprintf(t, sizeof t, CH_POPUP ? "%d" : "%d MHz", OFDM_CH[i].freq_mhz);
    tg_ui_text(ui, TG_FONT_BODY, x + pad, low, t, on ? K_TEXT : K_MUTED);
    if (hit) snprintf(t, sizeof t, "%s", CH_POPUP ? "Signal" : row->hit == 2 ? "Wide" : "Narrow");
    else if (row->scanned) snprintf(t, sizeof t, "%d dBm", row->dbm);
    else t[0] = 0;
    kit_right(ui, hit ? TG_FONT_STRONG : TG_FONT_BODY, right, low, t, hit ? K_GOOD : on ? K_TEXT : K_MUTED);
}

static void draw(tg_ui *ui, const view_t *v, const ch_row_t rows[NUM_CH]) {
    char s[96];
    snprintf(s, sizeof s, "%s  \xc2\xb7  Gain %d dB", strcmp(v->band, "wide") == 0 ? "Wide band" : strcmp(v->band, "narrow") == 0 ? "Narrow band, 540p60" : "Band automatic", v->gain);
    kit_page(ui, g_iq_net ? "IQ stream" : g_iq ? "IQ recorder" : "OpenOFDM", s);

    /* the side list: the band in view stays marked while the grid has the keys; a rule above the pages that are no band */
    for (int k = 0, y = K_TOP; k < g_side; k++, y += SIDE_H + SIDE_GAP) {
        const side_t *e = &SIDE[k];
        const int on = v->focus == 0 && v->side == k, shown = (k == 0 && v->scanning) || (e->band && v->page == e->band - 1);
        const int pad = CH_POPUP ? 18 : 28, font = kit_w(ui, TG_FONT_STRONG, e->label) <= SIDE_W - 2 * pad ? TG_FONT_STRONG : TG_FONT_BODY;
        if (e->open && !SIDE[k - 1].open) { tg_ui_rect(ui, K_X + pad, y + 4, SIDE_W - 2 * pad, 2, 0, K_LINE); y += 10; }
        kit_row(ui, K_X, y, SIDE_W, SIDE_H, on, shown ? K_RAISED : 0);
        kit_text(ui, font, K_X + pad, kit_mid(ui, font, y, SIDE_H), SIDE_W - pad - 8, e->label, on || shown ? K_TEXT : K_MUTED);
        if (k && !CH_POPUP) kit_tri(ui, K_X + SIDE_W - 34, y + SIDE_H / 2, 11, KIT_RIGHT, on ? K_ACCENT : K_OFF);
    }

    /* the scan's line; at the right what there is to know about the channel in focus */
    const int sw = kit_text(ui, TG_FONT_STRONG, GRID_X, K_TOP + 4, GRID_W, v->status, K_TEXT);
    const int f = v->focus == 1 && !v->scanning ? ch_of_label(PAGE[v->page][v->col][v->row]) : -1, srd = f >= 0 ? ofdm_ch_srd(OFDM_CH[f].freq_mhz) : 0;
    char note[80] = "";
    if (srd) snprintf(note, sizeof note, "%s is %s the 5.8 GHz SRD band", OFDM_CH[f].label, srd == 1 ? "at the edge of" : "outside");
    if (note[0] && !CH_POPUP && sw + 40 + kit_w(ui, TG_FONT_BODY, note) <= GRID_W) kit_right(ui, TG_FONT_BODY, GRID_X + GRID_W, K_TOP + 4, note, K_WARN);
    if (v->scanning) kit_bar(ui, GRID_X, K_TOP + 64, GRID_W, 14, v->done, v->total, K_ACCENT);
    if (note[0] && CH_POPUP) kit_text(ui, TG_FONT_BODY, GRID_X, K_TOP + 46, GRID_W, note, K_WARN);

    for (int c = 0; c < PAGE_COLS[v->page]; c++)
        for (int r = 0; r < 4; r++) draw_cell(ui, v, rows, c, r);

    kit_keys(ui, v->scanning ? "BACK|Stop the scan" : v->focus ? g_iq_net ? "OK|Stream this channel|BACK|Menu" : g_iq ? "OK|Open the recorder|BACK|Menu" : "OK|Watch|BACK|Menu" : "OK|Select|BACK|Close");
    tg_ui_present(ui);
}

/* a usable cell from (col,row) on, stepping dc/dr; 0 if none */
static int grid_step(view_t *v, int dc, int dr) {
    int c = v->col, r = v->row;
    for (;;) {
        c += dc; r += dr;
        if (c < 0 || c >= PAGE_COLS[v->page] || r < 0 || r > 3) return 0;
        if (ch_of_label(PAGE[v->page][c][r]) >= 0) { v->col = c; v->row = r; return 1; }
    }
}

static void grid_enter(view_t *v) {
    v->focus = 1;
    v->col = v->row = 0;
    if (ch_of_label(PAGE[v->page][0][0]) < 0) grid_step(v, 0, 1);
    /* on the last channel when it is on this page */
    for (int c = 0; c < PAGE_COLS[v->page]; c++)
        for (int r = 0; r < 4; r++) {
            int i = ch_of_label(PAGE[v->page][c][r]);
            if (i >= 0 && OFDM_CH[i].freq_mhz == v->saved_freq) { v->col = c; v->row = r; }
        }
}

static void grid_to_channel(view_t *v, int ch) {
    for (int p = 0; p < 2; p++)
        for (int c = 0; c < PAGE_COLS[p]; c++)
            for (int r = 0; r < 4; r++)
                if (ch_of_label(PAGE[p][c][r]) == ch) { v->page = p; v->focus = 1; v->col = c; v->row = r; return; }
}

/* Analog still has the video plane. Use a popup before opening the full-screen picker. */
static int switch_from_analog(const char *dir, int interactive) {
    int state = ofdm_analog_state(dir);
    if (!state) return 1;
    if (!interactive) {
        tgc_log('W', "open_ofdm", "Direct launch skipped: radio unavailable");
        return 0;
    }
    tg_ui *ui = kit_open_note("open_ofdm_switch");
    if (!ui) return 0;
    const char *error = "Cannot check Analog radio ownership";
    if (state < 0) goto failed;
    if (kit_ask(ui, "Switch to OpenOFDM?", "Analog is running and has the radio. Its video stops when you switch.", "Switch", "Keep Analog", 0) != 1) goto cancel;

    state = ofdm_analog_state(dir);
    if (state < 0) goto failed;
    if (!state) { kit_close(ui); return 1; }

    /* Same request as Analog's Select Aircraft hook. Its worker owns the
     * mode change, child shutdown and return to stock radio firmware. */
    char leave[TGC_PATH_MAX];
    tgc_join(leave, sizeof leave, dir, TG_OPEN_OFDM_ANALOG_LEAVE);
    if (tgc_write_str(leave, "1\n") < 0) {
        error = "Could not ask Analog to stop";
        goto failed;
    }
    tgc_log('I', "open_ofdm", "Asked Analog to release the radio");
    kit_note(ui, "Switching to OpenOFDM", "Waiting for Analog to give the radio back...", "BACK|Close OpenOFDM");
    const int64_t end = tgc_mono_ms() + TG_OPEN_OFDM_ANALOG_WAIT_MS;
    while ((state = ofdm_analog_state(dir)) > 0) {
        if (tgc_mono_ms() >= end) {
            error = "Analog did not release the radio in time";
            goto failed;
        }
        int k = tg_ui_key(ui, TG_OPEN_OFDM_ANALOG_POLL_MS);
        if (k == TG_UI_BACK || k == TG_UI_EXIT) goto cancel;
    }
    if (state < 0) goto failed;
    kit_close(ui);
    return 1;

failed:
    tgc_log('W', "open_ofdm", "%s", error);
    kit_note(ui, error, "Select a DJI aircraft, wait for O4, then try OpenOFDM again.", "OK|Close");
    tg_ui_key(ui, TG_OPEN_OFDM_ANALOG_NOTICE_MS);
cancel:
    kit_close(ui);
    return 0;
}

/* Analog may have started while the picker was open. */
static int radio_free(const char *dir, tg_ui *ui) {
    if (!ofdm_analog_state(dir)) return 1;
    tgc_log('W', "open_ofdm", "Radio unavailable");
    if (ui) {
        kit_dim(ui);
        kit_note(ui, "The radio is busy", "Analog has started. Open OpenOFDM again to switch.", "OK|Close");
        tg_ui_key(ui, TG_OPEN_OFDM_ANALOG_NOTICE_MS);
    }
    return 0;
}

/* The scan in a child; its results file grows a line a channel (open_ofdm_view scan writes <out>.tmp as it goes).
 * Returns the channel to open right away, -1: none. */
static int do_scan(tg_ui *ui, view_t *v, ch_row_t rows[NUM_CH], const char *scan_path) {
    char tmp[300], gain_s[16];
    snprintf(tmp, sizeof tmp, "%s.tmp", scan_path);
    snprintf(gain_s, sizeof gain_s, "%d", v->gain);
    unlink(tmp);
    pid_t pid = fork();
    if (pid == 0) {
        char bin[256];
        execl(ofdm_view_bin(bin, sizeof bin), "open_ofdm_view", "scan", "--gain", gain_s, "--out", scan_path, (char *)NULL);
        _exit(127);
    }
    if (pid < 0) { snprintf(v->status, sizeof v->status, "The scan did not start"); return -1; }
    v->scanning = 1; v->done = 0; v->total = NUM_CH;
    for (int i = 0; i < NUM_CH; i++) rows[i] = (ch_row_t){ .dbm = -120 };
    int st = 0, whole = 0;      /* whole: it ran to its end; if not, the file may be an earlier scan's */
    for (;;) {
        pid_t w = waitpid(pid, &st, WNOHANG);
        const int seen = load_rows(rows, tmp);
        if (seen || !v->done) {                                /* at its end the file has gone to its place: nothing to draw from it */
            v->done = seen;
            snprintf(v->status, sizeof v->status, seen ? "Scanning: %d of %d channels" : "Getting the radio ready...", seen, NUM_CH);
            draw(ui, v, rows);
        }
        if (w == pid || w < 0) { whole = w == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0; break; }
        int k = tg_ui_key(ui, 150);
        if (k == TG_UI_BACK || k == TG_UI_EXIT) { kill(pid, SIGTERM); waitpid(pid, &st, 0); break; }
    }
    v->scanning = 0;
    const int got = load_rows(rows, scan_path);
    v->done = got;
    int found = 0, sole = 0;
    scan_hit_t h[NUM_CH];
    for (int i = 0; i < NUM_CH; i++) {
        h[i] = (scan_hit_t){ OFDM_CH[i].freq_mhz, rows[i].dbm, rows[i].hit, rows[i].side };
        found += rows[i].hit != 0;
    }
    const int best = scan_pick(h, NUM_CH, &sole);
    if (!got) snprintf(v->status, sizeof v->status, "Scan stopped");
    else if (!found) snprintf(v->status, sizeof v->status, "No OpenOFDM signal found");
    else if (sole) snprintf(v->status, sizeof v->status, "One transmitter found, on %s", OFDM_CH[best].label);
    else snprintf(v->status, sizeof v->status, "%d channels with a signal found", found);
    if (best >= 0) grid_to_channel(v, best);
    if (!whole || !sole || got < NUM_CH || !v->open_found) return -1;
    for (int left = 30; left > 0; left--) {                 /* 3 s: OK now, any other key not at all */
        snprintf(v->status, sizeof v->status, "Found %s, opens in %d s. BACK: stay here", OFDM_CH[best].label, (left + 9) / 10);
        if (left % 10 == 0) draw(ui, v, rows);
        const int k = tg_ui_key(ui, 100);
        if (k == TG_UI_OK) break;
        if (k != TG_UI_NONE) { snprintf(v->status, sizeof v->status, "One transmitter found, on %s", OFDM_CH[best].label); return -1; }
    }
    return best;
}


/* ---- DJI's camera view (Real View, view/camera_view.h) ---- */
#define CAM_CLOSE_MS 12000              /* closed (0.5 s), settled (1.5 s) and the viewer back (some 0.2 s), with room */
#define OPEN_TRIES   6                  /* the list's screen: DJI's liveview keeps the video plane for a while after the view */

static const char *run_file(char *out, size_t n, const char *name) {
    const char *d = getenv("TG_RUN_DIR");
    snprintf(out, n, "%s/%s", d && *d ? d : "/tmp", name);
    return out;
}

/* A viewer holds its run lock. Looked at shared, as entry.c does, so that a look of entry.c's is not taken for one */
static int viewer_runs(void) {
    char lock[300];
    const int fd = open(run_file(lock, sizeof lock, "view.lock"), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    const int free_ = flock(fd, LOCK_SH | LOCK_NB) == 0;
    close(fd);
    return !free_;
}

/* A message for some seconds, where a screen can be had: a popup, else nothing but the log */
static void tell_user(const char *title, const char *text) {
    tgc_log('W', "open_ofdm_channels", "%s: %s", title, text);
    tg_ui *ui = kit_open_note("open_ofdm_notice");
    if (!ui) return;
    kit_note(ui, title, text, "OK|Close");
    tg_ui_key(ui, TG_OPEN_OFDM_ANALOG_NOTICE_MS);
    kit_close(ui);
}

/* OpenOFDM picked in the menu while DJI's camera view is open: the view has the video plane. It is closed first (the
 * UI's side does it, see_through.c), and the list waits until it is closed and settled. A viewer that gave the screen
 * up for the view comes back by itself then: that is OpenOFDM opened, the list is not needed. Returns 1: go on to the
 * list; 0: done (OpenOFDM's picture is in front, or it could not be done and the pilot was told) */
static int camera_view_first(void) {
    char want_p[300], away_p[300], close_p[300];
    run_file(want_p, sizeof want_p, CAMVIEW_FILE);
    run_file(away_p, sizeof away_p, CAMVIEW_ACK);
    run_file(close_p, sizeof close_p, CAMVIEW_CLOSE);
    int viewer = viewer_runs(), want = cv_read(want_p), away = cv_read(away_p);
    if (cv_settled(want, away, viewer)) {
        if (!viewer) return 1;
        /* (as before this, the list cannot show over a viewer: its plane) */
        tgc_log('I', "open_ofdm_channels", "OpenOFDM runs already: its picture stays in front");
        return 0;
    }
    if (want > 0) {
        if (cv_write(close_p, 1) < 0) {
            tell_user("DJI's camera view is open", "Double tap to close it, then open OpenOFDM again.");
            return 0;
        }
        tgc_log('I', "open_ofdm_channels", "DJI's camera view is open: asked to close it first");
    }
    const int64_t t0 = tgc_mono_ms();
    for (;;) {
        usleep(100 * 1000);
        viewer = viewer_runs(); want = cv_read(want_p); away = cv_read(away_p);
        if (cv_settled(want, away, viewer)) break;
        if (tgc_mono_ms() - t0 > CAM_CLOSE_MS) {
            unlink(close_p);
            tell_user(want ? "DJI's camera view did not close" : "OpenOFDM did not come back",
                      "Double tap to close the camera view, then open OpenOFDM again.");
            return 0;
        }
    }
    tgc_log('I', "open_ofdm_channels", "DJI's camera view is closed after %.1f s%s", (tgc_mono_ms() - t0) / 1000.0,
            viewer ? ": OpenOFDM's picture is back" : ", the list opens");
    return !viewer;
}

/* The list's screen. The video plane may still be DJI's for a moment after its camera view or liveview: tried again,
 * and if it stays taken the pilot is told, never left without a word. Analog may have started since main() looked (after
 * power-on its service comes up some seconds after the menu): then it has the plane, and is asked for it here */
static tg_ui *open_list(const char *analog_dir) {
    for (int i = 0; i < OPEN_TRIES; i++) {
        if (ofdm_analog_state(analog_dir) > 0) {
            tgc_log('I', "open_ofdm_channels", "Analog started meanwhile");
            if (!switch_from_analog(analog_dir, 1)) return NULL;        /* kept, or the pilot was told */
        }
        tg_ui *ui = CH_POPUP ? tg_ui_open_popup("open_ofdm_channels") : tg_ui_open("open_ofdm_channels");
        if (ui) return ui;
        if (i + 1 < OPEN_TRIES) usleep(1000 * 1000);
    }
    tell_user("OpenOFDM cannot open", "The video plane is taken (DJI's camera view or live view). Try again in a moment.");
    return NULL;
}

/* ---- the test plan (testplan.h): "Next test" and "Restart tests" on the mod's page ---- */
#define TP_FILE      "testplan.txt"
#define TP_POS_FILE  "testplan.pos"
#define TP_CLOSE_MS  25000              /* a viewer ends within this (DSP: the stock radio is loaded back) */

static const char *tp_mod(void) {
    const char *m = getenv("TG_MOD_ID");
    return m && *m ? m : "open_ofdm";
}

/* A setting of dev.conf (view/dev_conf.h), not of the menu: the development switches, and the engine, whose other
 * values only dev.conf has (so a test's engine goes there always: dev.conf's would win over the menu's) */
static int tp_dev(const char *key) {
    return ofdm_dev_key(key) || !strcmp(key, "engine");
}

static int tp_check(const char *key, const char *val, void *ctx) {
    (void)ctx;
    if (tp_dev(key)) return TP_OK;
    tgc_cfg_field f;
    char out[TGC_CFG_VALUE];
    if (!tgc_cfg_field_get(tp_mod(), key, &f)) return TP_UNKNOWN;
    return tgc_cfg_normalize(&f, val, out, sizeof out) ? TP_BAD_VALUE : TP_OK;
}

static void tp_log(const char *run_dir, const char *line) {
    char p[300];
    snprintf(p, sizeof p, "%s/%s", run_dir && *run_dir ? run_dir : "/tmp", TG_OPEN_OFDM_LOG_FILE);
    FILE *f = fopen(p, "a");
    if (!f) return;
    fprintf(f, "%s\n", line);
    fclose(f);
}

/* The viewer, if one runs, ends as at BACK; 0 when none runs (any more), -1 if it did not end */
static int tp_close_view(const char *run_dir) {
    char lock[300], st[300], text[TG_HOME_STATUS_MAX + 1];
    snprintf(lock, sizeof lock, "%s/view.lock", run_dir && *run_dir ? run_dir : "/tmp");
    snprintf(st, sizeof st, "%s/status", run_dir && *run_dir ? run_dir : "/tmp");
    int fd = open(lock, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    int sent = 0;
    for (int ms = 0; ms <= TP_CLOSE_MS; ms += 100) {
        if (flock(fd, LOCK_EX | LOCK_NB) == 0) { close(fd); return 0; }      /* entry.c looks only for a moment */
        if (!sent && tg_status_read(st, text, sizeof text) == 0) {
            tg_status s;
            tg_status_parse(text, &s);
            char cmd[300] = "", cp[48];
            snprintf(cp, sizeof cp, "/proc/%ld/cmdline", s.pid);
            if (s.pid > 1 && tg_status_writer_alive(&s) && tgc_read(cp, cmd, sizeof cmd) > 0 && strstr(cmd, "open_ofdm_view")) {
                kill((pid_t)s.pid, SIGTERM);
                sent = 1;
            }
        }
        usleep(100 * 1000);
    }
    close(fd);
    return -1;
}

/* A screen for a moment: title, its lines; OK or BACK end it early */
static void tp_show(const char *title, const char *const *lines, const uint32_t *colours, int n, int ms) {
    tg_ui *ui = tg_ui_open("open_ofdm_tests");
    if (!ui) return;
    kit_page(ui, title, "");
    const int lh = tg_ui_line_height(ui, TG_FONT_BODY) + 12;
    for (int i = 0; i < n && K_TOP + 40 + i * lh < K_END; i++)
        kit_text(ui, TG_FONT_BODY, K_X, K_TOP + 40 + i * lh, K_W, lines[i], colours ? colours[i] : K_TEXT);
    kit_keys(ui, "OK|Go on");
    tg_ui_present(ui);
    for (int left = ms; left > 0; left -= 100) {
        const int k = tg_ui_key(ui, 100);
        if (k == TG_UI_OK || k == TG_UI_BACK || k == TG_UI_EXIT) break;
    }
    kit_close(ui);
}

/* One press. 1: open the last channel now; 0: nothing more to do. */
static int tp_step(const char *data_dir, const char *run_dir, int restart) {
    char plan_p[300], pos_p[300], msg[160];
    snprintf(plan_p, sizeof plan_p, "%s/%s", data_dir, TP_FILE);
    snprintf(pos_p, sizeof pos_p, "%s/%s", data_dir, TP_POS_FILE);
    static char text[TP_MAX_BLOCKS * 2048];
    static tp_plan plan;
    char err[96];
    if (tgc_read(plan_p, text, sizeof text) < 0) {
        const char *l[] = { "There is no test plan on the goggles:", plan_p };
        tp_show("NO TEST PLAN", l, NULL, 2, 4000);
        return 0;
    }
    if (tp_parse(text, &plan, err, sizeof err) < 0) {
        snprintf(msg, sizeof msg, "open_ofdm: TEST PLAN BROKEN: %s", err);
        tp_log(run_dir, msg);
        const char *l[] = { TP_FILE, err, "Nothing was changed." };
        tp_show("TEST PLAN BROKEN", l, NULL, 3, 6000);
        return 0;
    }
    char pos_t[64] = "";
    tgc_read(pos_p, pos_t, sizeof pos_t);
    const int done = tp_pos_read(pos_t, plan.sig, plan.n);
    const int idx = tp_next(&plan, done, restart);
    if (idx < 0) {
        snprintf(msg, sizeof msg, "open_ofdm: TESTS DONE (%d)", plan.n);
        tp_log(run_dir, msg);
        const char *l[] = { "All tests of the plan are done.", "Restart tests begins at the first one again." };
        tp_show("TESTS DONE", l, NULL, 2, 4000);
        return 0;
    }

    if (tp_close_view(run_dir) < 0) {               /* first closed: a live setting written now would tune anew */
        snprintf(msg, sizeof msg, "open_ofdm: TEST %d/%d not applied: the channel did not close", idx + 1, plan.n);
        tp_log(run_dir, msg);
        const char *l[] = { "The open channel did not close.", "Nothing was changed: leave it with BACK and press again." };
        tp_show("TEST NOT APPLIED", l, NULL, 2, 6000);
        return 0;
    }

    const tp_block *b = &plan.b[idx];
    const char *keys[TP_MAX_KV], *vals[TP_MAX_KV];
    char skipped[512];
    const int nk = tp_split(b, tp_check, NULL, keys, vals, skipped, sizeof skipped);
    /* dev.conf's first: the menu's engine too, if it has the value */
    const char *ck[TP_MAX_KV], *cv[TP_MAX_KV];
    int nc = 0, ndev = 0;
    static char dev_t[8192], dev_o[8192];
    char dev_p[300];
    snprintf(dev_p, sizeof dev_p, "%s/%s", data_dir, OFDM_DEV_FILE);
    if (tgc_read(dev_p, dev_t, sizeof dev_t) < 0) dev_t[0] = 0;
    for (int i = 0; i < nk; i++) {
        if (!tp_dev(keys[i])) { ck[nc] = keys[i]; cv[nc++] = vals[i]; continue; }
        if (ofdm_conf_set(dev_t, keys[i], vals[i], dev_o, sizeof dev_o) == 0) { memcpy(dev_t, dev_o, sizeof dev_t); ndev++; }
        tgc_cfg_field f;
        char out[TGC_CFG_VALUE];
        if (!ofdm_dev_key(keys[i]) && tgc_cfg_field_get(tp_mod(), keys[i], &f) && !tgc_cfg_normalize(&f, vals[i], out, sizeof out)) {
            ck[nc] = keys[i]; cv[nc++] = vals[i];
        }
    }
    if (ndev && tgc_write_atomic(dev_p, dev_t, strlen(dev_t), 0644) < 0) {
        snprintf(msg, sizeof msg, "open_ofdm: TEST %d/%d not applied: %s not written (%s)", idx + 1, plan.n, OFDM_DEV_FILE, strerror(errno));
        tp_log(run_dir, msg);
        const char *l[] = { "The settings could not be stored.", msg + 11 };
        tp_show("TEST NOT APPLIED", l, NULL, 2, 6000);
        return 0;
    }
    char bad[TGC_CFG_KEY] = "";
    int reload = 0;
    if (nc && tgc_cfg_set(tp_mod(), nc, ck, cv, &reload, bad, sizeof bad) < 0) {
        snprintf(msg, sizeof msg, "open_ofdm: TEST %d/%d not applied: settings not stored (%s%s%s)", idx + 1, plan.n,
                 strerror(errno), bad[0] ? ", " : "", bad);
        tp_log(run_dir, msg);
        const char *l[] = { "The settings could not be stored.", msg + 11 };
        tp_show("TEST NOT APPLIED", l, NULL, 2, 6000);
        return 0;
    }
    char pos_new[64];
    tp_pos_format(pos_new, sizeof pos_new, idx + 1, plan.sig);
    tgc_write_atomic(pos_p, pos_new, strlen(pos_new), 0644);

    char line[1024];
    tp_log_line(line, sizeof line, idx, &plan, keys, vals, nk, skipped);
    tp_log(run_dir, line);
    char title[TP_NAME + 32];
    snprintf(title, sizeof title, "TEST %d/%d: %s", idx + 1, plan.n, b->name);

    /* the screen: what was set, what was skipped */
    static char rows[TP_MAX_KV + 2][TP_KEY + TP_VAL + 8];
    const char *l[TP_MAX_KV + 2];
    uint32_t c[TP_MAX_KV + 2];
    int n = 0;
    for (int i = 0; i < nk; i++) {
        snprintf(rows[n], sizeof rows[n], "%s = %s", keys[i], vals[i]);
        l[n] = rows[n]; c[n++] = K_TEXT;
    }
    if (!nk) { l[n] = "No settings: the channel opens as it is."; c[n++] = K_MUTED; }
    if (skipped[0]) {
        snprintf(rows[n], sizeof rows[n], "SKIPPED: %.*s", (int)sizeof rows[n] - 12, skipped);
        l[n] = rows[n]; c[n++] = K_WARN;
    }
    tp_show(title, l, c, n, skipped[0] ? 5000 : 2500);
    return 1;
}

/* ---- "IQ" on the mod's settings page: a switch there, since only a setting can be on Advanced alone; it opens this page ---- */
static void iq_row_off(void) {
    const char *k[] = { "iq_menu" }, *v[] = { "0" };
    char bad[TGC_CFG_KEY] = "";
    if (tgc_cfg_set(tp_mod(), 1, k, v, NULL, bad, sizeof bad) < 0) tgc_log('W', "open_ofdm_channels", "the row IQ stays on: %s", strerror(errno));
}

/* The console has the buttons until it closes. It ends at SIGTERM as at a long BACK (its changes are stored). The one that
 * holds the popup's lock is asked, and only if it is the console */
static void console_close(void) {
    char p[TGC_PATH_MAX], line[256];
    tgc_join(p, sizeof p, TG_PATH_RUN, TG_FILE_POPUP_LOCK);
    const int fd = open(p, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0) return;
    if (fstat(fd, &st) == 0 && flock(fd, LOCK_SH | LOCK_NB) != 0) {
        FILE *f = fopen("/proc/locks", "r");
        while (f && fgets(line, sizeof line, f)) {
            int pid = 0;
            unsigned long long ino = 0;
            char cp[48], cmd[300] = "";
            if (sscanf(line, "%*d: FLOCK %*s %*s %d %*x:%*x:%llu", &pid, &ino) != 2 || ino != (unsigned long long)st.st_ino || pid <= 1) continue;
            snprintf(cp, sizeof cp, "/proc/%d/cmdline", pid);
            const char *end = tgc_read(cp, cmd, sizeof cmd) > 0 ? strrchr(cmd, '/') : NULL;
            if (!strcmp(end ? end + 1 : cmd, "settings")) kill((pid_t)pid, SIGTERM);
        }
        if (f) fclose(f);
        for (int i = 0; i < 30 && flock(fd, LOCK_SH | LOCK_NB) != 0; i++) usleep(100 * 1000);
    }
    close(fd);
}

/* 1: the recorder, 2: the stream, 0: closed. The N3 has no recorder */
static int iq_page(tg_ui *ui) {
    static const struct { const char *name, *text; int is; } R[] = {
        { "IQ recorder", "Raw radio samples to the SD card, no picture", 1 },
        { "IQ stream", "Raw radio samples and logs over USB-C, no picture", 2 },
    };
    const int first = TG_CAPS_WIDE ? 0 : 1, n = 2, h = CH_POPUP ? 110 : 150, pad = CH_POPUP ? 18 : 28;
    for (int sel = first;;) {
        kit_page(ui, "IQ", "");
        for (int i = first; i < n; i++) {
            const int y = K_TOP + (i - first) * (h + 16), on = i == sel, half = tg_ui_line_height(ui, TG_FONT_STRONG);
            kit_row(ui, K_X, y, K_W, h, on, K_PANEL);
            kit_text(ui, TG_FONT_STRONG, K_X + pad, y + h / 2 - half - 2, K_W - 2 * pad - 40, R[i].name, K_TEXT);
            kit_text(ui, TG_FONT_BODY, K_X + pad, y + h / 2 + 4, K_W - 2 * pad - 40, R[i].text, on ? K_TEXT : K_MUTED);
            kit_tri(ui, K_X + K_W - 34, y + h / 2, 11, KIT_RIGHT, on ? K_ACCENT : K_OFF);
        }
        kit_keys(ui, "OK|Open|BACK|Close");
        tg_ui_present(ui);
        const int k = tg_ui_key(ui, 500);
        if (k == TG_UI_UP && sel > first) sel--;
        else if (k == TG_UI_DOWN && sel < n - 1) sel++;
        else if (k == TG_UI_OK || k == TG_UI_RIGHT) return R[sel].is;
        else if (k == TG_UI_BACK || k == TG_UI_EXIT) return 0;
    }
}

int main(int argc, char **argv) {
    const char *data_dir = getenv("TG_DATA_DIR");
    /* "Picture and colours" on the mod's settings page: over a running picture the bar, else the page without the list */
    const int picture_only = argc > 1 && !strcmp(argv[1], "--picture-page");
    const page_env_t env = { .data_dir = data_dir ? data_dir : "", .alone = picture_only };
    /* a bar over the picture of a running viewer (view.c bar_open): nothing of the list, nor of the radio */
    if (argc > 1 && !strcmp(argv[1], "--picture")) return picture_bar(&env);
    if (picture_only && viewer_runs()) {        /* the console that started this may still be closing: its popup first */
        int r = 1;
        for (int i = 0; i < 10 && (r = picture_bar(&env)) != 0; i++) usleep(200 * 1000);
        return r;
    }
    if (argc > 1 && !strcmp(argv[1], "--tester-page")) {     /* "Tester Logs" on the mod's settings page: the page alone */
        /* Over a running picture a screen of its own would lie under the video plane, never seen: a popup of core.display
         * over all of it then, as the Picture bar. The settings console that started this may still hold the popup: tried
         * again for a while, then a screen of its own */
        tg_ui *ui = NULL;
        if (CH_POPUP) ui = tg_ui_open_popup("open_ofdm_tester");
        else if (viewer_runs())
            for (int i = 0; i < 15 && !(ui = tg_ui_open_popup_at("open_ofdm_tester", 0, 0, TG_UI_W, TG_UI_H)); i++) usleep(200 * 1000);
        if (!ui) ui = tg_ui_open("open_ofdm_tester");
        if (!ui) return 1;
        tg_ui_key_sounds(ui);
        const page_env_t alone = { .data_dir = env.data_dir, .alone = 1 };
        tester_page(ui, &alone);
        kit_close(ui);
        return 0;
    }
    const int iq_menu = argc > 1 && !strcmp(argv[1], "--iq-menu");      /* "IQ" on the mod's settings page (entry.c) */
    if (iq_menu) {
        g_iq = 1;
        iq_row_off();
        console_close();
    }
    int straight = argc > 1 && !strcmp(argv[1], "--last");     /* the last channel, without the list */
    const int next_test = argc > 1 && !strcmp(argv[1], "--next-test"), restart_tests = argc > 1 && !strcmp(argv[1], "--restart-tests");
    char analog_dir[TGC_PATH_MAX];
    tgc_path(analog_dir, sizeof analog_dir, TG_PATH_ANALOG_DIR);
    if (picture_only) {                         /* colours are no reason to stop Analog; the N3's card does not need its plane */
        if (!CH_POPUP && ofdm_analog_state(analog_dir) != 0) {
            tell_user("Analog FPV is on", "Close it first, then open Picture and colours again.");
            return 0;
        }
    } else if (!switch_from_analog(analog_dir, !straight && !next_test && !restart_tests)) return 0;
    const char *cfg_file = getenv("TG_CONFIG_FILE");
    char conf_path[256] = "", scan_path[256] = "";
    if (data_dir && data_dir[0]) {
        snprintf(conf_path, sizeof conf_path, "%s/%s", data_dir, TG_OPEN_OFDM_CONF_FILE);
        snprintf(scan_path, sizeof scan_path, "%s/scan-results.txt", data_dir);
    } else {
        snprintf(scan_path, sizeof scan_path, "/tmp/open_ofdm-scan.txt");
    }
    if (next_test || restart_tests) {           /* the settings first: the viewer and what follows here read them */
        if (!data_dir || !data_dir[0] || !tp_step(data_dir, getenv("TG_RUN_DIR"), restart_tests)) return 0;
        straight = 1;
    }

    char band[16]; int gain = 12, osd = 1, open_found = 0;
    read_mod_cfg(cfg_file, band, sizeof band, &gain, &osd, &open_found);
    {                                                       /* "RF gain at the start" is dev.conf's now */
        gain = 12;                                          /* not what an older version left in the menu's file */
        char dev_p[300], dev_t[2048], g[16];
        snprintf(dev_p, sizeof dev_p, "%s/%s", data_dir && data_dir[0] ? data_dir : "/tmp", OFDM_DEV_FILE);
        if (tgc_read(dev_p, dev_t, sizeof dev_t) >= 0 && ofdm_conf_value(dev_t, "gain", g, sizeof g)) gain = atoi(g);
        if (tgc_read(dev_p, dev_t, sizeof dev_t) >= 0 && ofdm_conf_value(dev_t, "convert", g, sizeof g) && g[0]) side_recordings(strcmp(g, "0") != 0);
    }
    view_t v = { .saved_freq = conf_path[0] ? read_saved_freq(conf_path) : TG_OPEN_OFDM_DEFAULT_FREQ,
                 .gain = gain, .band = band, .total = NUM_CH, .open_found = open_found };
    if (g_iq) g_side = 3;                       /* the scan and the bands: the pages are for the picture */
    if (g_iq && conf_path[0]) {                 /* its last channel is its own: the one to watch stays */
        snprintf(conf_path, sizeof conf_path, "%s/%s", data_dir, "iq-channel.conf");
        if (access(conf_path, F_OK) == 0) v.saved_freq = read_saved_freq(conf_path);
    }
    ch_row_t rows[NUM_CH];
    v.done = load_rows(rows, scan_path);
    snprintf(v.status, sizeof v.status, v.done ? "Last scan" : "Pick a channel, or scan for a signal");

    /* start on the last channel's page, in the grid */
    const int last = ofdm_ch_index(v.saved_freq);
    if (last >= 0) grid_to_channel(&v, last);
    else grid_enter(&v);
    v.side = side_of_band(v.page);
    if (getenv(OFDM_SIDE_ENV)) {                               /* back from Recordings: there again */
        unsetenv(OFDM_SIDE_ENV);
        v.focus = 0;
        for (int i = 0; i < g_side; i++) if (SIDE[i].open == recordings_open) v.side = i;
    }

    int launch = straight ? last : -1, recordings = 0;
    if (launch < 0 && !camera_view_first()) return 0;
    tg_ui *ui = launch >= 0 ? NULL : open_list(analog_dir);
    if (launch < 0) {
        if (!ui) return 1;
        tg_ui_key_sounds(ui);
    }
    if (iq_menu) {
        const int r = iq_page(ui);
        if (!r) { kit_close(ui); return 0; }
        g_iq_net = r == 2;                      /* OK on a channel sends the samples to a phone or computer, else opens the recorder's page */
    }
    if (picture_only) {
        const int r = picture_page(ui, &env);
        if (r != PAGE_WATCH) { kit_close(ui); return 0; }
        launch = last;                          /* none watched yet: the list, to choose one */
    }
    while (launch < 0) {
        draw(ui, &v, rows);
        const int k = tg_ui_key(ui, 500);
        if (k == TG_UI_EXIT) break;
        if (v.focus == 0) {
            if (k == TG_UI_UP && v.side > 0) v.side--;
            else if (k == TG_UI_DOWN && v.side < g_side - 1) v.side++;
            else if (k == TG_UI_BACK) break;
            else if (k == TG_UI_OK || k == TG_UI_RIGHT) {
                if (SIDE[v.side].open) {
                    const int r = SIDE[v.side].open(ui, &env);
                    if (r == PAGE_EXIT) break;
                    if (r == PAGE_RECORDINGS) { recordings = 1; break; }
                    if (r == PAGE_WATCH && last >= 0) launch = last;
                } else if (v.side == 0) {
                    if (k == TG_UI_OK && radio_free(analog_dir, ui)) launch = do_scan(ui, &v, rows, scan_path);
                } else { v.page = SIDE[v.side].band - 1; grid_enter(&v); }
            }
            if (SIDE[v.side].band) v.page = SIDE[v.side].band - 1;      /* the band under the cursor is shown */
        } else {
            if (k == TG_UI_UP) grid_step(&v, 0, -1);
            else if (k == TG_UI_DOWN) grid_step(&v, 0, 1);
            else if (k == TG_UI_RIGHT) grid_step(&v, 1, 0);
            else if (k == TG_UI_LEFT) { if (!grid_step(&v, -1, 0)) { v.focus = 0; v.side = side_of_band(v.page); } }
            else if (k == TG_UI_BACK) { v.focus = 0; v.side = side_of_band(v.page); }
            else if (k == TG_UI_OK) { launch = ch_of_label(PAGE[v.page][v.col][v.row]); if (launch >= 0) break; }
        }
    }
    if (launch >= 0 && !radio_free(analog_dir, ui)) launch = -1;
    if (ui) kit_close(ui);

    if (recordings) {
        char b[256];
        execl(ofdm_bin(b, sizeof b, "recordings"), "recordings", "--from-channels", (char *)NULL);
        return 1;
    }
    if (launch < 0) return 0;
    /* Of the scan's guess only "wide" is handed on, and not over the setting: the viewer tests for narrow itself, more
     * carefully than one short look, and a wrong one here would hold for the whole flight */
    if (rows[launch].hit == 2 && !strcmp(band, "auto")) snprintf(band, sizeof band, "wide");
    if (conf_path[0]) save_freq(conf_path, OFDM_CH[launch].label, OFDM_CH[launch].freq_mhz);

    char freq_s[16], gain_s[16], osd_s[8];
    snprintf(freq_s, sizeof freq_s, "%d", OFDM_CH[launch].freq_mhz);
    snprintf(gain_s, sizeof gain_s, "%d", gain);
    snprintf(osd_s, sizeof osd_s, "%d", osd);

    char bin[256];
    execl(ofdm_view_bin(bin, sizeof bin), "open_ofdm_view", "-f", freq_s, "--band", band, "--gain", gain_s, "--osd", osd_s, g_iq_net ? "--iq-capture" : g_iq ? "--iq" : (char *)NULL, (char *)NULL);
    return 1;
}

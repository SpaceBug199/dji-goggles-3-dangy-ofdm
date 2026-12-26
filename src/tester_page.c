/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tester_page.c — the page "Tester Logs": every switch the openOFDM testers need, in one place.
 *
 * Only the logging and links of the tester work (Record Logs, the IQ stream, the health log, race logging, the USB-C
 * bridge); the other development switches stay in dev.conf alone. Most are keys of data/open_ofdm/dev.conf (view/dev_conf.h),
 * written here with the rest of the file kept; two are the mod's settings, which the settings page shows as well.
 *
 * When each counts: Phone over USB-C at once (src/aoa_bridge.c reads dev.conf every second), Goggles health log within
 * 30 s (src/batlog.c), the others from the next channel opened (the viewer reads them at its start).
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tgc.h"
#include "tester_page.h"
#include "../view/dev_conf.h"

typedef struct {
    const char *label, *text;
    const char *key;
    int setting;                        /* 1: a setting of the mod (tgc_cfg), 0: a key of dev.conf */
    int dflt;                           /* when it is not there */
} trow_t;

static const trow_t ROW[] = {
    { "Record Logs",            "At every channel: the goggles' whole log to the SD card", "log_rec", 0, 0 },
    { "Radio detail in the log", "The radio chip's gain, levels and weights",              "rx_log", 0, 0 },
    { "Logs in race modes",     "Off: DSP race and ultra write no log at all",              "race_log", 1, 0 },
    { "Goggles health log",     "Battery, temperatures, fan and CPU every 30 s",            "health_log", 0, 1 },
    { "IQ server on Wi-Fi",     "Logs and status to the tester app over Wi-Fi",            "iq_net", 0, 0 },
    { "Stream IQ while watching", "Raw samples too: watches with the E3T engine, slower",   "iq_live", 1, 0 },
    { "Phone over USB-C",       "The tester app on a USB-C to USB-C cable. Off: DJI's link", "usb_aoa", 0, 0 },
};
#define NROW ((int)(sizeof ROW / sizeof ROW[0]))

typedef struct {
    int on[NROW];
    int failed;
    char dev[TGC_PATH_MAX];
} tp_t;

static const char *mod_id(void) {
    const char *m = getenv("TG_MOD_ID");
    return m && *m ? m : "open_ofdm";
}

static int is_on(const char *v) { return v[0] == '1' || !strcmp(v, "true") || !strcmp(v, "on"); }

static void tp_load(tp_t *p, const page_env_t *env) {
    static char text[8192];
    char v[TGC_CFG_VALUE];
    memset(p, 0, sizeof *p);
    snprintf(p->dev, sizeof p->dev, "%s/%s", env->data_dir && env->data_dir[0] ? env->data_dir : "/tmp", OFDM_DEV_FILE);
    if (tgc_read(p->dev, text, sizeof text) < 0) text[0] = 0;
    for (int i = 0; i < NROW; i++) {
        p->on[i] = ROW[i].dflt;
        if (ROW[i].setting) { if (tgc_cfg_get(mod_id(), ROW[i].key, v, sizeof v) >= 0) p->on[i] = is_on(v); }
        else if (ofdm_conf_value(text, ROW[i].key, v, sizeof v)) p->on[i] = is_on(v);
    }
}

/* dev.conf with key=value replaced or added, every other line kept; 0, or -1 (the file is left as it was) */
int tester_dev_put(const char *path, const char *key, int value) {
    static char old[8192], out[8192 + 64];
    const int n = tgc_read(path, old, sizeof old);
    if (n < 0) old[0] = 0;
    else if (n >= (int)sizeof old - 1) return -1;           /* not read whole: writing would lose the rest */
    const size_t kl = strlen(key);
    size_t o = 0;
    int done = 0;
    for (const char *l = old; *l;) {
        const char *e = strchr(l, '\n');
        const size_t ll = e ? (size_t)(e - l) : strlen(l);
        if (ll > kl && !strncmp(l, key, kl) && l[kl] == '=') {
            if (!done) o += (size_t)snprintf(out + o, sizeof out - o, "%s=%d\n", key, value);
            done = 1;
        } else if (ll) {
            if (o + ll + 1 >= sizeof out) return -1;
            memcpy(out + o, l, ll);
            o += ll;
            out[o++] = '\n';
        }
        l = e ? e + 1 : l + ll;
    }
    if (!done) o += (size_t)snprintf(out + o, sizeof out - o, "%s=%d\n", key, value);
    if (o >= sizeof out) return -1;
    return tgc_write_atomic(path, out, o, 0644) < 0 ? -1 : 0;
}

static void tp_flip(tp_t *p, int i) {
    const int v = !p->on[i];
    int rc;
    if (ROW[i].setting) {
        const char *k = ROW[i].key, *s = v ? "1" : "0";
        rc = tgc_cfg_set(mod_id(), 1, &k, &s, NULL, NULL, 0);
    } else rc = tester_dev_put(p->dev, ROW[i].key, v);
    p->failed = rc < 0;
    if (rc < 0) tgc_log('W', "open_ofdm", "tester logs: %s not stored", ROW[i].key);
    else {
        p->on[i] = v;
        tgc_log('I', "open_ofdm", "tester logs: %s %s", ROW[i].key, v ? "on" : "off");
    }
}

static void tp_draw(tg_ui *ui, const tp_t *p, int sel) {
    const int gap = 8, rh = (K_END - K_TOP + gap) / NROW, h = rh - gap, pad = CH_POPUP ? 20 : 28, right = K_X + K_W - pad;
    const int two = h >= tg_ui_line_height(ui, TG_FONT_STRONG) + tg_ui_line_height(ui, TG_FONT_BODY) + 8;
    kit_page(ui, "Tester Logs", p->failed ? "Could not be stored" : "From the next channel opened");
    for (int i = 0; i < NROW; i++) {
        const int y = K_TOP + i * rh, on = i == sel;
        kit_row(ui, K_X, y, K_W, h, on, K_PANEL);
        if (two) {
            const int ls = tg_ui_line_height(ui, TG_FONT_STRONG), lb = tg_ui_line_height(ui, TG_FONT_BODY), top = y + (h - ls - lb) / 2;
            kit_text(ui, TG_FONT_STRONG, K_X + pad, top + 2, K_W - 2 * pad - 200, ROW[i].label, on ? K_TEXT : K_MUTED);
            kit_text(ui, TG_FONT_BODY, K_X + pad, top + ls + 2, K_W - 2 * pad - 200, ROW[i].text, on ? K_TEXT : K_OFF);
        } else kit_text(ui, TG_FONT_STRONG, K_X + pad, kit_mid(ui, TG_FONT_STRONG, y, h), K_W - 2 * pad - 200, ROW[i].label, on ? K_TEXT : K_MUTED);
        kit_switch(ui, right, y, h, p->on[i]);
    }
    kit_keys(ui, "OK|On or off|BACK|Close");
    tg_ui_present(ui);
}

int tester_page(tg_ui *ui, const page_env_t *env) {
    static tp_t p;
    int sel = 0;
    tp_load(&p, env);
    tp_draw(ui, &p, sel);
    for (;;) {
        const int k = tg_ui_key(ui, -1);
        if (k == TG_UI_EXIT) return PAGE_EXIT;
        if (k == TG_UI_BACK || k == TG_UI_LEFT) return PAGE_LIST;
        if (k == TG_UI_NONE) continue;
        if (k == TG_UI_UP && sel > 0) sel--;
        else if (k == TG_UI_DOWN && sel < NROW - 1) sel++;
        else if (k == TG_UI_OK || k == TG_UI_RIGHT) tp_flip(&p, sel);
        tp_draw(ui, &p, sel);
    }
}

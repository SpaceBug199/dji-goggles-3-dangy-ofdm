/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * explain.c — "What do these do?" on the mod's page: the main settings in a few words, as tinkerglass does not bring a
 * mod's help texts to the goggles: the settings at the left, what the one in focus does beside it.
 *
 * With testmode=1 in data/open_ofdm/dev.conf (view/dev_conf.h) the page also runs the test plan: OK is Next test, RIGHT
 * Restart tests (channels --next-test / --restart-tests, which were entries on the mod's page before).
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "tg_contract.h"
#include "tg_ui.h"
#include "kit.h"
#include "tgc.h"
#include "../view/dev_conf.h"

typedef struct { const char *name, *tag, *text; } topic_t;

static const topic_t TOPICS[] = {
    { "DSP", "Recommended", "Decodes on the radio chip with all 4 antennas. Lowest latency (about 3 ms behind HDZero goggles) and the cleanest "
      "picture in our flights." },
    { "E3T", NULL, "Decodes on the goggles' processor. About 10 ms more latency and more glitches. Needed for 540p60 "
      "(narrow band)." },
    { "IQ recorder", "For tests", "Settings, Advanced, Open channels as. No picture: the radio's raw samples (one antenna, 30.72 MS/s, 8+8 bits, 61 MB/s) go to the SD card "
      "(OpenOFDM/IQ_NNNN.iqp), for range tests with these goggles beside you while you fly on others. Unplug USB first. OK or Record starts and stops, "
      "BACK saves and leaves. Goggles 3 only." },
    { "Recording", NULL, "DJI: small files, 30 fps. Lossless: every picture at the camera's rate (60 fps, 540p90: 90), about 620 MB a "
      "minute: watch it on the goggles, or make an MP4 there. Both: the two at once." },
    { "Resume last channel", NULL, "Opens the channel you flew last when the goggles start." },
    { "On signal loss", NULL, "The last picture stays with SIGNAL LOST and the seconds since it while the goggles search; the "
      "picture goes on when it comes back. The search page only after the time set (8 s)." },
    { "Picture look", NULL, "Colours of the picture: Natural as received, Vivid, Night, Sun, or Custom with brightness, contrast, "
      "saturation, gamma and warmth. Push the joystick right over the picture, or open Picture in the channel list." },
    { "Recordings", NULL, "Lossless recordings can be watched on the goggles: OpenOFDM > Recordings. There you also make an MP4 of one, or delete it. "
      "Goggles 3 only." },
    { "Settings", NULL, "Simple shows these; Advanced shows all." },
};
#define NTOPICS (int)(sizeof TOPICS / sizeof TOPICS[0])

static void draw(tg_ui *ui, int sel, int testmode) {
    const int w = CH_POPUP ? 380 : 560, gap = 10, rh = (K_END - K_TOP + gap) / NTOPICS, x = K_X + w + (CH_POPUP ? 40 : 72), tw = K_X + K_W - x;
    const topic_t *const t = &TOPICS[sel];
    kit_page(ui, "What do these do?", "");
    for (int i = 0; i < NTOPICS; i++) {
        const int y = K_TOP + i * rh;
        kit_row(ui, K_X, y, w, rh - gap, i == sel, K_PANEL);
        kit_text(ui, TG_FONT_STRONG, K_X + 28, kit_mid(ui, TG_FONT_STRONG, y, rh - gap), w - 56, TOPICS[i].name, i == sel ? K_TEXT : K_MUTED);
    }
    const int hw = kit_text(ui, TG_FONT_TITLE, x, K_TOP, tw, t->name, K_TEXT);
    if (t->tag) kit_tag(ui, x + hw + 24, K_TOP + 20, t->tag, K_GOOD);
    kit_wrap(ui, TG_FONT_BODY, x, K_TOP + 96, tw, 13, t->text, K_TEXT);
    kit_keys(ui, testmode ? "^v|Choose|OK|Next test|>|Restart tests|BACK|Close" : "^v|Choose|BACK|Close");
    tg_ui_present(ui);
}

static int testmode_on(void) {
#ifndef OFDM_TESTMODE                       /* the test plan is a development tool: only in builds for it (dev branch) */
    return 0;
#endif
    char p[300], text[4096], v[8];
    const char *data = getenv("TG_DATA_DIR");
    if (data && *data) snprintf(p, sizeof p, "%s/%s", data, OFDM_DEV_FILE);
    else snprintf(p, sizeof p, "%s", OFDM_DEV_PATH);
    if (tgc_read(p, text, sizeof text) < 0) return 0;
    return ofdm_conf_value(text, "testmode", v, sizeof v) && v[0] == '1';
}

int main(void) {
    const int testmode = testmode_on();
    tg_ui *ui = tg_ui_open("open_ofdm_explain");
    if (!ui) return 1;
    tg_ui_key_sounds(ui);
    int sel = 0;
    const char *run = NULL;
    for (;;) {
        draw(ui, sel, testmode);
        const int k = tg_ui_key(ui, -1);
        if (k == TG_UI_EXIT || k == TG_UI_BACK || k == TG_UI_LEFT) break;
        if (k == TG_UI_UP && sel > 0) sel--;
        else if (k == TG_UI_DOWN && sel < NTOPICS - 1) sel++;
        else if (k == TG_UI_OK) { if (testmode) run = "--next-test"; break; }
        else if (k == TG_UI_RIGHT && testmode && kit_ask(ui, "Restart the tests?", "testplan.txt begins at its first test again.", "Restart", "Cancel", 0) == 1) {
            run = "--restart-tests";
            break;
        }
    }
    kit_close(ui);
    if (!run) return 0;
    const char *bin = TG_PATH_CURRENT "/mods/open_ofdm/bin/channels";
    execl(bin, "channels", run, (char *)NULL);
    return 1;
}

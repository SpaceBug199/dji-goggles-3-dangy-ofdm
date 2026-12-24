/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* cc -O1 -Wall -Wextra -Iview -o t test/osd_filter_test.c -lm && ./t : elements and areas of the OSD that are not shown */
#include <stdio.h>
#include "../view/osd_draw.h"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
static ofdm_osd_t o, is;

static void put(int r, int c, const char *s) { while (*s) o.cell[r][c++] = (uint8_t)*s++; }
static int there(int r, int c, const char *s) {         /* 1 all of it, 0 nothing, -1 some */
    int n = 0, k = 0;
    for (; s[k]; k++) n += is.cell[r][c + k] == (uint8_t)s[k] && s[k] != ' ';
    for (int i = 0; s[i]; i++) k -= s[i] == ' ';
    return n == k ? 1 : n ? -1 : 0;
}

/* as a Betaflight quad has it; each with the text it must not take along */
static const struct { int r, c, el; const char *s; } EL[] = {
    { 0, 0, OSD_EL_SATS, "\x1e\x1f" "12" }, { 0, 5, OSD_EL_SPEED, "\x70" " 34\x9e" }, { 0, 20, OSD_EL_SATS, "\x1e\x1f" " 8" },
    { 2, 0, OSD_EL_ALTITUDE, "\x7f" "-123.4\x0c" }, { 3, 0, OSD_EL_HOME, "\x11" "456\x0c" }, { 4, 2, OSD_EL_ARROW, "\x64" },
    { 5, 1, OSD_EL_POSITION, "\x89" "-47.1234567" }, { 6, 1, OSD_EL_POSITION, "\x98" "  8.7654321" }, { 7, 1, OSD_EL_DISTANCE, "\x71" "  5K" },
    { 12, 2, OSD_EL_BATTERY, "\x97" "16.4\x06" }, { 12, 12, OSD_EL_BATTERY, "\x92" "4.10\x06" }, { 13, 30, OSD_EL_CURRENT, "12.3\x9a" },
    { 14, 30, OSD_EL_MAH, "1234\x07" }, { 17, 19, OSD_EL_TIMER, "\x9c" "01:23" }, { 17, 39, OSD_EL_LINK, "\x7b" "9:100" }, { 16, 39, OSD_EL_RSSI, "\x01" "-61" },
};
static const struct { int r, c; const char *s; } TEXT[] = { { 12, 9, "OK" }, { 12, 20, "LOW" }, { 13, 24, "ANGL" }, { 14, 35, "ACRO" }, { 17, 26, "DISARMED" }, { 16, 44, "ARM" }, { 9, 20, "WHOOP" } };
#define N(a) (sizeof a / sizeof a[0])

int main(void) {
    for (int big = 0; big < 2; big++) for (int el = -1; el < OSD_EL_COUNT; el++) {
        memset(&o, 0, sizeof o);
        o.cols = big ? 53 : 50; o.rows = big ? 20 : 18;
        for (size_t i = 0; i < N(EL); i++) put(EL[i].r, EL[i].c, EL[i].s);
        for (size_t i = 0; i < N(TEXT); i++) put(TEXT[i].r, TEXT[i].c, TEXT[i].s);
        is = o;
        if (el < 0) osd_filter(&is, 0, 0); else osd_filter(&is, 1u << el, 0);
        for (size_t i = 0; i < N(EL); i++) if (there(EL[i].r, EL[i].c, EL[i].s) != (EL[i].el != el)) { printf("element %zu with %d hidden\n", i, el); fails++; }
        for (size_t i = 0; i < N(TEXT); i++) CHECK(there(TEXT[i].r, TEXT[i].c, TEXT[i].s) == 1);
    }

    /* the areas: ninths of both grids, together all of it, and only those asked for */
    for (int big = 0; big < 2; big++) {
        memset(&o, 0, sizeof o);
        o.cols = big ? 53 : 50; o.rows = big ? 20 : 18;
        for (int r = 0; r < o.rows; r++) for (int c = 0; c < o.cols; c++) o.cell[r][c] = 'A';
        int all = 0;
        for (int a = 0; a < 9; a++) {
            is = o; osd_filter(&is, 0, 1u << a);
            int gone = 0;
            for (int r = 0; r < o.rows; r++) for (int c = 0; c < o.cols; c++) gone += !is.cell[r][c];
            CHECK(gone >= o.rows / 3 * (o.cols / 3)); all += gone;
        }
        CHECK(all == o.rows * o.cols);
        is = o; osd_filter(&is, 0, 1u << 2);
        CHECK(!is.cell[0][o.cols - 1] && is.cell[0][0] && is.cell[o.rows - 1][o.cols - 1]);
        is = o; osd_filter(&is, (1u << OSD_EL_COUNT) - 1, 0x1ff);
        for (int r = 0; r < OFDM_OSD_ROWS; r++) for (int c = 0; c < OFDM_OSD_COLS; c++) CHECK(!is.cell[r][c]);
    }

    /* symbols are Betaflight's: with another flight controller only the areas count */
    osd_look_t l = OSD_LOOK_DEFAULT;
    l.hide = 1u << OSD_EL_BATTERY;
    memset(&o, 0, sizeof o);
    o.cols = 53; o.rows = 20; o.have_status = 1;
    put(3, 3, "\x97" "16.4"); put(9, 30, "&7");
    memcpy(o.status + 1, "BTFL", 4); is = o; osd_prepare(&is, 1, &l); CHECK(there(3, 3, "\x97" "16.4") == 0);
    CHECK(there(9, 30, "&7") == 0 && rec_switch_read(&o) == 1);
    memcpy(o.status + 1, "INAV", 4); is = o; osd_prepare(&is, 1, &l); CHECK(there(3, 3, "\x97" "16.4") == 1);
    l.areas = 1; is = o; osd_prepare(&is, 0, &l); CHECK(there(3, 3, "\x97" "16.4") == 0 && there(9, 30, "&7") == 1);

    /* the record switch across the border of a hidden area: no half of it stays */
    memset(&o, 0, sizeof o);
    o.cols = 53; o.rows = 20;
    for (int c = 0; c + 1 < 53; c++) {
        memset(o.cell, 0, sizeof o.cell); put(0, c, "&3");
        is = o; osd_prepare(&is, 1, &l);
        for (int x = 0; x < 53; x++) CHECK(!is.cell[0][x]);
    }
    /* wild grids stay inside theirs (for the address sanitizer) */
    for (int k = 0; k < 2000; k++) {
        for (int r = 0; r < OFDM_OSD_ROWS; r++) for (int c = 0; c < OFDM_OSD_COLS; c++) o.cell[r][c] = (uint16_t)((unsigned)(k * 7919 + r * 131 + c * 31) * 2654435761u >> 23);
        is = o; osd_filter(&is, (unsigned)k, (unsigned)k >> 4);
    }
    printf("osd_filter: %s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}

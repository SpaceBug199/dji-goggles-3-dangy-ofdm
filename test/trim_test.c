/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Host test for view/trim.c: the panel's PLL, with a device tree and registers that are files in a temporary directory.
 * Both ways, from the repository root (the second as the viewer is built):
 *   cc -O2 -std=gnu11 -Wall -Wextra -o t test/trim_test.c -lm && ./t
 *   cc -O3 -ffast-math -fno-math-errno -fno-trapping-math -std=gnu11 -Wall -Wextra -o t test/trim_test.c -lm && ./t */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../gen/tg_open_ofdm_contract.h"

/* Relative paths: main() goes to the temporary directory */
#undef TG_CLOCK_NODE
#undef TG_CLOCK_REFERENCE
#undef TG_CLOCK_MEM
#undef TG_PANEL_FIXED
#define TG_CLOCK_NODE "pll"
#define TG_CLOCK_REFERENCE "tcxo"
#define TG_CLOCK_MEM "mem"
static int g_fixed;
#define TG_PANEL_FIXED g_fixed
#include "../view/trim.c"

static int fails;
#define CHECK(cond, ...) do { const int ok_ = (cond); printf(ok_ ? "ok   " : "FAIL "); printf(__VA_ARGS__); printf("\n"); fails += !ok_; } while (0)

/* 38.4 MHz * (123 + F / 2^24) / 1 / 2 / 1 = 2376 MHz, ten times the panel's 237.6 MHz: F is 0.75 */
enum { TCXO = 38400000, RATE = 2376000000u, M_ = 123, OWN = 0xc00000, TOP = 0xa5000000u,
       CTRL = 1u << 27 | 1u << 21 | 2u << 18 | 1u << 12 | M_, BASE = 0x3000, SIZE = 0x1000, SHIFT = 0x40, MEM = 0x5000 };
static uint8_t g_before[MEM], g_now[MEM];

static void file(const char *path, const void *b, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f || (n && fwrite(b, 1, n, f) != n) || fclose(f)) { perror(path); exit(1); }
}
static void prop(const char *path, int n, const uint32_t *w) {
    uint8_t b[32];
    for (int i = 0; i < n; i++) for (int k = 0; k < 4; k++) b[4 * i + k] = (uint8_t)(w[i] >> (24 - 8 * k));
    file(path, b, 4 * (size_t)n);
}
#define PROP(path, ...) do { const uint32_t w_[] = { __VA_ARGS__ }; prop(path, (int)(sizeof w_ / 4), w_); } while (0)
static void look(uint8_t *to) {
    FILE *f = fopen("mem", "rb");
    if (!f || fread(to, 1, MEM, f) != MEM) { perror("mem"); exit(1); }
    fclose(f);
}
static void registers(uint32_t ctrl, uint32_t frac) {
    for (int i = 0; i < (int)MEM; i++) g_before[i] = (uint8_t)(i * 37 + (i >> 8));
    memcpy(g_before + BASE + SHIFT, &ctrl, 4);
    memcpy(g_before + BASE + SHIFT + 8, &frac, 4);
    file("mem", g_before, MEM);
}
static uint32_t word(void) { uint32_t v; look(g_now); memcpy(&v, g_now + BASE + SHIFT + 8, 4); return v; }
/* All but the fraction as it was */
static int rest_same(void) {
    look(g_now);
    memcpy(g_now + BASE + SHIFT + 8, g_before + BASE + SHIFT + 8, 3);       /* little-endian: the low 24 bits */
    return !memcmp(g_now, g_before, MEM);
}
static int same(void) { look(g_now); return !memcmp(g_now, g_before, MEM); }

static void good(void) {
    mkdir("pll", 0700);
    PROP("pll/reg", BASE, SIZE);
    PROP("pll/dji,reg-shift", SHIFT, SHIFT + 4, SHIFT + 8, SHIFT + 12);
    PROP("pll/dji,clk-version", TG_CLOCK_VERSION);
    PROP("pll/dji,def-rate", RATE);
    PROP("tcxo", TCXO);
    file("pll/" TG_CLOCK_FIXED, "", 0);
    registers(CTRL, TOP | OWN);
}
static double ppm_of(uint32_t f) { return ((M_ + (f & FRACTION) / 16777216.0) / (M_ + 0.75) - 1) * 1e6; }

/* What is not the known PLL: the code, and not a byte written, not by the calls after it either */
static void refused(const char *what, int want) {
    const int rc = trim_open();
    trim_set(10); trim_own(); trim_close();
    CHECK(rc == want && same(), "%s: %d, registers untouched", what, rc);
    trim_close();
    good();
}

static double bits(uint64_t u) { double d; memcpy(&d, &u, 8); return d; }

int main(void) {
    char dir[] = "/tmp/trim_test.XXXXXX";
    if (sysconf(_SC_PAGESIZE) != 4096) { printf("needs pages of 4096 bytes\n"); return 1; }
    if (!mkdtemp(dir) || chdir(dir)) { perror(dir); return 1; }
    if (!freopen("log", "w", stderr)) return 1;
    good();

    trim_set(10); trim_own(); trim_close();
    CHECK(same(), "calls before trim_open do nothing");
    CHECK(trim_open() == 0 && same(), "the known PLL opens and is at its own rate, nothing changed");

    double worst = 0;
    int kept = 1;
    for (int i = -2500; i <= 2500; i++) {
        trim_set(i * 0.1);
        const double e = fabs(ppm_of(word()) - i * 0.1);
        if (e > worst) worst = e;
        kept &= rest_same();
    }
    CHECK(worst < 0.0005, "-250 to 250 ppm: off by at most %.6f ppm", worst);
    CHECK(kept, "only the 24 bits of the fraction move, the byte above stays");
    trim_set(20); CHECK(word() > (TOP | OWN), "ppm above 0 is faster");

    trim_set(12.5);
    const uint32_t at = word();
    const double bad[] = { 250.001, -250.001, 1e6, -1e6, 1e300, -1e300 };
    const uint64_t odd[] = { 0x7ff0000000000000, 0xfff0000000000000, 0x7ff8000000000000, 0xfff8000000000000, 0x7ff0000000000001, 0x7fffffffffffffff };
    int held = 1;
    for (int i = 0; i < 6; i++) { trim_set(bad[i]); held &= word() == at; }
    CHECK(held, "beyond the range: ignored, the last rate stays");
    held = 1;
    for (int i = 0; i < 6; i++) { volatile double d = bits(odd[i]); trim_set(d); held &= word() == at; }
    CHECK(held, "inf and NaN: ignored");
    trim_own(); CHECK(same(), "trim_own: the original fraction");
    trim_set(-250); CHECK(!same(), "and it can be moved again");
    CHECK(trim_open() == 0 && same(), "a second trim_open: 0, at its own rate");
    trim_set(33); trim_close(); CHECK(same(), "trim_close: the original fraction");
    trim_set(33); trim_own(); trim_close(); CHECK(same(), "calls after trim_close do nothing");
    CHECK(trim_open() == 0, "opens again"); trim_set(-33); trim_close(); CHECK(same(), "and closes again");

    const double left[] = { 250, -250, 3 };
    for (int i = 0; i < 3; i++) {
        registers(CTRL, TOP | (uint32_t)lround(OWN + left[i] * 1e-6 * (M_ + 0.75) * 16777216.0));
        const int rc = trim_open();
        CHECK(rc == 0 && word() == (TOP | OWN) && rest_same(), "%+.0f ppm left by a run that was killed: its own rate again", left[i]);
        trim_close();
    }
    good();

    g_fixed = 1; refused("the N3 (TG_PANEL_FIXED)", -1); g_fixed = 0;
    PROP("pll/dji,clk-version", TG_CLOCK_VERSION + 1); refused("another version", -1);
    unlink("pll/" TG_CLOCK_FIXED); refused("no mark that the kernel leaves the rate alone", -1);
    PROP("pll/dji,def-rate", RATE + RATE / 1000); refused("a rate 1000 ppm off", -1);
    PROP("pll/dji,def-rate", 0); refused("rate 0", -1);
    PROP("tcxo", 0); refused("reference 0", -1);
    PROP("tcxo", 24000000); refused("another reference", -1);
    registers(CTRL, TOP | (uint32_t)(OWN + 600e-6 * 123.75 * 16777216)); refused("a fraction 600 ppm off", -1);
    registers(CTRL & ~(1u << 27), TOP | OWN); refused("the fraction is off", -1);
    registers(CTRL & ~(0x3fu << 12), TOP | OWN); refused("N is 0", -1);
    registers(CTRL & ~(7u << 18), TOP | OWN); refused("P1 is 0", -1);
    registers(CTRL & ~(7u << 21), TOP | OWN); refused("P2 is 0", -1);
    registers(0, 0); refused("registers read 0", -1);
    registers(0xffffffff, 0xffffffff); refused("registers read all ones", -1);
    /* 123.98: 250 ppm up would need M + 1 */
    PROP("pll/dji,def-rate", 2380416000u); registers(CTRL, TOP | (uint32_t)(0.98 * 16777216)); refused("no room for the range within M", -1);
    PROP("pll/reg", BASE + 4, SIZE); refused("reg not on a page", -1);
    PROP("pll/reg", BASE, 8); refused("reg too small", -1);
    PROP("pll/reg", BASE, 0x20000); refused("reg too large", -1);
    PROP("pll/reg", BASE); refused("reg cut short", -1);
    PROP("pll/reg", BASE, SIZE, 0); refused("reg too long", -1);
    PROP("pll/dji,reg-shift", SHIFT + 2, SHIFT + 6, SHIFT + 10, SHIFT + 14); refused("shift not on a word", -1);
    PROP("pll/dji,reg-shift", SIZE - 12, SIZE - 8, SIZE - 4, SIZE); refused("shift outside reg", -1);
    PROP("pll/dji,reg-shift", SHIFT, SHIFT + 4, SHIFT + 12, SHIFT + 12); refused("another place for the fraction", -1);
    PROP("pll/dji,reg-shift", SHIFT, SHIFT + 4, SHIFT + 8, SHIFT + 16); refused("another last shift", -1);
    static const char *const FILES[] = { "pll/reg", "pll/dji,reg-shift", "pll/dji,clk-version", "pll/dji,def-rate", "tcxo" };
    for (int i = 0; i < 5; i++) {
        char what[64];
        snprintf(what, sizeof what, "no %s", FILES[i]);
        unlink(FILES[i]); refused(what, -1);
    }
    rename("mem", "away");
    const int rc = trim_open();
    trim_set(10); trim_own(); trim_close();
    rename("away", "mem");
    CHECK(rc == -2 && same(), "mem cannot be opened: %d, registers untouched", rc);
    /* a FIFO opens and has no mmap */
    rename("mem", "away"); if (mkfifo("mem", 0600)) return 1;
    const int rf = trim_open();
    trim_set(10); trim_own(); trim_close();
    unlink("mem"); rename("away", "mem");
    CHECK(rf == -2 && same(), "mem cannot be mapped: %d, registers untouched", rf);
    CHECK(trim_open() == 0 && same(), "and the known one still opens"); trim_close();

    for (int i = 0; i < 5; i++) unlink(FILES[i]);
    unlink("pll/" TG_CLOCK_FIXED); rmdir("pll"); unlink("mem"); unlink("log");
    if (chdir("/") || rmdir(dir)) printf("left behind: %s\n", dir);
    if (fails) printf("%d FAILED\n", fails); else printf("all ok\n");
    return fails != 0;
}

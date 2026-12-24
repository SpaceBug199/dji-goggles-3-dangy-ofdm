/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Who moves the panel's clock and when (view/panel_clock.c), with a clock that is only a number: the mark for a viewer that
 * was killed, DJI's camera view that takes the panel while the panel's thread moves it, and a crash at any moment.
 *   cc -O2 -Wall -Wextra -Iview -o t test/panel_clock_test.c view/panel_clock.c -lpthread && ./t */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../view/panel_clock.h"
#include "../view/trim.h"

static int fails;
#define CHECK(c, ...) do { const int ok_ = (c); fails += !ok_; printf("%s ", ok_ ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); } while (0)

/* trim.c's part */
static _Atomic int g_ppm, g_mapped;
static int g_opens, g_open_rc, g_slow;
int trim_open(void) { g_opens++; if (g_open_rc) return g_open_rc; g_mapped = 1; g_ppm = 0; return 0; }
void trim_set(double ppm) { if (!g_mapped) return; if (g_slow) usleep(20); g_ppm = (int)ppm; }
void trim_own(void) { if (g_mapped) g_ppm = 0; }
void trim_close(void) { trim_own(); g_mapped = 0; }

static char g_mark[64];
static int marked(void) { return access(g_mark, F_OK) == 0; }
static void leave_mark(void) { FILE *f = fopen(g_mark, "w"); if (f) fclose(f); }

static volatile int g_quit, g_sets;
static void *mover(void *a) { (void)a; while (!g_quit) { g_sets += panel_clock_set(100); usleep(1); } return NULL; }

int main(void) {
    char dir[] = "/tmp/panel_clock_test.XXXXXX";
    if (!mkdtemp(dir)) return 1;
    snprintf(g_mark, sizeof g_mark, "%s/mark", dir);

    panel_clock_start(g_mark, 0);
    CHECK(!panel_clock_open() && !panel_clock_set(10) && !g_opens, "setting off: never opened");
    panel_clock_give(); panel_clock_take(); panel_clock_own(); panel_clock_end();
    CHECK(!g_opens && !marked(), "nor by what else is called");

    leave_mark(); g_ppm = 77;
    panel_clock_start(g_mark, 0);
    CHECK(g_opens == 1 && !g_mapped && !g_ppm && !marked() && !panel_clock_is_open(), "off, but the last one was killed: its own rate, the mark gone");
    leave_mark(); g_open_rc = -2;
    panel_clock_start(g_mark, 0);
    CHECK(marked(), "it cannot be reached: the mark stays");
    unlink(g_mark);

    g_opens = 0;
    panel_clock_start(g_mark, 1);
    CHECK(!g_opens, "on: not before it is needed");
    CHECK(!panel_clock_open() && !panel_clock_open() && g_opens == 1 && !marked(), "not the known PLL: tried once, no mark");
    g_open_rc = 0;

    panel_clock_start("/nonexistent/dir/mark", 1);
    CHECK(!panel_clock_open() && !g_mapped, "no mark can be written: not moved");

    panel_clock_start(g_mark, 1);
    CHECK(panel_clock_open() && marked() && !panel_clock_open() && panel_clock_is_open(), "opens once, with the mark");
    CHECK(panel_clock_set(30) && g_ppm == 30, "moved");
    panel_clock_give();
    CHECK(!g_ppm && !panel_clock_set(40) && !g_ppm, "DJI's camera view: its own rate, and it stays so");
    panel_clock_take();
    CHECK(panel_clock_set(10) && g_ppm == 10, "and is moved again after it");
    panel_clock_give(); panel_clock_take();
    CHECK(!panel_clock_set(200) && !g_ppm && panel_clock_set(10) && g_ppm == 10, "given and taken between two calls: the first one is told");
    panel_clock_own();
    CHECK(!g_ppm && !panel_clock_set(200) && panel_clock_set(10), "its own rate between two channels: the same");

    pthread_t th;
    g_slow = 1;
    pthread_create(&th, NULL, mover, NULL);
    int bad = 0;
    for (int i = 0; i < 2000; i++) {
        usleep(100);
        panel_clock_give();
        for (int k = 0; k < 20; k++) bad += g_ppm != 0;
        usleep(50); bad += g_ppm != 0;
        panel_clock_take();
    }
    CHECK(!bad && g_sets > 100, "given 2000 times while a thread moves it (%d): never moved meanwhile", g_sets);
    g_quit = 1; pthread_join(th, NULL); g_quit = 0;
    panel_clock_end();
    CHECK(!g_ppm && !g_mapped && !marked() && !panel_clock_set(5), "the end: its own rate, no mark");

    /* a crash, while the other thread is about to write: after its write it finds the flag */
    int moved = 0, lost = 0;
    for (int i = 0; i < 200; i++) {
        const pid_t pid = fork();
        if (!pid) {
            if (!freopen("/dev/null", "w", stderr)) _exit(9);
            panel_clock_start(g_mark, 1);
            if (!panel_clock_open()) _exit(8);
            pthread_create(&th, NULL, mover, NULL);
            usleep(300 + i * 7);
            panel_clock_crash();
            usleep(3000);
            const int after = g_ppm;
            panel_clock_end();
            _exit(after ? 1 : marked() ? 0 : 2);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        moved += WEXITSTATUS(st) == 1; lost += WEXITSTATUS(st) > 1 || !WIFEXITED(st);
        unlink(g_mark);
    }
    CHECK(!moved && !lost, "200 crashes while it is moved: its own rate, the mark stays (%d, %d)", moved, lost);
    rmdir(dir);
    if (fails) printf("%d FAILED\n", fails); else printf("all ok\n");
    return fails != 0;
}

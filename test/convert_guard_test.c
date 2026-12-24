/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Host test for when a recording may be converted (convert_guard.h), the list of them (cells_list.h) and the command
 * itself (convert_run.c) from its arguments to its state file, with the JPEG encoder; the H.264 one is not there here,
 * so "auto" must say MOV and never leave an MP4.
 * cc -O2 -D_GNU_SOURCE -Iview -Igen -I<tinkerglass>/device/sdk -o t test/convert_guard_test.c view/convert_run.c view/convert_guard.c view/cells_convert.c view/mov_write.c view/venc_jpeg.c view/venc_omx.c view/venc_ienc.c view/venc_hal.c view/jpeg_sw.c view/settings.c view/ofdm_blocks.c view/ofdm_tables.c view/ofdm_conceal.c -lm -lpthread */
#include "cells_file.h"
#include "cells_list.h"
#include "convert_guard.h"
#include "convert_run.h"
#include "ofdm_datalink.h"
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/file.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static int g_soc = -1, g_charging;
int hud_battery_read(const char *path, int *soc, int *charging, long *at) {      /* hud.c's, with hud_warn_test */
    (void)path; *at = 0; *soc = g_soc; *charging = g_charging;
    return g_soc >= 0;
}

static char D[200];
static char *at(const char *name) { static char p[8][400]; static int k; k = (k + 1) & 7; snprintf(p[k], sizeof p[k], "%s/%s", D, name); return p[k]; }
static void text(const char *name, const char *s) { FILE *f = fopen(at(name), "w"); CHECK(f != NULL); if (f) { fputs(s, f); fclose(f); } }
static int says(const char *why, const char *want) { return want ? why && strstr(why, want) != NULL : !why; }

static int g_grow;
static void *dji(void *a) {                                    /* DJI's recorder */
    (void)a;
    for (int i = 0; i < 40 && g_grow; i++) { FILE *f = fopen(at("DCIM/DJI_001/DJI_0002.MP4"), "a"); if (f) { fputs("more", f); fclose(f); } usleep(10000); }
    return NULL;
}

static void guards(void) {
    guard_t g = { .run_dir = at(""), .battery_log = "x", .thermal = strdup(at("thermal")), .dcim = strdup(at("DCIM")), .out = D, .settle_ms = 60 };
    g.run_dir = D;
    int wait;
    CHECK(says(guard_begin(&g, 1000), NULL) && g.battery == -1 && g.free_bytes > 0);   /* a battery not known is no reason */
    CHECK(says(guard_begin(&g, 1ull << 60), "not enough space"));
    g_soc = 19; CHECK(says(guard_begin(&g, 1000), "battery"));
    g_charging = 1; CHECK(says(guard_begin(&g, 1000), NULL));
    g_charging = 0; g_soc = 20; CHECK(says(guard_begin(&g, 1000), NULL));
    g_soc = 10; CHECK(says(guard_still(&g, &wait), NULL));
    g_soc = 9; CHECK(says(guard_still(&g, &wait), "nearly empty"));
    g_soc = 80;
    text("thermal/thermal_zone0/temp", "41000\n"); text("thermal/thermal_zone1/temp", "-274000\n"); text("thermal/thermal_zone2/temp", "55\n");
    CHECK(says(guard_still(&g, &wait), NULL) && !wait && g.degrees == 55);
    text("thermal/thermal_zone0/temp", "81000\n"); CHECK(says(guard_still(&g, &wait), NULL) && wait && g.degrees == 81);
    text("thermal/thermal_zone0/temp", "75000\n"); CHECK(says(guard_still(&g, &wait), NULL) && wait);
    text("thermal/thermal_zone0/temp", "71000\n"); CHECK(says(guard_still(&g, &wait), NULL) && !wait);
    /* the viewer's lock */
    text("view.lock", "");
    CHECK(says(guard_begin(&g, 1000), NULL));
    const int fd = open(at("view.lock"), O_RDWR);
    CHECK(flock(fd, LOCK_EX) == 0);
    CHECK(says(guard_begin(&g, 1000), "receiving") && says(guard_still(&g, &wait), "receiving"));
    close(fd);
    CHECK(says(guard_begin(&g, 1000), NULL));
    /* DJI's recorder: an old file is none, one that grows is */
    text("DCIM/DJI_001/DJI_0001.MP4", "old");
    CHECK(says(guard_begin(&g, 1000), NULL) && says(guard_still(&g, &wait), NULL));
    text("DCIM/DJI_001/DJI_0002.MP4", "new");
    CHECK(says(guard_still(&g, &wait), "recording") && says(guard_still(&g, &wait), NULL));
    pthread_t t;
    g_grow = 1;
    pthread_create(&t, NULL, dji, NULL);
    usleep(20000);
    CHECK(says(guard_begin(&g, 1000), "recording"));
    g_grow = 0;
    pthread_join(t, NULL);
    CHECK(says(guard_begin(&g, 1000), NULL));
    const guard_t gone = { .run_dir = D, .out = "/nowhere/at/all" };
    g = gone;
    CHECK(says(guard_begin(&g, 0), "no SD card") && says(guard_still(&g, &wait), "gone"));
}

static void record(const char *name, int pictures) {
    static uint8_t rec[4u << 20], c[OFDM_MAX_STREAM + 64];
    const ofdm_mode_t *m = &OFDM_MODE_540P60;
    FILE *f = fopen(at(name), "wb");
    for (int k = 0; f && k < pictures; k++) {
        for (size_t i = 0; i < ofdm_mode_stream(m); i++) c[i] = (uint8_t)((i / 7 + (size_t)k) & 15u);
        fwrite(rec, 1, cells_put(rec, m, c, ofdm_mode_stream(m), NULL, 0, 0, 0, (uint32_t)k, (uint64_t)k * 16668u, 0, NULL), f);
    }
    if (f) fclose(f);
}

static void list(void) {
    static const char *const N[] = { "OFDM_0002.cells", "OFDM_0010.cells", "OFDM_0010_2.cells", "OFDM_0010_4.cells", "OFDM_0009.cells", "OFDM_0002.mp4",
                                     "OFDM_0009.mov", "OFDM_0011.avi", "IQ_0012.iqp", "OFDM_.cells", "OFDM_0013.cells.part", ".OFDM_0014.cells" };
    for (size_t i = 0; i < sizeof N / sizeof N[0]; i++) text(N[i], "12345");
    cells_item_t it[10];
    CHECK(cells_list(D, it, 10) == 3 && it[0].number == 10 && it[1].number == 9 && it[2].number == 2);
    CHECK(it[0].parts == 2 && it[0].bytes == 10 && !it[0].video && it[1].video == 2 && it[2].video == 1 && it[2].parts == 1);
    CHECK(cells_list(D, it, 2) == 2 && it[0].number == 10 && it[1].number == 9);
    CHECK(cells_list("/nowhere", it, 2) == 0);
    for (size_t i = 0; i < sizeof N / sizeof N[0]; i++) unlink(at(N[i]));
}

static int state_is(const char *want) {
    char b[600] = "";
    FILE *f = fopen(at(CONVERT_STATE), "r");
    if (f) { b[fread(b, 1, sizeof b - 1, f)] = 0; fclose(f); }
    if (!strstr(b, want)) printf("  state: %s", b);
    return strstr(b, want) != NULL;
}
static void command(void) {
    setenv("TG_RUN_DIR", D, 1);
    unsetenv("TG_CONFIG_FILE");
    g_soc = 80;
#define RUN(...) convert_main((int)(sizeof((char *[]){ __VA_ARGS__ }) / sizeof(char *)), (char *[]){ __VA_ARGS__ })
    CHECK(RUN("--dir", D) == 1 && state_is("state=failed\n") && state_is("why=no such lossless recording\n"));
    record("OFDM_0003.cells", 5); record("OFDM_0004.cells", 7);
    CHECK(RUN("--last", "--dir", D, "--backend", "jpeg") == 0 && state_is("state=done\npercent=100\n") && state_is("kind=MOV\nfile=OFDM_0004.mov\n"));
    CHECK(access(at("OFDM_0004.mov"), F_OK) == 0 && access(at("OFDM_0004.cells"), F_OK) == 0);
    CHECK(RUN("--file", "OFDM_0004.cells", "--dir", D, "--backend", "jpeg") == 0 && state_is("file=OFDM_0004-v2.mov\n"));    /* never over it */
    CHECK(RUN("--file", "OFDM_0003.cells", "--dir", D) == 0 && state_is("kind=MOV\nfile=OFDM_0003.mov\n") && access(at("OFDM_0003.mp4"), F_OK) < 0);
    CHECK(RUN("--file", "OFDM_0003.cells", "--dir", D, "--backend", "h264") == 1 && state_is("state=failed\n") && access(at("OFDM_0003.mp4"), F_OK) < 0);
    CHECK(RUN("--backend", "x264") == 2 && RUN("--what") == 2);
    const int fd = open(at(CONVERT_LOCK), O_RDWR | O_CREAT, 0644);
    CHECK(flock(fd, LOCK_EX) == 0 && RUN("--last", "--dir", D, "--backend", "jpeg") == 3);     /* one at a time */
    close(fd);
    g_soc = 5;
    CHECK(RUN("--last", "--dir", D, "--backend", "jpeg") == 1 && state_is("the battery is low"));
    g_soc = 80;
}

int main(void) {
    const char *t = getenv("TMPDIR");
    snprintf(D, sizeof D, "%s/convert_guard_XXXXXX", t && *t ? t : "/tmp");
    if (!mkdtemp(D)) return 2;
    static const char *const F[] = { "DCIM", "DCIM/DJI_001", "thermal", "thermal/thermal_zone0", "thermal/thermal_zone1", "thermal/thermal_zone2" };
    for (int i = 0; i < 6; i++) mkdir(at(F[i]), 0755);
    if (!freopen("/dev/null", "w", stderr)) return 2;
    guards(); list(); command();
    static const char *const N[] = { "OFDM_0003.cells", "OFDM_0004.cells", "OFDM_0003.mov", "OFDM_0004.mov", "OFDM_0004-v2.mov", CONVERT_STATE, CONVERT_LOCK, "view.lock",
                                     "DCIM/DJI_001/DJI_0001.MP4", "DCIM/DJI_001/DJI_0002.MP4", "thermal/thermal_zone0/temp", "thermal/thermal_zone1/temp", "thermal/thermal_zone2/temp" };
    for (size_t i = 0; i < sizeof N / sizeof N[0]; i++) unlink(at(N[i]));
    for (int i = 5; i >= 0; i--) rmdir(at(F[i]));
    CHECK(rmdir(D) == 0);                                      /* and nothing else was left */
    printf("%s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}

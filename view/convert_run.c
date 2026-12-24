/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "convert_run.h"
#include "cells_convert.h"
#include "cells_list.h"
#include "convert_guard.h"
#include "mov_write.h"
#include "osd_look.h"
#include "settings.h"
#include "tg_contract.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <time.h>

#define LOOK_MS 2000                    /* between two looks at battery, card, heat; DJI's file must have grown meanwhile */

static volatile int g_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }

typedef struct {
    guard_t  g;
    char     state[300], file[64];
    const char *kind;
    int64_t  looked;
    int      waits;
} run_t;

static int64_t ms_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void tell(const run_t *r, const char *state, int percent, int left, const char *why) {
    char tmp[320];
    snprintf(tmp, sizeof tmp, "%s.new", r->state);
    FILE *f = fopen(tmp, "we");
    if (!f) return;
    fprintf(f, "state=%s\npercent=%d\nleft=%d\nkind=%s\nfile=%s\nwhy=%s\n", state, percent, left, r->kind, r->file, why ? why : "");
    if (fclose(f) == 0) rename(tmp, r->state);
}

static int look(void *user, const conv_now_t *n, const char **why) {
    run_t *r = user;
    const int64_t t = ms_now();
    if (t - r->looked >= LOOK_MS) {
        const char *no = guard_still(&r->g, &r->waits);
        r->looked = t;
        if (no) { *why = no; return CONV_STOP; }
    }
    const double part = n->bytes_all ? (double)n->bytes / (double)n->bytes_all : 0.0;
    const int left = part > 0.01 ? (int)(n->seconds * (1.0 - part) / part + 0.5) : -1;
    tell(r, r->waits ? "wait" : "run", (int)(part * 100.0), left, r->waits ? "cooling down" : NULL);
    return r->waits ? CONV_WAIT : CONV_GO;
}

/* A name that no video has: OFDM_0006, OFDM_0006-v2 ... */
static int name_for(const char *dir, int number, const char *ext, char *name, size_t n) {
    char p[400];
    for (int v = 1; v < 100; v++) {
        if (v == 1) snprintf(name, n, "OFDM_%04d", number);
        else snprintf(name, n, "OFDM_%04d-v%d", number, v);
        snprintf(p, sizeof p, "%s/%s.%s", dir, name, ext);
        if (access(p, F_OK) < 0) return 0;
    }
    return -1;
}

int convert_main(int argc, char **argv) {
    const char *dir = CELLS_FOLDER, *backend = "auto", *file = NULL, *run = getenv("TG_RUN_DIR"), *cfg = getenv("TG_CONFIG_FILE");
    int quality = 0, threads = 0, osd = -1, hide = -1;
    for (int i = 0; i < argc; i++) {
        const int more = i + 1 < argc;
        if (!strcmp(argv[i], "--last")) file = NULL;
        else if (!strcmp(argv[i], "--file") && more) file = argv[++i];
        else if (!strcmp(argv[i], "--dir") && more) dir = argv[++i];
        else if (!strcmp(argv[i], "--backend") && more) backend = argv[++i];
        else if (!strcmp(argv[i], "--quality") && more) quality = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--threads") && more) threads = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--hide") && more) hide = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--no-osd")) osd = 0;
        else { fprintf(stderr, "convert: unknown: %s\n", argv[i]); return 2; }
    }
    run_t r = { .kind = "" };
    if (!run || !*run) run = "/tmp";
    snprintf(r.state, sizeof r.state, "%s/" CONVERT_STATE, run);
    const venc_ops_t *enc[2] = { NULL, NULL };                 /* the second where the first cannot be had at all */
    if (!strcmp(backend, "auto") || !strcmp(backend, "1")) { enc[0] = &venc_omx; enc[1] = &venc_jpeg; }
    else if (!strcmp(backend, "h264")) enc[0] = &venc_omx;
    else if (!strcmp(backend, "jpeg")) enc[0] = &venc_jpeg;
    else if (!strcmp(backend, "ienc")) enc[0] = &venc_ienc;
    else { fprintf(stderr, "convert: no such encoder: %s\n", backend); return 2; }

    char lock[300];
    snprintf(lock, sizeof lock, "%s/" CONVERT_LOCK, run);
    const int lfd = open(lock, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lfd < 0 || flock(lfd, LOCK_EX | LOCK_NB) < 0) { fprintf(stderr, "convert: another one runs\n"); return 3; }
    signal(SIGINT, on_sig); signal(SIGTERM, on_sig); signal(SIGHUP, on_sig);
    setpriority(PRIO_PROCESS, 0, 10);

    const char *why = NULL;
    static cells_item_t it[1000];
    const int n = cells_list(dir, it, 1000), number = file ? cells_number(strrchr(file, '/') ? strrchr(file, '/') + 1 : file) : n ? it[0].number : -1;
    const cells_item_t *me = NULL;
    for (int i = 0; i < n; i++) if (it[i].number == number) me = &it[i];
    static char part[CELLS_PARTS][400];
    char *files[CELLS_PARTS];
    conv_now_t now;
    char made[400] = "", name[64];
    int rc = -1;
    memset(&now, 0, sizeof now);
    if (!me) why = access(dir, R_OK) < 0 ? "no SD card, or no lossless recording on it" : "no such lossless recording";
    else {
        for (int k = 0; k < me->parts; k++) { cells_part_name(part[k], sizeof part[k], dir, number, k + 1); files[k] = part[k]; }
        const int swept = cells_convert_sweep(dir);
        if (swept) fprintf(stderr, "convert: %d unfinished video files of before deleted\n", swept);
        ofdm_settings_t set;
        ofdm_settings_read(cfg, &set);
        if (osd < 0) osd = set.osd;
        if (hide < 0) hide = set.conceal;
        for (int e = 0; e < 2 && enc[e]; e++) {
            const int avc = enc[e]->codec == MOV_AVC;
            r.kind = avc ? "MP4" : "MOV";
            snprintf(r.file, sizeof r.file, "OFDM_%04d.cells", number);
            r.g = (guard_t){ .run_dir = run, .analog_dir = TG_PATH_ANALOG_DIR, .battery_log = TG_PATH_BLACKBOX_LOG,
                             .thermal = "/sys/class/thermal", .dcim = CELLS_CARD "/DCIM", .out = dir, .settle_ms = LOOK_MS / 2 };
            tell(&r, "run", 0, -1, NULL);
            /* from the recording's own size: measured 0.70 of it for JPEG at quality 85, 0.2 for H.264 at venc_bitrate() */
            if ((why = guard_begin(&r.g, avc ? me->bytes * 3 / 10 : me->bytes * 8 / 10))) break;
            fprintf(stderr, "convert: OFDM_%04d.cells, %d part%s, %.0f MB; battery %d %%, %d degrees, %.1f GB free\n", number, me->parts,
                    me->parts > 1 ? "s" : "", me->bytes * 1e-6, r.g.battery, r.g.degrees, r.g.free_bytes * 1e-9);
            if (name_for(dir, number, avc ? "mp4" : "mov", name, sizeof name) < 0) { why = "too many videos of it"; break; }
            const char *data = getenv("TG_DATA_DIR");
            char osd_conf[300] = "";
            if (data && *data) snprintf(osd_conf, sizeof osd_conf, "%s/%s", data, OSD_CONF_FILE);
            const conv_t c = { .files = files, .n_files = me->parts, .dir = dir, .name = name, .enc = enc[e], .threads = threads, .osd = osd,
                               .osd_font = set.osd_font, .osd_sign = set.rec_switch, .osd_conf = osd_conf, .hide = hide, .quality = quality, .stop = &g_stop,
                               .look = look, .user = &r };
            r.looked = ms_now();
            rc = cells_convert(&c, &now, made, sizeof made, &why);
            if (rc >= 0 || now.pictures > 32 || e || !enc[1]) break;
            fprintf(stderr, "convert: encoder %s: %s; now %s\n", enc[e]->name, why ? why : "?", enc[1]->name);
        }
    }
    if (!rc) {
        const char *b = strrchr(made, '/');
        snprintf(r.file, sizeof r.file, "%s", b ? b + 1 : made);
    }
    tell(&r, !rc ? "done" : rc == 1 ? "stopped" : "failed", !rc ? 100 : 0, 0, why);
    const double shown = now.rate_1000 ? (now.pictures + now.repeated) * 1000.0 / now.rate_1000 : 0.0;
    fprintf(stderr, "convert: %s%s%s: %u pictures, %u repeated, %.1f s of video in %.1f s, %.1f MB; a picture: decode %.1f, draw %.1f, encode and write %.1f ms\n",
            !rc ? "done" : rc == 1 ? "stopped" : "failed", why ? ": " : "", why ? why : "", now.pictures, now.repeated, shown, now.seconds, now.out_bytes * 1e-6,
            now.us_decode * 1e-3 / (now.pictures ? now.pictures : 1u), now.us_draw * 1e-3 / (now.pictures ? now.pictures : 1u),
            now.us_encode * 1e-3 / (now.pictures ? now.pictures : 1u));
    close(lfd);
    return !rc ? 0 : 1;
}

/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "convert_guard.h"
#include "../src/analog.h"
#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

int hud_battery_read(const char *path, int *soc, int *charging, long *at);     /* hud.h, whose drawing is not wanted here */

static int receiving(const guard_t *g) {                       /* the viewer holds its lock; looked at shared, as entry.c does */
    char p[300];
    snprintf(p, sizeof p, "%s/view.lock", g->run_dir);
    const int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    const int free_ = flock(fd, LOCK_SH | LOCK_NB) == 0;
    close(fd);
    return !free_;
}

static void battery(guard_t *g) {
    long at;
    g->battery = -1; g->charging = 0;
    if (g->battery_log && !hud_battery_read(g->battery_log, &g->battery, &g->charging, &at)) g->battery = -1;
}

static void degrees(guard_t *g) {
    g->degrees = -1;
    DIR *d = g->thermal ? opendir(g->thermal) : NULL;
    for (struct dirent *e; d && (e = readdir(d));) {
        char p[300];
        int t = 0;
        if (strncmp(e->d_name, "thermal_zone", 12)) continue;
        snprintf(p, sizeof p, "%s/%s/temp", g->thermal, e->d_name);
        FILE *f = fopen(p, "re");
        if (!f) continue;
        if (fscanf(f, "%d", &t) == 1) {
            if (t >= 1000 || t <= -1000) t /= 1000;            /* thousandths on most sensors */
            if (t > 0 && t < 150 && t > g->degrees) g->degrees = t;
        }
        fclose(f);
    }
    if (d) closedir(d);
    if (g->degrees >= GUARD_HOT) g->hot = 1;
    else if (g->degrees < GUARD_COOL) g->hot = 0;
}

static void card(guard_t *g) {
    struct statvfs v;
    g->free_bytes = statvfs(g->out, &v) == 0 ? (int64_t)v.f_bavail * (int64_t)v.f_frsize : -1;
}

/* DJI's recorder says nothing outside its own process, but its newest file grows */
static void newest(guard_t *g) {
    __typeof__(g->newest) now = { .mtime = -1 };
    DIR *d = g->dcim ? opendir(g->dcim) : NULL;
    for (struct dirent *e; d && (e = readdir(d));) {
        char p[600];
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", g->dcim, e->d_name);
        DIR *s = opendir(p);
        for (struct dirent *f; s && (f = readdir(s));) {
            struct stat st;
            char q[900];
            snprintf(q, sizeof q, "%s/%s", p, f->d_name);
            if (f->d_name[0] == '.' || stat(q, &st) < 0 || !S_ISREG(st.st_mode) || (int64_t)st.st_mtime < now.mtime) continue;
            now.mtime = (int64_t)st.st_mtime; now.size = (int64_t)st.st_size;
            snprintf(now.name, sizeof now.name, "%.79s", f->d_name);
        }
        if (s) closedir(s);
    }
    if (d) closedir(d);
    g->recording = now.mtime >= 0 && g->newest.name[0] && (strcmp(now.name, g->newest.name) || now.size != g->newest.size);
    g->newest = now;
    if (!now.name[0]) snprintf(g->newest.name, sizeof g->newest.name, "-");      /* looked at, none there */
}

static const char *busy(const guard_t *g) {
    if (receiving(g)) return "OpenOFDM is receiving";
    if (g->analog_dir && ofdm_analog_state(g->analog_dir) > 0) return "Analog is receiving";
    return NULL;
}

const char *guard_begin(guard_t *g, uint64_t need) {
    const char *why = busy(g);
    if (why) return why;
    battery(g);
    if (g->battery >= 0 && g->battery < GUARD_BEGIN && !g->charging) return "the battery is low: charge the goggles first";
    card(g);
    if (g->free_bytes < 0) return "no SD card";
    if ((uint64_t)g->free_bytes < need + GUARD_FREE) return "not enough space on the card";
    degrees(g);
    g->newest.name[0] = 0;
    newest(g);
    usleep((useconds_t)g->settle_ms * 1000u);
    newest(g);
    return g->recording ? "the goggles are recording" : NULL;
}

const char *guard_still(guard_t *g, int *wait) {
    const char *why = busy(g);
    *wait = 0;
    if (why) return why;
    battery(g);
    if (g->battery >= 0 && g->battery < GUARD_END && !g->charging) return "the battery is nearly empty";
    card(g);
    if (g->free_bytes < 0) return "the SD card is gone";
    if ((uint64_t)g->free_bytes < GUARD_FREE) return "the card is full";
    newest(g);
    if (g->recording) return "the goggles are recording";
    degrees(g);
    *wait = g->hot;
    return NULL;
}

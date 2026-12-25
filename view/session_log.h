/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef OFDM_SESSION_LOG_H
#define OFDM_SESSION_LOG_H

#include <time.h>
#include "../src/paths.h"

static inline const char *ofdm_utc(char utc[32], time_t now) {
    struct tm tm;
    if (now <= 0 || !gmtime_r(&now, &tm) || tm.tm_year == 70 ||
        !strftime(utc, 32, "%Y-%m-%dT%H:%M:%SZ", &tm)) return "unknown";
    return utc;
}

/* The index's "version" is Tinkerglass's. Each mod has its own "mod <id> <version> mod" line. */
static inline void ofdm_log_session(FILE *out, time_t now) {
    char path[512], line[512], version[64] = "unknown", utc[32];
    static const char prefix[] = "mod open_ofdm ";
    snprintf(path, sizeof path, "%s/%s", ofdm_current_dir(), TG_FILE_INDEX);
    FILE *f = fopen(path, "re");
    if (!f) {  /* N3 */
        snprintf(path, sizeof path, "%s/flat.index", ofdm_current_dir());
        f = fopen(path, "re");
    }
    if (f) {
        while (fgets(line, sizeof line, f)) {
            if (!strncmp(line, prefix, sizeof prefix - 1) &&
                sscanf(line + sizeof prefix - 1, "%63s", version) == 1) break;
        }
        fclose(f);
    }
    fprintf(out, "\n==== open_ofdm version=%s utc=%s\n", version, ofdm_utc(utc, now));
}

/* The goggles' wall clock at the start of each attempt, including a radio restart during reception. */
static inline void ofdm_log_load(FILE *out, const char *image, time_t now) {
    char utc[32];
    const char *base = strrchr(image, '/');
    fprintf(out, "open_ofdm: Sparrow2 load image=%s utc=%s\n", base ? base + 1 : image, ofdm_utc(utc, now));
}

#endif

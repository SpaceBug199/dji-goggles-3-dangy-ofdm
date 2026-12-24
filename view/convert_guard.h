/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* convert_guard.h: may a recording be converted now, and still? Not while the goggles receive or record, not on a nearly
 * empty battery or a full card; when they are hot it waits. The temperatures are chosen, not measured on goggles. */
#ifndef OFDM_CONVERT_GUARD_H
#define OFDM_CONVERT_GUARD_H
#include <stdint.h>

#ifndef GUARD_FREE
#define GUARD_FREE   (300ull << 20)     /* bytes left on the card, as the recorders leave (cells_rec.c) */
#endif
#define GUARD_BEGIN  20                 /* percent of the battery to begin with */
#define GUARD_END    10                 /* and to stop at */
#define GUARD_HOT    80                 /* degrees C of the hottest sensor: wait */
#define GUARD_COOL   72                 /* go on */

typedef struct {
    const char *run_dir;                /* the mod's: view.lock */
    const char *analog_dir;             /* NULL: not looked at */
    const char *battery_log;            /* TG_PATH_BLACKBOX_LOG */
    const char *thermal;                /* /sys/class/thermal */
    const char *dcim;                   /* DJI's recordings */
    const char *out;                    /* the folder the video goes to */
    int         settle_ms;              /* between two looks at DJI's newest file at the beginning */
    /* as found: */
    int         battery, charging;      /* percent, -1 not known */
    int         degrees;                /* -1 not known */
    int64_t     free_bytes;             /* -1 not known */
    int         hot;
    struct { char name[80]; int64_t size, mtime; } newest;
    int         recording;              /* DJI's newest file grew between two looks */
} guard_t;

/* NULL: go; else why not. need: bytes the video will take, estimated */
const char *guard_begin(guard_t *g, uint64_t need);
/* The same while it runs; *wait: too hot just now */
const char *guard_still(guard_t *g, int *wait);
#endif

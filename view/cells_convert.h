/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* A lossless recording (.cells) to a video that plays, on the goggles: read, decoded, broken blocks hidden, OSD drawn in,
 * square pixels, encoded, written. The recording is only read. One picture after another, each shared by a few threads.
 *
 * Every picture gets the place its time asks for at the camera's rate (cells_place(), as tools/cells.c); where one is
 * missing the last one stands. The video is made as NAME.part and gets its name when it is whole: a stop, an error or a
 * full card leaves nothing behind, a crash a .part file that cells_convert_sweep() takes away at the next start. */
#ifndef OFDM_CELLS_CONVERT_H
#define OFDM_CELLS_CONVERT_H
#include <stdint.h>
#include "venc.h"

typedef struct {
    uint64_t bytes, bytes_all;          /* of the recording */
    uint64_t out_bytes;
    uint32_t pictures, repeated;        /* read; put in again for missing ones */
    uint32_t rate_1000;
    double   seconds;                   /* since the start */
    uint64_t us_decode, us_draw, us_encode;   /* spent on; encode with writing */
} conv_now_t;

enum { CONV_GO, CONV_WAIT, CONV_STOP };
typedef struct {
    char *const *files;                 /* the parts of one recording, in order */
    int          n_files;
    const char  *dir, *name;            /* the video: dir/name.mp4, .mov, further parts name_2 ... */
    const venc_ops_t *enc;
    int          threads;
    int          osd, osd_font, osd_sign;     /* 1: draw it; OSD_FONT_*; 1: without the record switch's sign (osd_burn.h) */
    const char  *osd_conf;              /* the OSD's fine settings (osd_look.h), NULL: none */
    int          hide;                  /* 0 as received, 1 as "Hide", 2 as "Hide rows" */
    uint32_t     bitrate;               /* 0: venc_bitrate() */
    int          quality;               /* 0: the encoder's own */
    uint64_t     part;                  /* bytes a file at most, 0: 3.9 GB (FAT32) */
    const volatile int *stop;           /* set: end, and leave nothing */
    /* a few times a second. CONV_WAIT: again a moment later, nothing is done meanwhile; CONV_STOP with *why: end */
    int        (*look)(void *user, const conv_now_t *now, const char **why);
    void        *user;
} conv_t;

/* 0 done, 1 stopped by *stop, -1 failed; *why tells. now: as it was at the end; made: the first file's path */
int cells_convert(const conv_t *c, conv_now_t *now, char *made, size_t made_n, const char **why);
/* .part files of ours in the folder (left by a crash) deleted; how many. Only while no conversion runs */
int cells_convert_sweep(const char *dir);
#endif

/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* venc_hal.h: what the two hardware encoders need of DJI's HAL (libduml_hal.so) outside the viewer: its start, once a
 * process, with the memory device and the JPEG encoder made known. As screen.c, which has a start of its own: never both. */
#ifndef OFDM_VENC_HAL_H
#define OFDM_VENC_HAL_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int (*initialize)(void *);
    int (*open)(const char *, void *, void **);
    int (*start)(void *, void *);
    int (*stop)(void *, void *);
    int (*close)(void *);
    int (*mem_alloc)(void *, void **, uint32_t, uint32_t, uint32_t, uint32_t);
    int (*mem_map)(void *, void **);
    int (*mem_sync)(void *, uint32_t);
    int (*mem_sync_ext)(void *, uint32_t, uint32_t, size_t);
    int (*mem_free)(void *);
    void *vcodec;                       /* libduml_vcodec.so, NULL: not there */
    int   ienc;                         /* 1: "/dev/ienc" was made known */
} venc_hal_t;
/* NULL with *why when it cannot be had. ienc: the JPEG encoder too; it counts at the first call only */
const venc_hal_t *venc_hal(int ienc, const char **why);
#endif

/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* What venc_omx.c is tried with where there is no DJI core: the host test hands in one of its own */
#ifndef OFDM_VENC_OMX_H
#define OFDM_VENC_OMX_H
#include "omx_il.h"
typedef struct {
    int32_t (*init)(void);
    int32_t (*deinit)(void);
    int32_t (*get)(void **c, char *name, void *app, omx_calls_t *calls);
    int32_t (*free)(void *c);
} omx_core_t;
extern const omx_core_t *venc_omx_core;     /* NULL: libOmxCore.so */
extern int venc_omx_talk;                   /* 1: every step to stderr, for the probe */
#define VENC_OMX_NAME "OMX.dji.video_encoder.avc.vc8000e"
#endif

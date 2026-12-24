/* SPDX-License-Identifier: MIT */
/* The part of the OpenMAX IL 1.1 interface that venc_omx.c uses: numbers and structures are the standard's (OMX_Core.h,
 * OMX_Component.h, OMX_Index.h, OMX_Video.h, OMX_IVCommon.h), under short names. Nothing here is read off DJI's libraries.
 *
 * Copyright (c) 2008 The Khronos Group Inc.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
 * documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
 * rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
 * persons to whom the Software is furnished to do so, subject to the following conditions: The above copyright notice and
 * this permission notice shall be included in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
 * WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
 * COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#ifndef OFDM_OMX_IL_H
#define OFDM_OMX_IL_H
#include <stdint.h>

#define OMX_VERSION 0x00000001u         /* 1.0: what DJI's components took on the N3 (docs/N3-DEBUG-ACCESS.md) */

enum { OMX_CMD_STATE, OMX_CMD_FLUSH, OMX_CMD_PORT_DISABLE, OMX_CMD_PORT_ENABLE };
enum { OMX_ST_INVALID, OMX_ST_LOADED, OMX_ST_IDLE, OMX_ST_EXECUTING };
enum { OMX_EV_DONE, OMX_EV_ERROR, OMX_EV_MARK, OMX_EV_PORT, OMX_EV_FLAG };
enum { OMX_FLAG_EOS = 0x01, OMX_FLAG_ENDOFFRAME = 0x10, OMX_FLAG_SYNC = 0x20, OMX_FLAG_EXTRA = 0x40, OMX_FLAG_CONFIG = 0x80 };
enum { OMX_IX_PORT = 0x02000001, OMX_IX_BITRATE = 0x06000004, OMX_IX_AVC = 0x0600000d };
enum { OMX_CODING_AVC = 7, OMX_COLOR_NV12 = 21, OMX_RATE_VARIABLE = 1, OMX_AVC_HIGH = 8 };

typedef struct {
    uint32_t size, version, port, dir;                         /* dir: 0 in, 1 out */
    uint32_t count, count_min, bytes, enabled, populated, domain;     /* domain: 1 video */
    struct {
        char    *mime;
        void    *render;
        uint32_t w, h;
        int32_t  stride;
        uint32_t slice, bitrate, rate_q16, conceal, coding, color;
        void    *window;
    } v;                                                       /* (a union with the audio's, which is no larger) */
    uint32_t contiguous, alignment;
} omx_port_t;

typedef struct { uint32_t size, version, port, control, target; } omx_bitrate_t;

typedef struct {
    uint32_t size, version, port, slice_spacing, p_frames, b_frames, hadamard, refs, ref0, ref1, uep, fmo, aso, rs, profile, level,
             types, frame_mbs, mbaff, cabac, weighted_p, weighted_b, const_intra, direct8, direct_spatial, cabac_idc, loop_filter;
} omx_avc_t;

typedef struct {
    uint32_t size, version;
    uint8_t *data;
    uint32_t room, filled, offset;
    void    *app, *platform, *in_private, *out_private, *mark, *mark_data;
    uint32_t tick;
    int64_t  t_us;
    uint32_t flags, out_port, in_port;
} omx_buf_t;

typedef struct {
    int32_t (*event)(void *c, void *app, uint32_t ev, uint32_t a, uint32_t b, void *data);
    int32_t (*emptied)(void *c, void *app, omx_buf_t *b);
    int32_t (*filled)(void *c, void *app, omx_buf_t *b);
} omx_calls_t;

typedef struct {
    uint32_t size, version;
    void *priv, *app;
    void *get_version;
    int32_t (*command)(void *c, uint32_t cmd, uint32_t param, void *data);
    int32_t (*get)(void *c, uint32_t index, void *p);
    int32_t (*set)(void *c, uint32_t index, void *p);
    void *get_config, *set_config, *get_extension;
    int32_t (*state)(void *c, uint32_t *st);
    void *tunnel, *use_buffer;
    int32_t (*alloc)(void *c, omx_buf_t **b, uint32_t port, void *app, uint32_t bytes);
    int32_t (*free)(void *c, uint32_t port, omx_buf_t *b);
    int32_t (*empty)(void *c, omx_buf_t *b);
    int32_t (*fill)(void *c, omx_buf_t *b);
} omx_comp_t;
#endif

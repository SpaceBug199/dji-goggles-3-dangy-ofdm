/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* A small baseline JPEG encoder (NV12 in, 4:2:0, the standard's own Huffman tables) for the converter where no encoder of
 * the goggles can be had. Each row of 16 lines stands for itself (restart markers), so several threads can share a picture. */
#ifndef OFDM_JPEG_SW_H
#define OFDM_JPEG_SW_H
#include <stddef.h>
#include <stdint.h>

#define JPEG_HEAD_MAX 700
typedef struct {
    int     w, h, rows, cols;           /* rows, cols: of 16x16 */
    float   div[2][64];                 /* 1 / quantizer, with the transform's own scale; luma, chroma */
    uint8_t q[2][64];                   /* as the file has them, zigzag */
} jpeg_sw_t;

int    jpeg_sw_init(jpeg_sw_t *j, int w, int h, int quality);     /* quality 1..100; <0: this size cannot be */
size_t jpeg_sw_head(const jpeg_sw_t *j, uint8_t out[JPEG_HEAD_MAX]);
size_t jpeg_sw_row_max(const jpeg_sw_t *j);                       /* bytes a row takes at most */
/* Row 0..rows-1 of the picture, ending in its restart marker or, the last, in the end of the file. Any thread */
size_t jpeg_sw_row(const jpeg_sw_t *j, const uint8_t *y, const uint8_t *uv, int stride, int row, uint8_t *out);
#endif

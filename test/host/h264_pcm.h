/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* H.264 that any player decodes, bit for bit what went in, for the tests: every block as it is (I_PCM), or "as before" for
 * the whole picture (P_Skip). As large as the picture: no encoder for anything else. */
#ifndef H264_PCM_H
#define H264_PCM_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t *p; size_t n; uint32_t acc; int bits; } h264_bits_t;
static void h264_byte(h264_bits_t *b, uint8_t v) {             /* never 00 00 0x inside a unit */
    if (b->n >= 2 && !b->p[b->n - 1] && !b->p[b->n - 2] && v <= 3) b->p[b->n++] = 3;
    b->p[b->n++] = v;
}
static void h264_u(h264_bits_t *b, uint32_t v, int n) {
    while (n--) { b->acc = b->acc << 1 | (v >> n & 1u); if (++b->bits == 8) { h264_byte(b, (uint8_t)b->acc); b->acc = 0; b->bits = 0; } }
}
static void h264_ue(h264_bits_t *b, uint32_t v) { int n = 0; v++; while (v >> (n + 1)) n++; h264_u(b, 0, n); h264_u(b, v, n + 1); }
static void h264_align(h264_bits_t *b) { while (b->bits) h264_u(b, 0, 1); }
static size_t h264_unit(uint8_t *out, int head, h264_bits_t *b) {   /* start code, header, what is in b with its end */
    h264_u(b, 1, 1); h264_align(b);
    static const uint8_t S[4] = { 0, 0, 0, 1 };
    memcpy(out, S, 4); out[4] = (uint8_t)head;
    memcpy(out + 5, b->p, b->n);
    return b->n + 5;
}
static size_t h264_room(int w, int h) { return (size_t)w * (size_t)h * 5 / 2 + 65536; }
/* SPS and PPS */
static size_t h264_sets(uint8_t *out, int w, int h) {
    uint8_t m[128];
    const int W = (w + 15) / 16, H = (h + 15) / 16;
    h264_bits_t b = { m, 0, 0, 0 };
    h264_u(&b, 66, 8); h264_u(&b, 0xc0, 8); h264_u(&b, 51, 8);
    h264_ue(&b, 0); h264_ue(&b, 0); h264_ue(&b, 2); h264_ue(&b, 1); h264_u(&b, 0, 1);
    h264_ue(&b, (uint32_t)W - 1); h264_ue(&b, (uint32_t)H - 1); h264_u(&b, 1, 1); h264_u(&b, 1, 1);
    const int cr = (16 * W - w) / 2, cb = (16 * H - h) / 2;
    h264_u(&b, cr || cb, 1);
    if (cr || cb) { h264_ue(&b, 0); h264_ue(&b, (uint32_t)cr); h264_ue(&b, 0); h264_ue(&b, (uint32_t)cb); }
    h264_u(&b, 0, 1);
    size_t n = h264_unit(out, 0x67, &b);
    b = (h264_bits_t){ m, 0, 0, 0 };
    h264_ue(&b, 0); h264_ue(&b, 0); h264_u(&b, 0, 2); h264_ue(&b, 0); h264_ue(&b, 0); h264_ue(&b, 0); h264_u(&b, 0, 3);
    h264_ue(&b, 0); h264_ue(&b, 0); h264_ue(&b, 0); h264_u(&b, 4, 3);
    return n + h264_unit(out + n, 0x68, &b);
}
/* A whole picture (NV12), one that stands alone */
static size_t h264_whole(uint8_t *out, const uint8_t *y, const uint8_t *uv, int stride, int w, int h, unsigned idr) {
    uint8_t *m = malloc(h264_room(w, h));
    h264_bits_t b = { m, 0, 0, 0 };
    h264_ue(&b, 0); h264_ue(&b, 7); h264_ue(&b, 0); h264_u(&b, 0, 4); h264_ue(&b, idr & 1u); h264_u(&b, 0, 2); h264_ue(&b, 0); h264_ue(&b, 1);
#define AT(v, n) ((v) < (n) ? (v) : (n) - 1)
    for (int r = 0; r < (h + 15) / 16; r++) for (int c = 0; c < (w + 15) / 16; c++) {
        h264_ue(&b, 25); h264_align(&b);
        for (int i = 0; i < 16; i++) for (int k = 0; k < 16; k++) h264_byte(&b, y[AT(16 * r + i, h) * stride + AT(16 * c + k, w)]);
        for (int p = 0; p < 2; p++) for (int i = 0; i < 8; i++) for (int k = 0; k < 8; k++)
            h264_byte(&b, uv[AT(8 * r + i, h / 2) * stride + 2 * AT(8 * c + k, w / 2) + p]);
    }
#undef AT
    const size_t n = h264_unit(out, 0x65, &b);
    free(m);
    return n;
}
/* The picture before once more; num: how many since the last whole one, from 1 on */
__attribute__((unused)) static size_t h264_same(uint8_t *out, int w, int h, unsigned num) {
    uint8_t m[64];
    h264_bits_t b = { m, 0, 0, 0 };
    h264_ue(&b, 0); h264_ue(&b, 5); h264_ue(&b, 0); h264_u(&b, num & 15u, 4); h264_u(&b, 0, 3); h264_ue(&b, 0); h264_ue(&b, 1);
    h264_ue(&b, (uint32_t)((w + 15) / 16 * ((h + 15) / 16)));
    return h264_unit(out, 0x61, &b);
}
#endif

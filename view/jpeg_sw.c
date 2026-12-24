/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "jpeg_sw.h"
#include <pthread.h>
#include <string.h>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

/* ITU-T T.81, Annex K: the tables most files have */
static const uint8_t Q[2][64] = {
    { 16,11,10,16,24,40,51,61, 12,12,14,19,26,58,60,55, 14,13,16,24,40,57,69,56, 14,17,22,29,51,87,80,62,
      18,22,37,56,68,109,103,77, 24,35,55,64,81,104,113,92, 49,64,78,87,103,121,120,101, 72,92,95,98,112,100,103,99 },
    { 17,18,24,47,99,99,99,99, 18,21,26,66,99,99,99,99, 24,26,56,99,99,99,99,99, 47,66,99,99,99,99,99,99,
      99,99,99,99,99,99,99,99, 99,99,99,99,99,99,99,99, 99,99,99,99,99,99,99,99, 99,99,99,99,99,99,99,99 } };
static const uint8_t ZZ[64] = {            /* the place in the zigzag of each coefficient */
    0,1,5,6,14,15,27,28, 2,4,7,13,16,26,29,42, 3,8,12,17,25,30,41,43, 9,11,18,24,31,40,44,53,
    10,19,23,32,39,45,52,54, 20,22,33,38,46,51,55,60, 21,34,37,47,50,56,59,61, 35,36,48,49,57,58,62,63 };
static const uint8_t DC_N[2][16] = { { 0,1,5,1,1,1,1,1,1 }, { 0,3,1,1,1,1,1,1,1,1,1 } };
static const uint8_t DC_V[12] = { 0,1,2,3,4,5,6,7,8,9,10,11 };
static const uint8_t AC_N[2][16] = { { 0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,0x7d }, { 0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,0x77 } };
static const uint8_t AC_V[2][162] = {
    { 0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,0x22,0x71,0x14,0x32,0x81,0x91,0xa1,0x08,
      0x23,0x42,0xb1,0xc1,0x15,0x52,0xd1,0xf0,0x24,0x33,0x62,0x72,0x82,0x09,0x0a,0x16,0x17,0x18,0x19,0x1a,0x25,0x26,0x27,0x28,
      0x29,0x2a,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,
      0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x83,0x84,0x85,0x86,0x87,0x88,0x89,
      0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,
      0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe1,0xe2,
      0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf1,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,0xf9,0xfa },
    { 0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,
      0xa1,0xb1,0xc1,0x09,0x23,0x33,0x52,0xf0,0x15,0x62,0x72,0xd1,0x0a,0x16,0x24,0x34,0xe1,0x25,0xf1,0x17,0x18,0x19,0x1a,0x26,
      0x27,0x28,0x29,0x2a,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,
      0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x82,0x83,0x84,0x85,0x86,0x87,
      0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,
      0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,
      0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,0xf9,0xfa } };

typedef struct { uint16_t code; uint8_t len; } huff_t;
static huff_t g_dc[2][12], g_ac[2][256];
static void codes(huff_t *t, const uint8_t n[16], const uint8_t *v) {
    unsigned code = 0;
    for (int l = 0; l < 16; l++, code <<= 1) for (int i = 0; i < n[l]; i++) t[*v++] = (huff_t){ (uint16_t)code++, (uint8_t)(l + 1) };
}
static void tables(void) { for (int c = 0; c < 2; c++) { codes(g_dc[c], DC_N[c], DC_V); codes(g_ac[c], AC_N[c], AC_V[c]); } }

int jpeg_sw_init(jpeg_sw_t *j, int w, int h, int quality) {
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    static const float S[8] = { 1.0f, 1.387039845f, 1.306562965f, 1.175875602f, 1.0f, 0.785694958f, 0.541196100f, 0.275899379f };
    if (w < 16 || h < 16 || w > 4096 || h > 4096 || (w | h) & 1) return -1;
    pthread_once(&once, tables);
    quality = quality < 1 ? 1 : quality > 100 ? 100 : quality;
    const int f = quality < 50 ? 5000 / quality : 200 - 2 * quality;
    j->w = w; j->h = h; j->cols = (w + 15) / 16; j->rows = (h + 15) / 16;
    for (int c = 0; c < 2; c++) for (int i = 0; i < 64; i++) {
        int q = (Q[c][i] * f + 50) / 100;
        q = q < 1 ? 1 : q > 255 ? 255 : q;
        j->q[c][ZZ[i]] = (uint8_t)q;
        j->div[c][i] = 1.0f / ((float)q * S[i / 8] * S[i % 8] * 8.0f);
    }
    return 0;
}

size_t jpeg_sw_head(const jpeg_sw_t *j, uint8_t *out) {
    uint8_t *p = out;
    static const uint8_t JFIF[] = { 0xff,0xd8, 0xff,0xe0,0,16,'J','F','I','F',0,1,1,0,0,1,0,1,0,0 };
    memcpy(p, JFIF, sizeof JFIF); p += sizeof JFIF;
    for (int c = 0; c < 2; c++) { *p++ = 0xff; *p++ = 0xdb; *p++ = 0; *p++ = 67; *p++ = (uint8_t)c; memcpy(p, j->q[c], 64); p += 64; }
    const uint8_t sof[] = { 0xff,0xc0,0,17,8, (uint8_t)(j->h >> 8), (uint8_t)j->h, (uint8_t)(j->w >> 8), (uint8_t)j->w, 3, 1,0x22,0, 2,0x11,1, 3,0x11,1,
                            0xff,0xdd,0,4, (uint8_t)(j->cols >> 8), (uint8_t)j->cols };
    memcpy(p, sof, sizeof sof); p += sizeof sof;
    for (int c = 0; c < 2; c++) {
        *p++ = 0xff; *p++ = 0xc4; *p++ = 0; *p++ = 31; *p++ = (uint8_t)c;
        memcpy(p, DC_N[c], 16); memcpy(p + 16, DC_V, 12); p += 28;
        *p++ = 0xff; *p++ = 0xc4; *p++ = 0; *p++ = 181; *p++ = (uint8_t)(16 + c);
        memcpy(p, AC_N[c], 16); memcpy(p + 16, AC_V[c], 162); p += 178;
    }
    static const uint8_t SOS[] = { 0xff,0xda,0,12,3, 1,0, 2,0x11, 3,0x11, 0,63,0 };
    memcpy(p, SOS, sizeof SOS); p += sizeof SOS;
    return (size_t)(p - out);
}

/* a block's bits at most: 11 + 9 and 63 of 16 + 10, each byte perhaps doubled; six blocks */
size_t jpeg_sw_row_max(const jpeg_sw_t *j) { return (size_t)j->cols * 6u * 420u + 16u; }

/* ---- the transform (Arai, Agui, Nakajima), eight columns at a time ---- */
typedef float v8 __attribute__((vector_size(32)));
typedef int32_t i8v __attribute__((vector_size(32)));
static inline void dct(v8 v[8]) {
    const v8 a0 = v[0] + v[7], a7 = v[0] - v[7], a1 = v[1] + v[6], a6 = v[1] - v[6];
    const v8 a2 = v[2] + v[5], a5 = v[2] - v[5], a3 = v[3] + v[4], a4 = v[3] - v[4];
    const v8 b0 = a0 + a3, b3 = a0 - a3, b1 = a1 + a2, b2 = a1 - a2;
    v[0] = b0 + b1; v[4] = b0 - b1;
    const v8 z1 = (b2 + b3) * 0.707106781f;
    v[2] = b3 + z1; v[6] = b3 - z1;
    const v8 c0 = a4 + a5, c1 = a5 + a6, c2 = a6 + a7;
    const v8 z5 = (c0 - c2) * 0.382683433f, z2 = c0 * 0.541196100f + z5, z4 = c2 * 1.306562965f + z5, z3 = c1 * 0.707106781f;
    const v8 z11 = a7 + z3, z13 = a7 - z3;
    v[5] = z13 + z2; v[3] = z13 - z2; v[1] = z11 + z4; v[7] = z11 - z4;
}
static inline void turn(v8 v[8]) {
#define SH __builtin_shufflevector
    v8 a[8], b[8];
    for (int i = 0; i < 4; i++) {
        a[2 * i] = SH(v[2 * i], v[2 * i + 1], 0, 8, 2, 10, 4, 12, 6, 14);
        a[2 * i + 1] = SH(v[2 * i], v[2 * i + 1], 1, 9, 3, 11, 5, 13, 7, 15);
    }
    for (int i = 0; i < 8; i += 4) for (int k = 0; k < 2; k++) {
        b[i + k] = SH(a[i + k], a[i + k + 2], 0, 1, 8, 9, 4, 5, 12, 13);
        b[i + k + 2] = SH(a[i + k], a[i + k + 2], 2, 3, 10, 11, 6, 7, 14, 15);
    }
    for (int i = 0; i < 4; i++) {
        v[i] = SH(b[i], b[i + 4], 0, 1, 2, 3, 8, 9, 10, 11);
        v[i + 4] = SH(b[i], b[i + 4], 4, 5, 6, 7, 12, 13, 14, 15);
    }
#undef SH
}

/* ---- the bits ---- */
typedef struct { uint64_t v; int n; uint8_t *p; } bits_t;
static inline void bytes(bits_t *b) {                          /* all whole bytes of it */
    while (b->n >= 8) {
        const uint8_t c = (uint8_t)(b->v >> (b->n - 8));
        *b->p++ = c;
        if (c == 0xff) *b->p++ = 0;
        b->n -= 8;
    }
}
static inline void put(bits_t *b, unsigned code, int len) {
    b->v = b->v << len | code;
    b->n += len;
    if (b->n > 32) {                                           /* four at once unless one is 0xff */
        const uint32_t w = (uint32_t)(b->v >> (b->n - 32));
        if (!((w & ~(w + 0x01010101u)) & 0x80808080u)) {
            const uint32_t s = __builtin_bswap32(w);
            memcpy(b->p, &s, 4);
            b->p += 4; b->n -= 32;
        } else bytes(b);
    }
}

static inline int block(bits_t *b, const int16_t in[64], const float *div, int c, int dc) {
    v8 v[8];
    for (int i = 0; i < 8; i++) {
        typedef int16_t s8 __attribute__((vector_size(16)));
        s8 s;
        memcpy(&s, in + 8 * i, 16);
        v[i] = __builtin_convertvector(s, v8);
    }
    dct(v); turn(v); dct(v); turn(v);
    int16_t zz[64];
    uint64_t set = 0;
    int now = 0;
    for (int r = 0; r < 8; r++) {
        v8 d;
        memcpy(&d, div + 8 * r, 32);
        const i8v q = __builtin_convertvector(v[r] * d + 16384.5f, i8v) - 16384;
#if defined(__aarch64__)
        int32x4x2_t w;
        memcpy(&w, &q, 32);
        const uint16x8_t on = vcombine_u16(vmovn_u32(vtstq_s32(w.val[0], w.val[0])), vmovn_u32(vtstq_s32(w.val[1], w.val[1])));
        static const uint16_t BIT[8] = { 1, 2, 4, 8, 16, 32, 64, 128 };
        unsigned m = vaddvq_u16(vandq_u16(on, vld1q_u16(BIT)));
#else
        unsigned m = 0;
        for (int i = 0; i < 8; i++) m |= (unsigned)(q[i] != 0) << i;
#endif
        if (!r) { now = q[0]; m &= ~1u; }
        for (; m; m &= m - 1) {
            const int i = __builtin_ctz(m), z = ZZ[8 * r + i];
            const int32_t *qi = (const int32_t *)&q;
            const int x = qi[i];
            zz[z] = (int16_t)(x < -1023 ? -1023 : x > 1023 ? 1023 : x);
            set |= 1ull << z;
        }
    }
    const int diff = now - dc, mag = diff < 0 ? -diff : diff, len = mag ? 32 - __builtin_clz((unsigned)mag) : 0;
    put(b, (unsigned)g_dc[c][len].code << len | (unsigned)(diff < 0 ? diff + (1 << len) - 1 : diff), g_dc[c][len].len + len);
    int last = 0;
    for (; set; set &= set - 1) {
        const int k = __builtin_ctzll(set), x = zz[k], a = x < 0 ? -x : x, l = 32 - __builtin_clz((unsigned)a);
        int run = k - last - 1;
        for (; run > 15; run -= 16) put(b, g_ac[c][0xf0].code, g_ac[c][0xf0].len);
        const huff_t h = g_ac[c][run << 4 | l];
        put(b, (unsigned)h.code << l | (unsigned)(x < 0 ? x + (1 << l) - 1 : x), h.len + l);
        last = k;
    }
    if (last < 63) put(b, g_ac[c][0].code, g_ac[c][0].len);
    return now;
}

size_t jpeg_sw_row(const jpeg_sw_t *j, const uint8_t *y, const uint8_t *uv, int stride, int row, uint8_t *out) {
    bits_t b = { 0, 0, out };
    int dc[3] = { 0, 0, 0 };
    const uint8_t *yl[16], *cl[8];
    for (int i = 0; i < 16; i++) { const int l = 16 * row + i; yl[i] = y + (size_t)(l < j->h ? l : j->h - 1) * (size_t)stride; }
    for (int i = 0; i < 8; i++) { const int l = 8 * row + i; cl[i] = uv + (size_t)(l < j->h / 2 ? l : j->h / 2 - 1) * (size_t)stride; }
    int16_t s[64], t[64];
    for (int m = 0; m < j->cols; m++) {
        const int whole = 16 * (m + 1) <= j->w;
        for (int k = 0; k < 4; k++) {
            const int x = 16 * m + 8 * (k & 1);
            for (int r = 0; r < 8; r++) {
                const uint8_t *l = yl[r + 8 * (k >> 1)] + x;
                if (whole) for (int i = 0; i < 8; i++) s[8 * r + i] = (int16_t)(l[i] - 128);
                else for (int i = 0; i < 8; i++) s[8 * r + i] = (int16_t)(yl[r + 8 * (k >> 1)][x + i < j->w ? x + i : j->w - 1] - 128);
            }
            dc[0] = block(&b, s, j->div[0], 0, dc[0]);
        }
        for (int r = 0; r < 8; r++) {
            const uint8_t *l = cl[r] + 16 * m;
            if (whole) for (int i = 0; i < 8; i++) { s[8 * r + i] = (int16_t)(l[2 * i] - 128); t[8 * r + i] = (int16_t)(l[2 * i + 1] - 128); }
            else for (int i = 0; i < 8; i++) {
                const int x = 16 * m + 2 * i < j->w ? 2 * i : j->w - 2 - 16 * m;
                s[8 * r + i] = (int16_t)(l[x] - 128); t[8 * r + i] = (int16_t)(l[x + 1] - 128);
            }
        }
        dc[1] = block(&b, s, j->div[1], 1, dc[1]);
        dc[2] = block(&b, t, j->div[1], 1, dc[2]);
    }
    if (b.n & 7) put(&b, (1u << (8 - (b.n & 7))) - 1u, 8 - (b.n & 7));
    bytes(&b);
    *b.p++ = 0xff;
    *b.p++ = row + 1 < j->rows ? (uint8_t)(0xd0 + (row & 7)) : 0xd9;
    return (size_t)(b.p - out);
}

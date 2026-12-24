/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Fuzz target: the picture decoder with whatever cells the air may deliver. The picture's buffers are exactly as
 * large as the decoder is told, and the cells lie where the viewer has them: each row at its place in one buffer of
 * OFDM_MAX_STREAM bytes (picstream.h ps_init), which the decoder may read on into but never beyond.
 * clang -g -O1 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined -std=gnu11 -D_GNU_SOURCE -Iview -Igen test/fuzz/blocks.c view/ofdm_blocks.c view/ofdm_tables.c view/ofdm_conceal.c -lm -lpthread -o f && ./f -max_total_time=300 corpus/
 * (on arm64 add -march=armv8.2-a+fp16+dotprod, as the goggles build has) */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "ofdm_blocks.h"

int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n) {
    if (n < 4) return 0;
    const ofdm_mode_t *m = OFDM_MODES[d[0] % OFDM_NUM_MODES];
    const int flags = d[1];
    int first = d[2] % m->rows;
    const int gap = d[3];
    d += 4; n -= 4;
    const size_t rc = ofdm_mode_row_cells(m);
    const int stride = m->w;
    uint8_t *y = malloc((size_t)stride * (size_t)m->h), *uv = malloc((size_t)stride * (size_t)(m->h / 2));
    memset(y, 16, (size_t)stride * (size_t)m->h); memset(uv, 128, (size_t)stride * (size_t)(m->h / 2));
    ofdm_hide_t H, *h = NULL;
    if (flags & 1) {
        if (ofdm_hide_init(&H) == 0) { h = &H; H.soft = (flags >> 1) & 1; H.graded = (flags >> 2) & 1; H.hurry = (flags >> 3) & 1; }
    }
    uint8_t *const all = malloc(OFDM_MAX_STREAM);
    const int pics = 1 + ((flags >> 4) & 3);
    const size_t per = n / (size_t)pics;
    for (int p = 0; p < pics; p++) {
        if (h) ofdm_hide_mode(h, m);
        const uint8_t *q = d + (size_t)p * per;
        size_t left = per;
        for (int row = first; row < m->rows && left; row++) {
            if (h && gap && (row % 7) == (gap % 7)) {           /* a row that never came */
                ofdm_decode_row_nv12_hide(m, NULL, 0, row, row, y, uv, stride, h);
                continue;
            }
            const size_t k = left < rc ? left : rc;
            if (k < rc && !(flags & 0x40)) break;               /* short rows only when asked for */
            uint8_t *cells = all + (size_t)row * rc;
            memset(cells, 0, rc);
            memcpy(cells, q, k);
            ofdm_decode_row_nv12_hide(m, cells, k, row, row, y, uv, stride, h);
            q += k; left -= k;
        }
    }
    if (h) ofdm_hide_free(h);
    free(all); free(y); free(uv);
    return 0;
}

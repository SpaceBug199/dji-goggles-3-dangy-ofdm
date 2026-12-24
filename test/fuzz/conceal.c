/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Fuzz target: decoding with the glitch cleanup that flies by default ("Hide", view/ofdm_conceal.c) over several
 * pictures in a row, as picstream.h runs it: a row is decoded, then mended in place. Cells lie as the viewer has them.
 * clang -g -O1 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined -std=gnu11 -D_GNU_SOURCE -Iview -Igen test/fuzz/conceal.c view/ofdm_blocks.c view/ofdm_tables.c view/ofdm_conceal.c -lm -lpthread -o f && ./f -max_total_time=300 corpus/
 * (on arm64 add -march=armv8.2-a+fp16+dotprod, as the goggles build has) */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "ofdm_blocks.h"
#include "ofdm_conceal.h"

int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n) {
    if (n < 6) return 0;
    const ofdm_mode_t *m = OFDM_MODES[d[0] % OFDM_NUM_MODES];
    const int flags = d[1], kind = d[2] & 3, first = d[3] % m->rows, pics = 2 + (d[4] & 3);
    const uint8_t fill = d[5];
    d += 6; n -= 6;
    const size_t rc = ofdm_mode_row_cells(m);
    const int stride = m->w;
    const size_t ny = (size_t)stride * (size_t)m->h;
    uint8_t *y = malloc(ny), *uv = malloc(ny / 2), *all = malloc(OFDM_MAX_STREAM);
    memset(y, 16, ny); memset(uv, 128, ny / 2);
    ofdm_conceal_t C;
    ofdm_hide_t H, *h = NULL;
    if (ofdm_conceal_init(&C) != 0) { free(y); free(uv); free(all); return 0; }
    C.whole_rows = flags & 1; C.odd_rows = flags >> 1 & 1;
    if ((flags & 4) && ofdm_hide_init(&H) == 0) { h = &H; H.soft = 1; H.graded = flags >> 3 & 1; }
    const size_t per = n / (size_t)pics;
    uint64_t t = 1000000u;
    for (int p = 0; p < pics; p++) {
        t += (flags & 0x10) && p == 2 ? 400000u : 16667u;      /* or pictures were missed in between */
        ofdm_conceal_begin(&C, m, kind, t);
        if (h) ofdm_hide_mode(h, m);
        const uint8_t *q = d + (size_t)p * per;
        size_t left = per;
        for (int row = 0; row < m->rows; row++) {
            uint8_t *cells = all + (size_t)row * rc;
            size_t k = rc;
            if (row < first || !left) {
                memset(cells, (flags & 0x20) ? fill : (fill & 15), rc);    /* the rest of the picture: plain, or all doubted */
            } else {
                k = left < rc ? left : rc;
                memset(cells, 0, rc);
                memcpy(cells, q, k);
                q += k; left -= k;
                if (!(flags & 0x40)) k = rc;                    /* cut short only when asked for */
            }
            ofdm_decode_row_nv12_hide(m, cells, k, row, row, y, uv, stride, h);
            ofdm_conceal_row(&C, cells, k, row, y + (size_t)(8 * row) * (size_t)stride, uv + (size_t)(4 * row) * (size_t)stride, stride);
        }
    }
    if (h) ofdm_hide_free(h);
    ofdm_conceal_free(&C);
    free(all); free(y); free(uv);
    return 0;
}

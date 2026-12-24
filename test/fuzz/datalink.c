/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Fuzz target: the OSD's data link, at three depths: packet bytes, decoded bits, and the carriers themselves.
 * clang -g -O1 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined -std=gnu11 -D_GNU_SOURCE -Iview -Igen test/fuzz/datalink.c view/ofdm_tables.c -lm -o f && ./f -max_total_time=300 corpus/
 * (on arm64 add -march=armv8.2-a+fp16+dotprod, as the goggles build has) */
#include "../../view/ofdm_datalink.c"

int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n) {
    static ofdm_datalink_t dl;
    if (n < 2) return 0;
    ofdm_datalink_init(&dl);
    const int how = d[0] % 3;
    d++; n--;
    if (how == 0) {
        for (size_t i = 0; i < n; i++) dl_byte(&dl, d[i]);
    } else if (how == 1) {
        for (size_t i = 0; i < n; i++) for (int b = 0; b < 8; b++) dl_bit(&dl, (uint8_t)((d[i] >> b) & 1));
    } else {
        for (size_t i = 0; i + 6 <= n; i += 6) {
            ofdm_cf_t c[3];
            memset(c, 0, sizeof c);
            float *f = (float *)c;
            for (int k = 0; k < 6; k++) f[k] = (float)(int8_t)d[i + k] / 24.0f;
            ofdm_datalink_push(&dl, c);
        }
    }
    volatile unsigned sum = 0;                                  /* what the viewer reads afterwards */
    if (dl.osd.cols < 0 || dl.osd.cols > OFDM_OSD_COLS || dl.osd.rows < 0 || dl.osd.rows > OFDM_OSD_ROWS) __builtin_trap();
    for (int r = 0; r < dl.osd.rows; r++) for (int c = 0; c < dl.osd.cols; c++) { if (dl.osd.cell[r][c] > 511) __builtin_trap(); sum += dl.osd.cell[r][c]; }
    return 0;
}

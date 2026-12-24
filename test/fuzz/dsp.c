/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Fuzz target: the host's half of the DSP engine (view/ofdm_rx_dsp.c), fed the symbols the radio chip sends over USB.
 * A valid stream of pictures is made as test/dsp_symbols_test.c makes it, and the input decides what goes wrong with it
 * and where: symbols skipped, repeated, renumbered, with wrong pilot phase, flags, error, power, data link or doubts,
 * and settings changed in mid-stream. Whatever comes out is read to its end, as the viewer would.
 * clang -g -O1 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined -std=gnu11 -D_GNU_SOURCE -Iview -Igen test/fuzz/dsp.c view/ofdm_datalink.c view/ofdm_tables.c view/ofdm_blocks.c -lm -lpthread -o f && ./f -max_total_time=300 corpus/
 * (on arm64 add -march=armv8.2-a+fp16+dotprod, as the goggles build has) */
#include "../../view/ofdm_rx_dsp.c"

static uint32_t rnd = 1;
static uint32_t rn(void) { rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5; return rnd; }
static volatile unsigned g_sum;

static void on_frame(void *ctx, const uint8_t *c, size_t n, const ofdm_mode_t *m) {
    (void)ctx;
    if (!m || n > OFDM_MAX_STREAM) __builtin_trap();
    unsigned s = 0;
    for (size_t i = 0; i < n; i++) s += c[i];
    g_sum += s;
}
static void on_row(void *ctx, int row, const uint8_t *c, size_t n, const ofdm_mode_t *m) {
    (void)ctx;
    if (row < -1) __builtin_trap();
    if (row < 0) return;
    if (!m || row >= m->rows || n > ofdm_mode_row_cells(m)) __builtin_trap();
    unsigned s = 0;
    for (size_t i = 0; i < n; i++) s += c[i];
    g_sum += s;
}

enum { K_SKIP, K_HIDDEN, K_TWICE, K_PH, K_FLAGS, K_EVM, K_INNER, K_JUMP, K_POWER, K_LINK, K_NIB, K_SET, KINDS };
#define EVENTS 48

int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n) {
    static const int LEN[4] = { 426, 852, 284, 268 }, FROM[4] = { 17, 34, 38, 38 }, EVERY[4] = { 7, 4, 11, 3 };
    static const float POWER[8] = { 0.0f, -1.0f, 1e30f, 1e-30f, __builtin_inff(), -__builtin_inff(), __builtin_nanf(""), 1.0f };
    if (n < 8) return 0;
    rnd = 1u + d[0] + 256u * d[1];
    const int which = d[2] & 3, pics = 2 + (d[2] >> 2 & 3), use_rows = d[2] >> 4 & 1, narrow = d[2] >> 5 & 1;
    const int len0 = LEN[which], from = FROM[which], every = EVERY[which];
    ofdm_frontend_t *fe = ofdm_dsp_create(narrow ? OFDM_BAND_NARROW : OFDM_BAND_WIDE);
    if (!fe) return 0;
    ofdm_dsp_set_doubt(fe, d[3] % 6);
    ofdm_dsp_set_fly_keep(fe, d[4] & 1);
    ofdm_dsp_set_upstream(fe, d[4] >> 1 & 1);
    ofdm_dsp_set_carrier_marks(fe, d[4] >> 2 & 1);
    ofdm_dsp_set_mode(fe, d[4] >> 3 & 3);
    if (use_rows) ofdm_dsp_set_row_cb(fe, on_row, NULL);
    const uint8_t *ev = d + 8;
    const int n_ev = (int)((n - 8) / 5) < EVENTS ? (int)((n - 8) / 5) : EVENTS;
    const int total = pics * (len0 + 1);
    static uint8_t nib[448], code[896], doubt[S2_DOUBT_BYTES];
    int left[KINDS] = { 0 }, arg_a[KINDS] = { 0 }, arg_b[KINDS] = { 0 };
    int16_t dl[6] = { 0 };
    uint32_t idx = d[5] & 1 ? 0xfffffe00u : 0u;                 /* also across the wrap of the radio's count */
    int ph = 0, t = 0;
    for (int p = 0; p < pics; p++) {
        const int len = len0 + (p % every == every - 1);
        for (int k = 0; k < len; k++, idx++, ph = (ph + 3) & 3, t++) {
            for (int e = 0; e < n_ev; e++) {
                const uint8_t *q = ev + 5 * e;
                if ((q[0] | q[1] << 8) % total != t) continue;
                const int kind = q[2] % KINDS;
                left[kind] = 1 + (q[3] & 63); arg_a[kind] = q[3]; arg_b[kind] = q[4];
                if (kind == K_SET) {
                    ofdm_dsp_set_mode(fe, q[3] & 3);
                    ofdm_dsp_set_doubt(fe, q[4] % 6);
                    ofdm_dsp_set_fly_keep(fe, q[3] >> 2 & 1);
                    ofdm_dsp_came(fe, (uint64_t)t * 39u);
                }
                if (kind == K_JUMP) {
                    const uint32_t by = (uint32_t)q[3] << ((q[4] & 3) * 8);
                    idx = q[4] & 4 ? idx - by : idx + by;
                }
            }
            const int pic = k >= from;
            for (int i = 0; i < OFDM_EQ_NB; i++) code[i] = rn() & 15;
            if (!pic && k != 2) {
                for (int i = 0; i < OFDM_EQ_NB; i++) code[i] = (uint8_t)(4 | (code[i] & 2) | g_seq[k == 3 ? SEQ_SYNC : SEQ_FILL][i]);
            }
            if (left[K_NIB] > 0) { left[K_NIB]--; memset(code, arg_b[K_NIB] & 1 ? arg_a[K_NIB] & 15 : (int)(rn() & 15), sizeof code); }
            for (int i = 0; i < 448; i++) nib[i] = (uint8_t)(code[2 * i] | code[2 * i + 1] << 4);
            if (left[K_SKIP] > 0) { left[K_SKIP]--; continue; }
            if (left[K_HIDDEN] > 0) { left[K_HIDDEN]--; idx--; continue; }
            int told = ph;
            uint8_t flags = 0x13;
            uint16_t evm = 300, inner = 8192;
            float power = 1.0f;
            if (left[K_PH] > 0) { left[K_PH]--; told = (ph + 1 + (arg_b[K_PH] & 255)) & 255; }
            if (left[K_FLAGS] > 0) { left[K_FLAGS]--; flags = (uint8_t)arg_b[K_FLAGS]; }
            if (left[K_EVM] > 0) { left[K_EVM]--; evm = (uint16_t)(arg_a[K_EVM] << 8 | arg_b[K_EVM]); }
            if (left[K_INNER] > 0) { left[K_INNER]--; inner = (uint16_t)(arg_a[K_INNER] << 8 | arg_b[K_INNER]); }
            if (left[K_POWER] > 0) { left[K_POWER]--; power = POWER[arg_b[K_POWER] & 7]; }
            if (left[K_LINK] > 0) {
                left[K_LINK]--;
                for (int i = 0; i < 6; i++) dl[i] = (int16_t)((rn() & 1 ? 1 : -1) * (arg_b[K_LINK] & 1 ? 32767 : 4096 + (int)(rn() % 2000) - 1000));
            } else {
                for (int i = 0; i < 6; i++) dl[i] = (int16_t)(rn() & 1 ? 4096 : -4096);
            }
            for (int i = 0; i < S2_DOUBT_BYTES; i++) doubt[i] = (uint8_t)rn() & (uint8_t)rn();
            const int twice = left[K_TWICE] > 0;
            if (twice) left[K_TWICE]--;
            for (int r = 0; r <= twice; r++)
                ofdm_dsp_push_doubts(fe, idx, (uint8_t)told, flags, inner, evm, power, dl, nib, d[5] & 2 ? doubt : NULL, on_frame, NULL);
        }
    }
    ofdm_status_t st;
    ofdm_dsp_count_t c;
    ofdm_dsp_status(fe, &st);
    ofdm_dsp_count(fe, &c);
    const ofdm_osd_t *o = ofdm_dsp_osd(fe);
    if (o && (o->cols < 0 || o->cols > OFDM_OSD_COLS || o->rows < 0 || o->rows > OFDM_OSD_ROWS)) __builtin_trap();
    uint32_t looks, found;
    (void)ofdm_dsp_bad_carriers(fe, &looks, &found);
    ofdm_dsp_destroy(fe);
    return 0;
}

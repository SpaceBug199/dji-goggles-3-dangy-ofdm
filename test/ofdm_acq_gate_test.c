/* SPDX-License-Identifier: GPL-2.0-or-later */
/* cc -Wall -Wextra -std=gnu11 -o t test/ofdm_acq_gate_test.c && ./t */
#include "../view/ofdm_acq_gate.h"

int main(void) {
    if (ofdm_frontend_acq_accept(0.19f, 0.16f)) return 1;
    if (ofdm_frontend_acq_accept(0.46f, 0.16f)) return 1;
    if (ofdm_frontend_acq_accept(0.54f, 0.44f)) return 1;
    if (!ofdm_frontend_acq_accept(0.78f, 0.16f)) return 1;
    if (!ofdm_frontend_acq_accept(0.55f, 0.449f)) return 1;
    if (ofdm_frontend_acq_accept(0.78f, 0.45f)) return 1;
    return 0;
}

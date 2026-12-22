/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef OFDM_ACQ_GATE_H
#define OFDM_ACQ_GATE_H

static inline int ofdm_frontend_acq_accept(float pilot_coherence, float hole_ratio) {
    return pilot_coherence >= 0.55f && hole_ratio < 0.45f;
}

#endif

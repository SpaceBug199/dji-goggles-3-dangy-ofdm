/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef OPENOFDM_S2_GATE_H
#define OPENOFDM_S2_GATE_H

#include "tg_contract.h"
#include "../gen/tg_open_ofdm_contract.h"

/* The menu's DSP engines are for the Goggles 3: the 2-antenna one steers DJI's L1C by G3 addresses. The N3 runs the
 * 4-antenna engine only as a test (test.txt s2_live, view.c), which does not go through this gate. */
#if TG_TUNE_LAYOUT == 2
#define OPENOFDM_G3_S2_ENGINE_SUPPORTED 0
#else
#define OPENOFDM_G3_S2_ENGINE_SUPPORTED TG_CAPS_S2
#endif

#endif

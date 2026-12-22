/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef OPENOFDM_S2_GATE_H
#define OPENOFDM_S2_GATE_H

#include "tg_contract.h"
#include "../gen/tg_open_ofdm_contract.h"

/* The standalone S2 images still use G3-specific L1C addresses and tuning. */
#if TG_TUNE_LAYOUT == 2
#define OPENOFDM_G3_S2_ENGINE_SUPPORTED 0
#else
#define OPENOFDM_G3_S2_ENGINE_SUPPORTED TG_CAPS_S2
#endif

#endif

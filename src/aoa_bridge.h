/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef OFDM_AOA_BRIDGE_H
#define OFDM_AOA_BRIDGE_H
#include "tg.h"
/* The IQ stream to a phone over a plain USB-C cable (Android Open Accessory), with dev.conf usb_aoa=1: see aoa_bridge.c */
void ofdm_aoa_start(const tg_host *h, const char *data_dir);
#endif

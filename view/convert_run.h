/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* convert_run.h: "open_ofdm_view convert": one recording to a video, with the guards, one at a time, its state in a file.
 *
 *   convert [--last | --file OFDM_0006.cells] [--dir DIR] [--backend auto|h264|jpeg|ienc] [--quality N] [--threads N]
 *           [--no-osd] [--hide 0|1|2]
 *
 * Its state is <run>/convert.state, lines key=value: state=run|wait|done|stopped|failed, percent, left (seconds, -1 not
 * known), kind=MP4|MOV, file, why. The picture as the settings have it (OSD, its font, Hide). */
#ifndef OFDM_CONVERT_RUN_H
#define OFDM_CONVERT_RUN_H
#define CONVERT_STATE "convert.state"
#define CONVERT_LOCK  "convert.lock"
int convert_main(int argc, char **argv);
#endif

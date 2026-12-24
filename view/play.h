/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* play.h: "open_ofdm_view play": a lossless recording (.cells) on the goggles' panel, as it was received, with its OSD.
 *
 *   play --number 6 [--dir DIR] [--no-osd] [--hide 0|1|2]
 *
 * Nothing has to be converted: the cells are decoded as the receiver does it. The picture is ours, on the video plane; the
 * controls are the bar of src/recordings.c ("recordings --bar"), a popup of core.display above it, started from here with
 * a pipe each way. When the video is left, "recordings --at 6" takes this process' place.
 *
 * Bar to player, a line each:   pause | seek <ms> | by <ms> | frame <-1|1> | speed <percent> | quit
 * Player to bar:                at <ms> <all ms> <paused> <speed> <ended>
 *
 * And "open_ofdm_view thumbs [--dir DIR]": small pictures for the list. On stdin "<number> <permille>\n", for each on stdout a
 * thumb_t and w * h uint32_t (0xffRRGGBB); ok = 0 and no pixels where there is none. Ends with its stdin. */
#ifndef OFDM_PLAY_H
#define OFDM_PLAY_H
#include <stdint.h>

#define THUMB_W 480                     /* 16:9, whatever the camera sent */
#define THUMB_H 270
#define THUMB_MAGIC 0x424d5448u
typedef struct { uint32_t magic; int32_t number, permille, ok, w, h, ms; } thumb_t;      /* ms: how long the recording is */

int play_main(int argc, char **argv);
int thumbs_main(int argc, char **argv);
#endif

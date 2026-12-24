/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* cells_list.h: the lossless recordings on the card, newest first, and the names of their videos. */
#ifndef OFDM_CELLS_LIST_H
#define OFDM_CELLS_LIST_H
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CELLS_CARD   "/mnt/media_rw/sdcard0"
#define CELLS_FOLDER CELLS_CARD "/OpenOFDM"
/* what the goggles lend a computer over USB: the card's device, empty when nothing */
#define CELLS_USB_LUN "/sys/kernel/config/usb_gadget/g1/functions/mass_storage.0/lun.0/file"
#define CELLS_PARTS  20                 /* of one recording, 3.9 GB each */

typedef struct {
    int      number;                    /* OFDM_0006.cells, OFDM_0006_2.cells ...: 6 */
    int      parts;                     /* that follow each other without a gap */
    uint64_t bytes;
    int      video;                     /* 1: there is an MP4 of it, 2: a MOV */
} cells_item_t;

static inline void cells_part_name(char *out, size_t n, const char *dir, int number, int part) {
    if (part > 1) snprintf(out, n, "%s/OFDM_%04d_%d.cells", dir, number, part);
    else snprintf(out, n, "%s/OFDM_%04d.cells", dir, number);
}
/* The number of the file "OFDM_0006.cells", else -1 */
static inline int cells_number(const char *name) {
    char *end;
    if (strncmp(name, "OFDM_", 5) || name[5] < '0' || name[5] > '9') return -1;
    const long k = strtol(name + 5, &end, 10);
    return strcmp(end, ".cells") || k > 99999999 ? -1 : (int)k;
}
static inline int cells_newer(const void *a, const void *b) {     /* by number: the goggles' clock is not always set */
    const int x = ((const cells_item_t *)a)->number, y = ((const cells_item_t *)b)->number;
    return (x < y) - (x > y);
}
/* The newest max of them; how many */
static inline int cells_list(const char *dir, cells_item_t *it, int max) {
    DIR *d = opendir(dir);
    int n = 0;
    if (!d || max < 1) { if (d) closedir(d); return 0; }
    for (struct dirent *e; (e = readdir(d));) {
        const int k = cells_number(e->d_name);
        if (k < 0) continue;
        int at = n;
        if (n == max) {                                        /* instead of the oldest */
            at = 0;
            for (int i = 1; i < n; i++) if (it[i].number < it[at].number) at = i;
            if (it[at].number > k) continue;
        } else n++;
        it[at] = (cells_item_t){ .number = k };
    }
    closedir(d);
    qsort(it, (size_t)n, sizeof *it, cells_newer);
    for (int i = 0; i < n; i++) {
        char p[400];
        struct stat s;
        for (int k = 1; k <= CELLS_PARTS; k++) {
            cells_part_name(p, sizeof p, dir, it[i].number, k);
            if (stat(p, &s) < 0) break;
            it[i].parts = k; it[i].bytes += (uint64_t)s.st_size;
        }
        for (int v = 1; v <= 2 && !it[i].video; v++) {
            snprintf(p, sizeof p, "%s/OFDM_%04d.%s", dir, it[i].number, v == 1 ? "mp4" : "mov");
            if (access(p, F_OK) == 0) it[i].video = v;
        }
    }
    return n;
}
#endif

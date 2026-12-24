/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* osd_card — the fonts' folder on the SD card, for the viewer (osd_skin.c) and the settings page (../osd_page.c) */
#ifndef OFDM_OSD_CARD_H
#define OFDM_OSD_CARD_H
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include "osd_font_file.h"

#define OSD_CARD  "/mnt/media_rw/sdcard0"
#define OSD_FONTS "OpenOFDM/fonts"

/* The card's folder, not the empty directory that stays when it is not mounted: as cells_rec.c's */
static inline int osd_card_there(const char *card) {
    struct stat a, b;
    char up[220];
    snprintf(up, sizeof up, "%s/..", card);
    return stat(card, &a) == 0 && stat(up, &b) == 0 && a.st_dev != b.st_dev;
}

/* A whole file, opened no longer than it takes: an open one would keep the card from being lent to a computer. NULL: errno */
static inline uint8_t *osd_read_whole(const char *path, size_t *n) {
    struct stat st;
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return NULL;
    uint8_t *b = NULL;
    if (fstat(fd, &st) == 0) {
        if (!S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > (off_t)OSD_FILE_MAX) errno = EFBIG;
        else b = (uint8_t *)malloc((size_t)st.st_size);
    }
    size_t at = 0;
    while (b && at < (size_t)st.st_size) {
        const ssize_t r = read(fd, b + at, (size_t)st.st_size - at);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { if (!r) errno = EIO; free(b); b = NULL; break; }
        at += (size_t)r;
    }
    const int e = errno;
    close(fd);
    errno = e;
    *n = at;
    return b;
}
#endif /* OFDM_OSD_CARD_H */

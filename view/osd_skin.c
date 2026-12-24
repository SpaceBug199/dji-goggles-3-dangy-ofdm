/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "osd_skin.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

#define CARD     "/mnt/media_rw/sdcard0"
#define FONTS    "OpenOFDM/fonts"
#define LOOK_MS  100u
#define CONF_EVERY 10u                  /* looks: osd.conf once a second */
#define FC_WAIT  20u                    /* looks: so long the VTX has to name the flight controller (it does so with each picture) */
#define CARD_EVERY 20u                  /* looks: a font that is not there is looked for again every 2 s */

static const osd_skin_t k_plain = { .look = { .size = OSD_SIZE_FULL, .bright = 100, .outline = 1 } };   /* OSD_LOOK_DEFAULT, the plain letters */

static struct {
    int               started;
    char              conf[300];
    const char       *card;             /* host tests put theirs */
    int               chars;            /* atomic, as all below */
    uint64_t          size;             /* w, h, cols, rows; 16 bits each; 0: no OSD yet */
    uint32_t          fc;
    const osd_skin_t *ready, *held;
} S = { .card = CARD, .ready = &k_plain, .held = &k_plain };

const osd_skin_t *osd_skin_hold(int w, int h, const ofdm_osd_t *o) {
    if (o->cols > 0 && o->rows > 0) {
        __atomic_store_n(&S.size, (uint64_t)w << 48 | (uint64_t)h << 32 | (uint64_t)o->cols << 16 | (uint64_t)o->rows, __ATOMIC_RELAXED);
        __atomic_store_n(&S.fc, osd_fc_of(o->status, o->have_status), __ATOMIC_RELAXED);
    }
    for (;;) {                          /* held first, then a second look: what is held is not freed (hand_over) */
        const osd_skin_t *k = __atomic_load_n(&S.ready, __ATOMIC_SEQ_CST);
        __atomic_store_n(&S.held, k, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&S.ready, __ATOMIC_SEQ_CST) == k) return k;
    }
}

void osd_skin_chars(int chars) { __atomic_store_n(&S.chars, chars, __ATOMIC_RELAXED); }

/* ---- the thread beside the picture ---- */
typedef struct {
    unsigned    n;                      /* looks */
    char        conf[OSD_CONF_MAX];
    osd_look_t  look;
    uint32_t    fc, fc_seen;            /* one look's name could be a broken packet's: taken when seen twice */
    osd_src_t   file;                   /* the font of the card; stays when the card goes */
    char        file_is[OSD_NAME_MAX];  /* its name */
    char        want[OSD_NAME_MAX + 8]; /* font= and flight controller that was looked for */
    int         told;                   /* that there is none */
    unsigned    unnamed;                /* looks with an OSD and no flight controller's name */
    /* what the skin that was handed over last was made of */
    int         made, chars;
    uint64_t    size;
    osd_look_t  made_look;
    int         made_fc_bf, made_file;
    int         file_gen;               /* counts the fonts read */
    osd_skin_t *old;                    /* handed over before, the picture's thread may still have it */
} osd_worker_t;

/* The card's folder, not the empty directory that stays when it is not mounted: as cells_rec.c's */
static int card_there(const char *card) {
    struct stat a, b;
    char up[220];
    snprintf(up, sizeof up, "%s/..", card);
    return stat(card, &a) == 0 && stat(up, &b) == 0 && a.st_dev != b.st_dev;
}
static int (*g_card_there)(const char *) = card_there;     /* host tests put theirs */

/* A whole file, opened no longer than it takes: an open one would keep the card from being lent to a computer. NULL: errno */
static uint8_t *read_whole(const char *path, size_t *n) {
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

/* The font for this flight controller off the card, if there is one, into k->file. Another flight controller's goes */
static void font_look(osd_worker_t *k) {
    char want[sizeof k->want], names[OSD_FONT_TRIES][OSD_NAME_MAX];
    snprintf(want, sizeof want, "%s/%08x", k->look.font, k->fc);
    if (strcmp(want, k->want)) {
        snprintf(k->want, sizeof k->want, "%s", want);
        k->told = 0;
        if (k->file.lum) { osd_src_free(&k->file); k->file_is[0] = 0; k->file_gen++; }
    } else if (k->file.lum || k->n % CARD_EVERY) {
        return;
    }
    if (!g_card_there(S.card)) return;
    const int tries = osd_font_names(k->fc, k->look.font, names);
    for (int i = 0; i < tries; i++) {
        char path[300];
        const char *why = NULL;
        size_t n = 0;
        snprintf(path, sizeof path, "%s/%s/%s", S.card, FONTS, names[i]);
        uint8_t *b = read_whole(path, &n);
        if (!b) {
            if (errno != ENOENT && !k->told) fprintf(stderr, "open_ofdm: OSD font %s: %s\n", names[i], strerror(errno));
            continue;
        }
        const int bad = osd_bmp_parse(b, n, &k->file, &why);
        free(b);
        if (bad) {
            if (!k->told) fprintf(stderr, "open_ofdm: OSD font %s not used: %s\n", names[i], why);
            continue;
        }
        snprintf(k->file_is, sizeof k->file_is, "%s", names[i]);
        k->file_gen++;
        fprintf(stderr, "open_ofdm: OSD font %s: %d characters of %dx%d\n", names[i], k->file.n, k->file.gw, k->file.gh);
        return;
    }
    if (!k->told) fprintf(stderr, "open_ofdm: no OSD font for this flight controller in %s/: the built-in one\n", FONTS);
    k->told = 1;
}

static void skin_free(osd_skin_t *k) { if (k) { osd_sheet_free(&k->sheet); free(k); } }

/* The old one is freed at a later look, once the picture's thread has taken another */
static void hand_over(osd_worker_t *k, osd_skin_t *fresh) {
    const osd_skin_t *was = __atomic_exchange_n(&S.ready, fresh, __ATOMIC_SEQ_CST);
    if (was != &k_plain) k->old = (osd_skin_t *)(uintptr_t)was;
}

static void look_once(osd_worker_t *k) {
    if (!k->n) k->look = OSD_LOOK_DEFAULT;
    if (k->n % CONF_EVERY == 0 && S.conf[0]) {
        size_t n = 0;
        uint8_t *b = read_whole(S.conf, &n);
        memset(k->conf, 0, sizeof k->conf);
        if (b) memcpy(k->conf, b, n < sizeof k->conf - 1 ? n : sizeof k->conf - 1);
        free(b);
        osd_look_read(&k->look, k->conf);
    }
    const int chars = __atomic_load_n(&S.chars, __ATOMIC_RELAXED);
    const uint64_t size = __atomic_load_n(&S.size, __ATOMIC_RELAXED);
    const uint32_t fc = __atomic_load_n(&S.fc, __ATOMIC_RELAXED);
    if (fc && fc == k->fc_seen) k->fc = fc;                     /* (one that is not named any more is still the same) */
    k->fc_seen = fc;
    if (chars == OSD_FONT_FILE && size && (k->fc || ++k->unnamed > FC_WAIT)) font_look(k);
    else if (chars != OSD_FONT_FILE && k->file.lum) { osd_src_free(&k->file); k->want[0] = 0; k->file_gen++; }
    k->n++;

    if (k->old) {
        if (__atomic_load_n(&S.held, __ATOMIC_SEQ_CST) == k->old) return;     /* no picture since: later */
        skin_free(k->old);
        k->old = NULL;
    }
    const int bf = osd_fc_bf(k->fc);
    if (k->made && chars == k->chars && size == k->size && bf == k->made_fc_bf && k->file_gen == k->made_file &&
        !memcmp(&k->look, &k->made_look, sizeof k->look)) return;
    osd_skin_t *fresh = (osd_skin_t *)calloc(1, sizeof *fresh);
    if (!fresh) return;
    fresh->look = k->look;
    fresh->chars = chars;
    if (chars && size) {
        const osd_geom_t g = osd_geom((int)(size >> 48), (int)(size >> 32 & 0xffff), (int)(size >> 16 & 0xffff), (int)(size & 0xffff), &k->look);
        osd_src_t own = { 0 };
        const osd_src_t *src = k->file.lum ? &k->file : osd_src_builtin(&own, !bf) == 0 ? &own : NULL;
        if (src && osd_sheet_make(&fresh->sheet, src, g.cw, g.ch, osd_luma(&k->look), k->look.outline) < 0)
            fprintf(stderr, "open_ofdm: OSD characters of %dx%d cannot be made: the plain letters\n", g.cw, g.ch);
        osd_src_free(&own);
    }
    k->made = 1; k->chars = chars; k->size = size; k->made_fc_bf = bf; k->made_file = k->file_gen;
    k->made_look = k->look;
    hand_over(k, fresh);
}

static void *skin_fn(void *arg) {
    static osd_worker_t k;
    (void)arg;
#ifdef __linux__
    pthread_setname_np(pthread_self(), "oo_osd");
#endif
    const struct sched_param sp = { 0 };
    pthread_setschedparam(pthread_self(), SCHED_OTHER, &sp);
#ifdef __linux__
    setpriority(PRIO_PROCESS, 0, 10);
#endif
    for (;;) { look_once(&k); usleep(LOOK_MS * 1000u); }
    return NULL;
}

void osd_skin_start(const char *data_dir) {
    if (S.started) return;
    S.started = 1;
    if (data_dir && *data_dir) snprintf(S.conf, sizeof S.conf, "%s/%s", data_dir, OSD_CONF_FILE);
    pthread_t th;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);  /* a card can hang: nobody waits for this thread */
    if (pthread_create(&th, &a, skin_fn, NULL)) fprintf(stderr, "open_ofdm: no thread for the OSD's font: the plain letters\n");
    pthread_attr_destroy(&a);
}

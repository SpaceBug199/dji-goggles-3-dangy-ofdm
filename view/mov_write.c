/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "mov_write.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BUF (1u << 20)                  /* written at a time */

static int put_fd(int fd, const uint8_t *p, size_t n) {
    while (n) {
        const ssize_t r = write(fd, p, n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { if (!r) errno = ENOSPC; return -1; }
        p += r; n -= (size_t)r;
    }
    return 0;
}
static int flush(mov_t *m) {
    if (m->error) { errno = m->error; return -1; }
    if (m->fill && put_fd(m->fd, m->buf, m->fill) < 0) { m->error = errno ? errno : EIO; return -1; }
    m->fill = 0;
    return 0;
}
static int put(mov_t *m, const uint8_t *p, size_t n) {
    while (n) {
        const size_t k = n < BUF - m->fill ? n : BUF - m->fill;
        memcpy(m->buf + m->fill, p, k);
        m->fill += k; m->pos += k; p += k; n -= k;
        if (m->fill == BUF && flush(m) < 0) return -1;
    }
    return 0;
}

/* ---- boxes, in memory ---- */
typedef struct { uint8_t *p; size_t n, room; int bad; } box_t;
static uint8_t *more(box_t *b, size_t n) {
    if (b->bad) return NULL;
    if (b->n + n > b->room) {
        size_t room = b->room ? b->room : 4096;
        while (room < b->n + n) room *= 2;
        uint8_t *q = realloc(b->p, room);
        if (!q) { b->bad = 1; return NULL; }
        b->p = q; b->room = room;
    }
    b->n += n;
    return b->p + b->n - n;
}
static void be(uint8_t *p, uint64_t v, int bytes) { for (int i = 0; i < bytes; i++) p[i] = (uint8_t)(v >> (8 * (bytes - 1 - i))); }
static void num(box_t *b, uint64_t v, int bytes) { uint8_t *p = more(b, (size_t)bytes); if (p) be(p, v, bytes); }
static void raw(box_t *b, const void *d, size_t n) { uint8_t *p = more(b, n); if (p) memcpy(p, d, n); }
static void zero(box_t *b, size_t n) { uint8_t *p = more(b, n); if (p) memset(p, 0, n); }
static size_t open_box(box_t *b, const char *type) { const size_t at = b->n; num(b, 0, 4); raw(b, type, 4); return at; }
static size_t open_full(box_t *b, const char *type, uint32_t flags) { const size_t at = open_box(b, type); num(b, flags, 4); return at; }
static void close_box(box_t *b, size_t at) { if (!b->bad) be(b->p + at, b->n - at, 4); }
static void matrix(box_t *b) { static const uint32_t M[9] = { 0x10000, 0, 0, 0, 0x10000, 0, 0, 0, 0x40000000 }; for (int i = 0; i < 9; i++) num(b, M[i], 4); }

/* ---- H.264 with start codes ---- */
/* The next NAL unit from *at on: its place and length; 0 none */
static int nal(const uint8_t *p, size_t n, size_t *at, const uint8_t **u, size_t *len) {
    size_t i = *at;
    while (i + 3 <= n && !(p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 1)) i++;
    if (i + 3 >= n) return 0;
    const size_t from = i + 3;
    size_t to = from;
    while (to < n && !(to + 3 <= n && p[to] == 0 && p[to + 1] == 0 && p[to + 2] <= 1)) to++;
    *at = to;
    while (to > from && p[to - 1] == 0) to--;                  /* trailing zeros */
    *u = p + from; *len = to - from;
    return 1;
}
int mov_avc_key(const uint8_t *p, size_t n) {
    const uint8_t *u;
    size_t at = 0, len;
    while (nal(p, n, &at, &u, &len)) {
        if (len && (u[0] & 31) == 5) return 1;
        if (len && (u[0] & 31) == 1) return 0;
    }
    return -1;
}
/* 0 kept (or the same as before), -1: another one: this file cannot hold both */
static int keep(uint8_t *to, uint32_t *n, const uint8_t *u, size_t len) {
    if (*n) return *n == len && !memcmp(to, u, len) ? 0 : -1;
    if (len > MOV_PS_MAX) return -1;
    memcpy(to, u, len);
    *n = (uint32_t)len;
    return 0;
}

/* ---- */
int mov_begin(mov_t *m, const char *path, int codec, int w, int h, uint32_t rate_1000) {
    memset(m, 0, sizeof *m);
    m->fd = -1;
    m->codec = codec; m->w = w; m->h = h; m->rate_1000 = rate_1000;
    if (!rate_1000 || w < 2 || h < 2 || w > 65535 || h > 65535) { errno = EINVAL; return -1; }
    if (!(m->buf = malloc(BUF))) return -1;
    if ((m->fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644)) < 0) { free(m->buf); m->buf = NULL; return -1; }
    box_t b = { 0 };
    const size_t f = open_box(&b, "ftyp");
    if (codec == MOV_AVC) { raw(&b, "isom", 4); num(&b, 0x200, 4); raw(&b, "isomiso2avc1mp41", 16); }
    else { raw(&b, "qt  ", 4); num(&b, 0x200, 4); raw(&b, "qt  ", 4); }
    close_box(&b, f);
    num(&b, 1, 4); raw(&b, "mdat", 4); num(&b, 0, 8);          /* its size is written at the end */
    const int r = b.bad ? -1 : put(m, b.p, b.n);
    free(b.p);
    if (r < 0) mov_drop(m);
    return r;
}

void mov_sets(mov_t *m, const mov_t *last) {
    memcpy(m->sps, last->sps, sizeof m->sps); m->n_sps = last->n_sps;
    memcpy(m->pps, last->pps, sizeof m->pps); m->n_pps = last->n_pps;
}

static int sample(mov_t *m, uint64_t at, uint32_t size, uint32_t key) {
    if (m->n == m->room) {
        const uint32_t room = m->room ? 2 * m->room : 4096;
        void *q = realloc(m->s, room * sizeof *m->s);
        if (!q) { m->error = ENOMEM; errno = ENOMEM; return -1; }
        m->s = q; m->room = room;
    }
    m->s[m->n++] = (struct mov_sample){ at, size, key };
    return 1;
}

int mov_picture(mov_t *m, const uint8_t *p, size_t n) {
    if (m->error) { errno = m->error; return -1; }
    const uint64_t at = m->pos;
    if (m->codec == MOV_JPEG) return !n ? 0 : put(m, p, n) < 0 ? -1 : sample(m, at, (uint32_t)n, 1);
    const uint8_t *u;
    size_t from = 0, len;
    uint32_t key = 0, vcl = 0;
    /* The sets that begin the first picture go into the index; were they to change on the way, it would be another file */
    while (nal(p, n, &from, &u, &len)) {
        const int type = len ? u[0] & 31 : 0;
        if (type == 7 || type == 8) {
            if (keep(type == 7 ? m->sps : m->pps, type == 7 ? &m->n_sps : &m->n_pps, u, len) < 0) { m->error = EPROTO; errno = EPROTO; return -1; }
            continue;
        }
        if (!type || type == 9 || type == 10 || type == 11 || type == 12) continue;
        if (type == 5) key = 1;
        if (type == 1 || type == 5) vcl = 1;
        else if (!vcl && type != 6) continue;
        uint8_t l[4];
        be(l, len, 4);
        if (put(m, l, 4) < 0 || put(m, u, len) < 0) return -1;
    }
    if (!vcl) return 0;                                        /* (an SEI alone stays in mdat, where nothing points to it) */
    return sample(m, at, (uint32_t)(m->pos - at), key);
}

int mov_again(mov_t *m) {
    if (!m->n || m->codec != MOV_JPEG) { errno = EINVAL; return -1; }
    const struct mov_sample s = m->s[m->n - 1];
    return sample(m, s.at, s.size, s.key);
}

static void entry(box_t *b, const mov_t *m) {
    const size_t e = open_box(b, m->codec == MOV_AVC ? "avc1" : "jpeg");
    zero(b, 6); num(b, 1, 2); zero(b, 16);
    num(b, (uint64_t)m->w, 2); num(b, (uint64_t)m->h, 2);
    num(b, 72u << 16, 4); num(b, 72u << 16, 4); num(b, 0, 4); num(b, 1, 2);
    const char *name = m->codec == MOV_AVC ? "OpenOFDM H.264" : "OpenOFDM Motion JPEG";
    const size_t len = strlen(name);
    num(b, len, 1); raw(b, name, len); zero(b, 31 - len);
    num(b, 24, 2); num(b, 0xffff, 2);
    if (m->codec == MOV_AVC) {
        const size_t c = open_box(b, "avcC");
        const uint8_t head[6] = { 1, m->sps[1], m->sps[2], m->sps[3], 0xff, 0xe1 };
        raw(b, head, 6);
        num(b, m->n_sps, 2); raw(b, m->sps, m->n_sps);
        num(b, 1, 1); num(b, m->n_pps, 2); raw(b, m->pps, m->n_pps);
        if (m->sps[1] == 100 || m->sps[1] == 110 || m->sps[1] == 122 || m->sps[1] == 144) num(b, 0xfdf8f800u, 4);   /* 4:2:0, 8 bits */
        close_box(b, c);
        const size_t k = open_box(b, "colr");                  /* BT.709, limited range: what the converter hands over */
        raw(b, "nclx", 4); num(b, 1, 2); num(b, 1, 2); num(b, 1, 2); num(b, 0, 1);
        close_box(b, k);
    }
    const size_t s = open_box(b, "pasp");
    num(b, 1, 4); num(b, 1, 4);
    close_box(b, s);
    close_box(b, e);
}

static void moov(box_t *b, const mov_t *m) {
    const uint64_t long_ = (uint64_t)m->n * 1000u;             /* in the track's clock, m->rate_1000 a second */
    const uint32_t v = long_ >> 32 ? 1u << 24 : 0u;            /* version 1: 64-bit lengths */
    const int t = v ? 8 : 4;
    const size_t mv = open_box(b, "moov");
    size_t x = open_full(b, "mvhd", v);
    zero(b, 2u * (size_t)t); num(b, m->rate_1000, 4); num(b, long_, t);
    num(b, 0x10000, 4); num(b, 0x100, 2); zero(b, 10); matrix(b); zero(b, 24); num(b, 2, 4);
    close_box(b, x);
    const size_t tr = open_box(b, "trak");
    x = open_full(b, "tkhd", v | 3u);
    zero(b, 2u * (size_t)t); num(b, 1, 4); num(b, 0, 4); num(b, long_, t);
    zero(b, 16); matrix(b); num(b, (uint64_t)m->w << 16, 4); num(b, (uint64_t)m->h << 16, 4);
    close_box(b, x);
    const size_t md = open_box(b, "mdia");
    x = open_full(b, "mdhd", v);
    zero(b, 2u * (size_t)t); num(b, m->rate_1000, 4); num(b, long_, t); num(b, 0x55c4, 2); num(b, 0, 2);
    close_box(b, x);
    x = open_full(b, "hdlr", 0);
    if (m->codec == MOV_AVC) { num(b, 0, 4); raw(b, "vide", 4); zero(b, 12); raw(b, "OpenOFDM", 9); }
    else { raw(b, "mhlrvide", 8); zero(b, 12); raw(b, "\010OpenOFDM", 9); }
    close_box(b, x);
    const size_t mi = open_box(b, "minf");
    x = open_full(b, "vmhd", 1); zero(b, 8); close_box(b, x);
    if (m->codec == MOV_JPEG) { x = open_full(b, "hdlr", 0); raw(b, "dhlrurl ", 8); zero(b, 12); raw(b, "\010OpenOFDM", 9); close_box(b, x); }
    x = open_box(b, "dinf");
    { const size_t d = open_full(b, "dref", 0); num(b, 1, 4); const size_t u = open_full(b, "url ", 1); close_box(b, u); close_box(b, d); }
    close_box(b, x);
    const size_t st = open_box(b, "stbl");
    x = open_full(b, "stsd", 0); num(b, 1, 4); entry(b, m); close_box(b, x);
    x = open_full(b, "stts", 0); num(b, 1, 4); num(b, m->n, 4); num(b, 1000, 4); close_box(b, x);
    if (m->codec == MOV_AVC) {
        uint32_t keys = 0;
        for (uint32_t i = 0; i < m->n; i++) keys += m->s[i].key;
        x = open_full(b, "stss", 0); num(b, keys, 4);
        for (uint32_t i = 0; i < m->n; i++) if (m->s[i].key) num(b, i + 1u, 4);
        close_box(b, x);
    }
    x = open_full(b, "stsc", 0); num(b, 1, 4); num(b, 1, 4); num(b, 1, 4); num(b, 1, 4); close_box(b, x);
    x = open_full(b, "stsz", 0); num(b, 0, 4); num(b, m->n, 4);
    for (uint32_t i = 0; i < m->n; i++) num(b, m->s[i].size, 4);
    close_box(b, x);
    const int wide = m->pos >> 32 != 0;
    x = open_full(b, wide ? "co64" : "stco", 0); num(b, m->n, 4);
    for (uint32_t i = 0; i < m->n; i++) num(b, m->s[i].at, wide ? 8 : 4);
    close_box(b, x);
    close_box(b, st); close_box(b, mi); close_box(b, md); close_box(b, tr); close_box(b, mv);
}

void mov_drop(mov_t *m) {
    if (m->fd >= 0) close(m->fd);
    m->fd = -1;
    free(m->buf); free(m->s);
    m->buf = NULL; m->s = NULL; m->n = m->room = 0;
}

int mov_end(mov_t *m) {
    if (m->fd < 0) { errno = EBADF; return -1; }
    int r = 0, e = 0;
    if (!m->n || (m->codec == MOV_AVC && (m->n_sps < 4 || !m->n_pps || !m->s[0].key))) { r = -1; e = m->error ? m->error : ENODATA; }
    const uint64_t end = m->pos, at = m->codec == MOV_AVC ? 32u : 20u;     /* where mdat begins: behind ftyp */
    if (!r) {
        box_t b = { 0 };
        moov(&b, m);
        uint8_t size[8];
        be(size, end - at, 8);
        if (b.bad) { r = -1; e = ENOMEM; }
        else if (put(m, b.p, b.n) < 0 || flush(m) < 0 || lseek(m->fd, (off_t)at + 8, SEEK_SET) < 0 || put_fd(m->fd, size, 8) < 0 || fsync(m->fd) < 0) {
            r = -1; e = m->error ? m->error : errno;
        }
        free(b.p);
    }
    if (close(m->fd) < 0 && !r) { r = -1; e = errno; }
    m->fd = -1;
    mov_drop(m);
    if (r) errno = e;
    return r;
}

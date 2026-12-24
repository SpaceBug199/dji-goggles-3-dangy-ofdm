/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Host test for the converter: recordings made here go through it with an encoder of the test's own (H.264 without loss)
 * and with the JPEG one: every picture at its place at 60, 90 and 30 a second, missing ones held, the OSD in it, sizes,
 * colours, parts; a stop, an error, a full card leave nothing; the recording stays as it was. With ffmpeg and ffprobe
 * ($FFMPEG, $FFPROBE or in the PATH) the files are read back too and compared picture by picture.
 * cc -O2 -D_GNU_SOURCE -Iview -Itest/host -o t test/convert_test.c view/venc_jpeg.c view/jpeg_sw.c view/ofdm_blocks.c view/ofdm_tables.c view/ofdm_conceal.c -lm -lpthread */
#include <errno.h>
#include <unistd.h>
static long g_room = -1;                                       /* bytes the card still takes */
static ssize_t card_write(int fd, const void *p, size_t n) {
    if (g_room >= 0) { if (!g_room) { errno = ENOSPC; return -1; } if (n > (size_t)g_room) n = (size_t)g_room; g_room -= (long)n; }
    return write(fd, p, n);
}
#define write card_write
#include "../view/mov_write.c"
#undef write
#include "../view/cells_convert.c"
#include "h264_pcm.h"
#include "jpeg_sw.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static uint64_t hash(const uint8_t *p, size_t n, uint64_t h) { while (n--) h = (h ^ *p++) * 1099511628211ull; return h; }
#define SEED 14695981039346656037ull

/* ---- the encoder ---- */
#define MOST 400
static struct { uint64_t h[MOST]; int n, w, h_, keep, fail_at, fail_open, opened, closed, white; uint32_t rate; } E;
typedef struct { venc_cfg_t c; uint8_t *out[4]; size_t len[4]; int held; uint64_t last; unsigned since, idr; } fake_t;
static int f_open(void **e, const venc_cfg_t *c, const char **why) {
    fake_t *t = calloc(1, sizeof *t);
    *e = t; t->c = *c; E.opened++; E.w = c->w; E.h_ = c->h; E.rate = c->rate_1000;
    if (E.fail_open) { *why = "it does not open"; return -1; }
    for (int i = 0; i < 4; i++) t->out[i] = malloc(h264_room(c->w, c->h));
    uint8_t s[256];
    return c->out(c->user, s, h264_sets(s, c->w, c->h));       /* alone, as hardware gives them */
}
static int f_give(fake_t *t, int keep, const char **why) {     /* some come later than they were asked for */
    while (t->held > keep) {
        if (t->c.out(t->c.user, t->out[0], t->len[0]) < 0) { *why = "the file"; return -1; }
        uint8_t *o = t->out[0];
        for (int i = 1; i < 4; i++) { t->out[i - 1] = t->out[i]; t->len[i - 1] = t->len[i]; }
        t->out[3] = o; t->held--;
    }
    return 0;
}
static int f_picture(void *e, const uint8_t *y, const uint8_t *uv, int stride, const char **why) {
    fake_t *t = e;
    if (E.fail_at && E.n == E.fail_at) { *why = "it broke"; return -1; }
    uint64_t h = SEED;
    for (int l = 0; l < t->c.h; l++) h = hash(y + l * stride, (size_t)t->c.w, h);
    for (int l = 0; l < t->c.h / 2; l++) h = hash(uv + l * stride, (size_t)t->c.w, h);
    if (E.n < MOST) E.h[E.n] = h;
    E.n++;
    for (int x = 0; x < t->c.w * t->c.h / 4; x++) E.white += y[x] == 235;
    uint8_t *o = t->out[t->held];
    t->len[t->held] = h == t->last ? h264_same(o, t->c.w, t->c.h, ++t->since) : h264_whole(o, y, uv, stride, t->c.w, t->c.h, t->idr++);
    if (h != t->last) t->since = 0;
    t->last = h; t->held++;
    return f_give(t, E.keep, why);
}
static int f_finish(void *e, const char **why) { return f_give(e, 0, why); }
static void f_close(void *e) { fake_t *t = e; E.closed++; for (int i = 0; i < 4; i++) free(t->out[i]); free(t); }
static const venc_ops_t FAKE = { "test", MOV_AVC, 1, f_open, f_picture, f_finish, f_close };
static void fresh(void) { memset(&E, 0, sizeof E); E.keep = 2; g_room = -1; }

/* ---- recordings ---- */
static char g_dir[200], g_cells[300];
static char *g_files[2] = { g_cells, NULL };
static int gone(int k) { return k >= 30 && k <= 32; }
static void record(const char *path, const ofdm_mode_t *m, int from, int to, double hole_us) {
    static uint8_t rec[4u << 20], c[OFDM_MAX_STREAM + 64];
    static ofdm_osd_t o;
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    const size_t n = ofdm_mode_stream(m);
    for (int k = from; f && k < to; k++) {
        if (gone(k)) continue;
        uint32_t s = (uint32_t)k * 7919u + 1u;
        for (size_t i = 0; i < n; i++) { s = s * 1664525u + 1013904223u; c[i] = (uint8_t)(s >> 28); }
        memset(&o, 0, sizeof o);
        o.cols = 50; o.rows = 18;
        for (int i = 0; i < 40; i++) o.cell[1][5 + i] = 'H';
        const uint64_t t = 5000000u + (uint64_t)llround(k * (cells_period_ns(m) * 1e-3)) + (uint64_t)(k % 3) * 1500u + (k >= 20 ? (uint64_t)hole_us : 0u);
        const uint32_t size = cells_put(rec, m, c, n, &o.cell[0][0], OFDM_OSD_COLS, 50, 18, (uint32_t)k, t, 0, NULL);
        CHECK(fwrite(rec, 1, size, f) == size);
    }
    if (f) fclose(f);
}
static uint64_t file_hash(const char *p) {
    static uint8_t b[1 << 16];
    uint64_t h = SEED;
    FILE *f = fopen(p, "rb");
    for (size_t n; f && (n = fread(b, 1, sizeof b, f)) > 0;) h = hash(b, n, h);
    if (f) fclose(f);
    return h;
}
static int count(const char *end) {                            /* files in the folder that end so */
    DIR *d = opendir(g_dir);
    int n = 0;
    for (struct dirent *e; d && (e = readdir(d));) { const size_t a = strlen(e->d_name), b = strlen(end); n += a >= b && !strcmp(e->d_name + a - b, end); }
    if (d) closedir(d);
    return n;
}
static void clear(void) {                                      /* only what the test makes there */
    DIR *d = opendir(g_dir);
    char p[600];
    for (struct dirent *e; d && (e = readdir(d));) if (!strncmp(e->d_name, "OFDM_", 5)) { snprintf(p, sizeof p, "%s/%s", g_dir, e->d_name); unlink(p); }
    if (d) closedir(d);
}

static conv_now_t g_now;
static char g_made[400];
static const char *g_why;
static int convert(conv_t c, const venc_ops_t *enc) {
    c.files = g_files; c.n_files = g_files[1] ? 2 : 1; c.dir = g_dir; c.name = "OFDM_0001"; c.enc = enc;
    if (!c.threads) c.threads = 4;
    return cells_convert(&c, &g_now, g_made, sizeof g_made, &g_why);
}

/* ---- ffmpeg ---- */
static const char *g_mpeg, *g_probe;
static const char *tool(const char *env, const char *name) {
    const char *e = getenv(env), *is = e && *e ? e : name;
    char cmd[600];
    snprintf(cmd, sizeof cmd, "'%s' -version > /dev/null 2>&1", is);
    return system(cmd) ? NULL : is;
}
static int probe(const char *file, const char *what, char *out, size_t n) {
    char cmd[900];
    snprintf(cmd, sizeof cmd, "'%s' -v error -count_frames -select_streams v:0 -show_entries stream=%s -of csv=p=0 '%s' 2>&1", g_probe, what, file);
    FILE *p = popen(cmd, "r");
    if (!p) return -1;
    if (!fgets(out, (int)n, p)) out[0] = 0;
    out[strcspn(out, "\r\n")] = 0;
    return pclose(p);
}
/* the decoded pictures against what the encoder was given */
static int same_back(const char *file, int from, int n) {
    const size_t one = (size_t)E.w * (size_t)E.h_ * 3 / 2;
    uint8_t *b = malloc(one);
    char cmd[900];
    snprintf(cmd, sizeof cmd, "'%s' -v error -i '%s' -pix_fmt nv12 -f rawvideo -", g_mpeg, file);
    FILE *p = popen(cmd, "r");
    int k = 0, bad = 0;
    while (p && fread(b, 1, one, p) == one) { if (from + k < MOST && hash(b, one, SEED) != E.h[from + k]) bad++; k++; }
    if (p && pclose(p)) bad++;
    free(b);
    if (k != n || bad) printf("  %s: %d pictures, %d expected, %d differ\n", file, k, n, bad);
    return k == n && !bad;
}

static void rates(void) {
    static const struct { const ofdm_mode_t *m; int w, h; uint32_t rate; const char *is; } R[] = {
        { &OFDM_MODE_720P60, 1280, 720, 60000, "h264,1280,720,1:1,60/1,60/1" }, { &OFDM_MODE_540P90, 960, 536, 90000, "h264,960,536,1:1,90/1,90/1" },
        { &OFDM_MODE_540P90CROP, 960, 536, 90000, "h264,960,536,1:1,90/1,90/1" }, { &OFDM_MODE_1080P30, 1920, 1080, 30000, "h264,1920,1080,1:1,30/1,30/1" },
        { &OFDM_MODE_540P60, 960, 536, 60000, "h264,960,536,1:1,60/1,60/1" } };
    for (size_t i = 0; i < sizeof R / sizeof R[0]; i++) {
        fresh(); clear();
        record(g_cells, R[i].m, 0, 48, 0);
        const uint64_t before = file_hash(g_cells);
        CHECK(convert((conv_t){ .osd = 1 }, &FAKE) == 0);
        CHECK(E.w == R[i].w && E.h_ == R[i].h && E.rate == R[i].rate);
        CHECK(E.n == 48 && g_now.pictures == 45 && g_now.repeated == 3 && E.opened == 1 && E.closed == 1);
        for (int k = 1; k < 48; k++) CHECK(gone(k) == (E.h[k] == E.h[k - 1]));
        CHECK(E.white > 1000);
        CHECK(count(".part") == 0 && count(".mp4") == 1 && !strcmp(strrchr(g_made, '/'), "/OFDM_0001.mp4") && file_hash(g_cells) == before);
        if (g_probe) {
            char s[200];
            CHECK(probe(g_made, "codec_name,width,height,sample_aspect_ratio,r_frame_rate,avg_frame_rate", s, sizeof s) == 0);
            if (strcmp(s, R[i].is)) { printf("FAIL %s: %s, not %s\n", R[i].m->name, s, R[i].is); fails++; }
            CHECK(probe(g_made, "nb_read_frames", s, sizeof s) == 0 && atoi(s) == 48);
            CHECK(probe(g_made, "color_range,color_space", s, sizeof s) == 0 && !strcmp(s, "tv,bt709"));
        }
        if (g_mpeg) CHECK(same_back(g_made, 0, 48));
    }
}

static void picture_things(void) {
    fresh(); clear();
    record(g_cells, &OFDM_MODE_540P60, 0, 6, 0);
    CHECK(convert((conv_t){ .osd = 0 }, &FAKE) == 0);
    uint64_t plain[6];
    memcpy(plain, E.h, sizeof plain);
    fresh(); unlink(g_made);
    CHECK(convert((conv_t){ .osd = 0, .threads = 1 }, &FAKE) == 0 && !memcmp(plain, E.h, sizeof plain));     /* however many threads */
    fresh(); unlink(g_made);
    CHECK(convert((conv_t){ .osd = 1 }, &FAKE) == 0 && E.h[0] != plain[0]);
    fresh(); clear();
    record(g_cells, &OFDM_MODE_540P60, 0, 26, 70e6);           /* 70 s of nothing: not filled */
    CHECK(convert((conv_t){ 0 }, &FAKE) == 0 && E.n == 26 && g_now.repeated == 0);
    fresh(); clear();
    record(g_cells, &OFDM_MODE_540P60, 0, 26, 2e6);            /* 2 s: held */
    CHECK(convert((conv_t){ 0 }, &FAKE) == 0 && g_now.repeated >= 119 && g_now.repeated <= 121 && E.n == (int)(26 + g_now.repeated));
    /* two files of a recording, the second with a torn end; another mode is left out */
    fresh(); clear();
    char two[300];
    snprintf(two, sizeof two, "%s/OFDM_0001_2.cells", g_dir);
    record(g_cells, &OFDM_MODE_540P60, 0, 10, 0);
    record(two, &OFDM_MODE_540P60, 10, 20, 0);
    struct stat st;
    CHECK(stat(two, &st) == 0 && truncate(two, st.st_size - 5000) == 0);
    g_files[1] = two;
    CHECK(convert((conv_t){ 0 }, &FAKE) == 0 && E.n == 19);
    record(two, &OFDM_MODE_720P60, 10, 20, 0);
    fresh(); unlink(g_made);
    CHECK(convert((conv_t){ 0 }, &FAKE) == 0 && E.n == 10);
    g_files[1] = NULL;
}

/* A video in parts: each is one of its own */
static void parts(void) {
    fresh(); clear();
    record(g_cells, &OFDM_MODE_540P60, 0, 24, 0);
    CHECK(convert((conv_t){ .part = 7500000 }, &FAKE) == 0);   /* a picture is some 780 kB */
    const int n = count(".mp4");
    CHECK(n >= 2 && n <= 4 && count(".part") == 0);
    if (g_mpeg && g_probe) {
        int from = 0;
        for (int i = 1; i <= n; i++) {
            char p[400], s[40];
            if (i == 1) snprintf(p, sizeof p, "%s", g_made); else snprintf(p, sizeof p, "%s/OFDM_0001_%d.mp4", g_dir, i);
            CHECK(probe(p, "nb_read_frames", s, sizeof s) == 0);
            CHECK(same_back(p, from, atoi(s)));
            from += atoi(s);
        }
        CHECK(from == 24);
    }
}

static volatile int g_halt;
static int g_looks, g_mode;
static int looker(void *u, const conv_now_t *n, const char **why) {
    (void)u;
    g_looks++;
    CHECK(n->bytes <= n->bytes_all && n->bytes_all > 0);
    if (g_mode == 1) { *why = "the test said so"; return CONV_STOP; }
    if (g_mode == 2 && g_looks < 4) return CONV_WAIT;
    return CONV_GO;
}
static void ends(void) {
    clear();
    record(g_cells, &OFDM_MODE_540P60, 0, 26, 0);
    const uint64_t before = file_hash(g_cells);
#define NOTHING() CHECK(count(".part") == 0 && count(".mp4") == 0 && count(".mov") == 0 && file_hash(g_cells) == before && E.opened == E.closed)
    fresh(); E.fail_open = 1;
    CHECK(convert((conv_t){ 0 }, &FAKE) == -1 && !strcmp(g_why, "it does not open")); NOTHING();
    fresh(); E.fail_at = 9;
    CHECK(convert((conv_t){ 0 }, &FAKE) == -1 && !strcmp(g_why, "it broke")); NOTHING();
    fresh(); g_room = 5000000;
    CHECK(convert((conv_t){ 0 }, &FAKE) == -1 && !strcmp(g_why, "the card is full")); NOTHING();
    fresh(); g_room = 3000000;
    CHECK(convert((conv_t){ .part = 1000000 }, &venc_jpeg) == -1 && !strcmp(g_why, "the card is full")); NOTHING();
    fresh(); g_halt = 1;
    CHECK(convert((conv_t){ .stop = &g_halt }, &FAKE) == 1 && !strcmp(g_why, "stopped")); NOTHING();
    g_halt = 0;
    fresh(); g_mode = 1;                                       /* also at the last look, when all is written */
    CHECK(convert((conv_t){ .look = looker }, &FAKE) == -1 && !strcmp(g_why, "the test said so")); NOTHING();
    fresh(); g_mode = 2; g_looks = 0;
    CHECK(convert((conv_t){ .look = looker }, &FAKE) == 0 && g_looks >= 4 && E.n == 26);
    /* never over a file that is there; and what is no recording */
    const uint64_t video = file_hash(g_made);
    char kept[400];
    snprintf(kept, sizeof kept, "%s", g_made);
    fresh();
    CHECK(convert((conv_t){ 0 }, &FAKE) == -1 && file_hash(kept) == video && count(".part") == 0);
    clear();
    FILE *f = fopen(g_cells, "wb"); for (int i = 0; f && i < 50000; i++) fputc(i, f); if (f) fclose(f);
    fresh();
    CHECK(convert((conv_t){ 0 }, &FAKE) == -1 && !strcmp(g_why, "no picture in the recording") && !E.opened && count(".part") == 0);
    clear(); fresh();
    CHECK(convert((conv_t){ 0 }, &FAKE) == -1 && !strcmp(g_why, "the recording cannot be read"));
    /* what a crash left; nothing else */
    static const char *const N[] = { "OFDM_0003.mp4.part", "OFDM_0003_2.mov.part", "OFDM_0003.cells", "OFDM_0003.mp4", "Other.mp4.part" };
    char p[300];
    for (int i = 0; i < 5; i++) { snprintf(p, sizeof p, "%s/%s", g_dir, N[i]); f = fopen(p, "w"); if (f) fclose(f); }
    CHECK(cells_convert_sweep(g_dir) == 2 && count(".part") == 1 && count(".cells") == 1 && count(".mp4") == 1);
    unlink(p);
}

static void jpeg(void) {
    fresh(); clear();
    record(g_cells, &OFDM_MODE_540P90, 0, 48, 0);
    CHECK(convert((conv_t){ .osd = 1 }, &venc_jpeg) == 0 && g_now.pictures == 45 && g_now.repeated == 3);
    CHECK(!strcmp(strrchr(g_made, '/'), "/OFDM_0001.mov") && count(".mp4") == 0);     /* never called an MP4 */
    if (g_probe) {
        char s[200];
        CHECK(probe(g_made, "codec_name,width,height,pix_fmt,r_frame_rate,nb_read_frames", s, sizeof s) == 0);
        if (strcmp(s, "mjpeg,960,536,yuvj420p,90/1,48")) { printf("FAIL jpeg: %s\n", s); fails++; }
    }
    /* how near it comes to the picture: a smooth one with an edge, at quality 95 */
    enum { W = 248, H = 130 };                                 /* no whole blocks */
    static uint8_t in[W * H * 3 / 2], back[W * H * 3 / 2], out[1 << 20];
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) in[y * W + x] = (uint8_t)(x > 100 && y > 40 ? 230 - y / 2 : 20 + x / 2 + y / 3);
    for (int y = 0; y < H / 2; y++) for (int x = 0; x < W; x++) in[W * H + y * W + x] = (uint8_t)(x & 1 ? 90 + y : 160 - x / 3);
    jpeg_sw_t j;
    CHECK(jpeg_sw_init(&j, 15, 100, 95) < 0 && jpeg_sw_init(&j, W, H, 95) == 0);
    size_t n = jpeg_sw_head(&j, out);
    CHECK(n <= JPEG_HEAD_MAX);
    for (int r = 0; r < j.rows; r++) { const size_t k = jpeg_sw_row(&j, in, in + W * H, W, r, out + n); CHECK(k <= jpeg_sw_row_max(&j)); n += k; }
    if (g_mpeg) {
        char p[300], cmd[900];
        snprintf(p, sizeof p, "%s/one.jpg", g_dir);
        FILE *f = fopen(p, "wb"); if (f) { fwrite(out, 1, n, f); fclose(f); }
        snprintf(cmd, sizeof cmd, "'%s' -v error -i '%s' -f rawvideo -", g_mpeg, p);      /* planar, as the file has it */
        FILE *q = popen(cmd, "r");
        CHECK(q && fread(back, 1, sizeof back, q) == sizeof back);
        if (q) CHECK(pclose(q) == 0);
        double e = 0;
        for (int i = 0; i < W * H; i++) e += ((double)in[i] - back[i]) * ((double)in[i] - back[i]);
        for (int i = 0; i < W * H / 4; i++) for (int c = 0; c < 2; c++) {
            const double d = (double)in[W * H + 2 * i + c] - back[W * H + c * W * H / 4 + i];
            e += d * d;
        }
        const double db = 10 * log10(255.0 * 255.0 * sizeof in / (e + 1e-9));
        if (db < 40) { printf("FAIL jpeg: %.1f dB\n", db); fails++; }
        unlink(p);
    }
    /* noise at the best quality: the most a row can take */
    static uint8_t noise[W * H * 3 / 2];
    uint32_t s = 5;
    for (size_t i = 0; i < sizeof noise; i++) { s = s * 1664525u + 1013904223u; noise[i] = s >> 31 ? 255 : 0; }
    CHECK(jpeg_sw_init(&j, W, H, 100) == 0);
    uint8_t *row = malloc(jpeg_sw_row_max(&j));
    for (int r = 0; r < j.rows; r++) CHECK(jpeg_sw_row(&j, noise, noise + W * H, W, r, row) <= jpeg_sw_row_max(&j));
    free(row);
}

static void colours(void) {
    enum { W = 960 };
    uint8_t y[2 * W], uv[W], oy[2 * 1280], ouv[1280];
    double worst = 0, e = 0;
    for (int c = 0; c < 512; c++) {                            /* flat areas: exact but for rounding */
        const int Y = (c * 37) & 255, U = (c * 91 + 13) & 255, V = (c * 151 + 77) & 255;
        const double r = Y + 1.402 * (V - 128), g = Y - 0.344136 * (U - 128) - 0.714136 * (V - 128), b = Y + 1.772 * (U - 128);
        const double l = 0.2126 * r + 0.7152 * g + 0.0722 * b;
        const double wy = 16 + 219 * l / 255, wu = 128 + 224 * (b - l) / 1.8556 / 255, wv = 128 + 224 * (r - l) / 1.5748 / 255;
        memset(y, Y, sizeof y);
        for (int x = 0; x < W; x += 2) { uv[x] = (uint8_t)U; uv[x + 1] = (uint8_t)V; }
        cells_scale(y, uv, W, W, 0, 2, oy, ouv, 1280, 0);
        CHECK(oy[0] == Y && oy[1279] == Y && oy[1280 + 640] == Y && ouv[0] == U && ouv[1279] == V);
        cells_scale(y, uv, W, W, 0, 2, oy, ouv, 1280, 1);
        if (wy > 2 && wy < 253) worst = fmax(worst, fabs(oy[700] - wy));
        worst = fmax(worst, fmax(fabs(ouv[700] - wu), fabs(ouv[701] - wv)));
    }
    if (worst > 2) { printf("FAIL colours: off by %.1f\n", worst); fails++; }
    for (int x = 0; x < W; x++) y[x] = y[W + x] = (uint8_t)lround(128 + 100 * sin(x * 0.2));
    cells_scale(y, uv, W, W, 0, 2, oy, ouv, 1280, 0);
    for (int x = 4; x < 1276; x++) e = fmax(e, fabs(oy[x] - (128 + 100 * sin(((x + 0.5) * 0.75 - 0.5) * 0.2))));
    if (e > 3) { printf("FAIL scaling: off by %.1f\n", e); fails++; }
}

int main(void) {
    const char *t = getenv("TMPDIR");
    snprintf(g_dir, sizeof g_dir, "%s/convert_test_XXXXXX", t && *t ? t : "/tmp");
    if (!mkdtemp(g_dir)) return 2;
    snprintf(g_cells, sizeof g_cells, "%s/OFDM_0001.cells", g_dir);
    g_mpeg = tool("FFMPEG", "ffmpeg"); g_probe = tool("FFPROBE", "ffprobe");
    ofdm_blocks_init();
    if (!freopen("/dev/null", "w", stderr)) return 2;
    colours(); rates(); picture_things(); parts(); ends(); jpeg();
    clear(); rmdir(g_dir);
    printf("%s%s\n", fails ? "FAILED" : "ok", g_mpeg && g_probe ? "" : " (no ffmpeg here: the files were not read back)");
    return fails != 0;
}

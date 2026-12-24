/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* The OSD's look made beside the picture (view/osd_skin.c) and drawn (view/osd_draw.h): the font of the flight controller
 * off the SD card, what happens without one, and that nothing the picture's thread has is freed or changed under it.
 *   cc -O1 -Wall -Wextra -D_GNU_SOURCE -Iview test/osd_skin_test.c -lpthread -lm -o t && ./t */
#include "../view/osd_skin.c"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define W 1920
#define H 1080
static uint8_t a[H * W], b[H * W];
static int g_card = 1;
static int fake_card(const char *c) { (void)c; return g_card; }

static void put(uint8_t *p, int n, uint32_t v) { while (n--) { *p++ = (uint8_t)v; v >>= 8; } }
/* a font whose every character but the space is a white block, `lines` lines high */
static void write_font(const char *dir, const char *name, int lines, int cut) {
    char p[400];
    const int w = 384, h = 1152, stride = w * 3;
    const size_t n = 54 + (size_t)stride * h;
    uint8_t *f = malloc(n);
    memset(f, 0, 54); memset(f + 54, 127, n - 54);
    f[0] = 'B'; f[1] = 'M'; put(f + 10, 4, 54); put(f + 14, 4, 40); put(f + 18, 4, (uint32_t)w); put(f + 22, 4, (uint32_t)h); put(f + 26, 2, 1); put(f + 28, 2, 24);
    for (int v = 0; v < 512; v++) for (int y = 0; y < lines && v != ' '; y++)
        memset(f + 54 + (h - 1 - v / 16 * 36 - y) * stride + 3 * (v % 16 * 24), 255, 72);
    snprintf(p, sizeof p, "%s/%s", dir, name);
    FILE *o = fopen(p, "wb");
    fwrite(f, 1, n - (size_t)cut, o);
    fclose(o);
    free(f);
}
static void grid(ofdm_osd_t *o, int cols, int rows, const char *fc) {
    memset(o, 0, sizeof *o);
    o->cols = cols; o->rows = rows;
    if (fc) { o->have_status = 1; memcpy(o->status + 1, fc, 4); }
}
static int lit(const ofdm_osd_t *o, const osd_skin_t *k) {      /* white dots of the whole picture */
    int n = 0;
    memset(a, 100, sizeof a);
    osd_draw_rows(a, W, W, H, o, k, 0, H, 1);
    for (int i = 0; i < W * H; i++) n += a[i] == 235;
    return n;
}
static const osd_skin_t *after(osd_worker_t *w, const ofdm_osd_t *o, int looks) {
    const osd_skin_t *k = osd_skin_hold(W, H, o);
    while (looks--) { look_once(w); k = osd_skin_hold(W, H, o); }
    return k;
}

/* the bands the probe names are those that are drawn on, and only the grid's own dots */
static void probe(const ofdm_osd_t *o, const osd_skin_t *k, int w, int h) {
    static uint8_t band[16 * W];
    const osd_geom_t g = osd_geom(w, h, o->cols, o->rows);
    CHECK(g.x0 >= 0 && g.y0 >= 0 && g.x0 + g.cw * o->cols <= w && g.y0 + g.ch * o->rows <= h);
    int bad = 0;
    for (int top = 0; top + 12 <= h; top += 12) {
        const int says = osd_draw_rows(NULL, 0, w, h, o, k, top, 12, 1);
        memset(band, 100, sizeof band);
        osd_draw_rows(band, W, w, h, o, k, top, 12, 1);
        int any = 0;
        for (int y = 0; y < 12; y++) for (int x = 0; x < W; x++) {
            const int on = band[y * W + x] != 100, in = x >= g.x0 && x < g.x0 + g.cw * o->cols && top + y >= g.y0 && top + y < g.y0 + g.ch * o->rows;
            any |= on; bad += on && !in;
        }
        bad += any && !says;
    }
    CHECK(bad == 0);
}

/* pictures drawn while the look changes all the time (run it with -fsanitize=thread or address) */
static int g_stop;
static void *changing(void *arg) {
    osd_worker_t *w = arg;
    for (int i = 0; !__atomic_load_n(&g_stop, __ATOMIC_ACQUIRE); i++) { osd_skin_chars(i % 4); look_once(w); }
    return NULL;
}

int main(void) {
    char dir[200], fonts[300], cmd[400];
    const char *tmp = getenv("TMPDIR");
    snprintf(dir, sizeof dir, "%s/osd_skin_XXXXXX", tmp && *tmp ? tmp : "/tmp");
    CHECK(mkdtemp(dir) != NULL);
    snprintf(fonts, sizeof fonts, "%s/OpenOFDM", dir); mkdir(fonts, 0755);
    snprintf(fonts, sizeof fonts, "%s/OpenOFDM/fonts", dir); mkdir(fonts, 0755);
    S.card = dir;
    snprintf(S.conf, sizeof S.conf, "%s/osd.conf", dir);
    g_card_there = fake_card;

    static osd_worker_t w;
    static ofdm_osd_t o, bf;
    grid(&bf, 53, 20, "BTFL");
    bf.cell[3][4] = 'A'; bf.cell[3][5] = 0x90; bf.cell[5][5] = 256 + 0x90;

    /* nothing handed over yet, and the plain letters: 'A' alone, as it always was */
    const osd_skin_t *k = osd_skin_hold(W, H, &bf);
    const int letter = lit(&bf, k);
    CHECK(letter > 100 && k->chars == 0);
    k = after(&w, &bf, 3);
    CHECK(lit(&bf, k) == letter && !k->sheet.px);

    /* the built-in font: the symbol too, but not the second page's */
    osd_skin_chars(OSD_FONT_SYMBOLS);
    k = after(&w, &bf, 3);
    const int both = lit(&bf, k);
    CHECK(both > letter && k->sheet.cw == 36 && k->sheet.ch == 54);
    bf.cell[5][5] = 0; CHECK(lit(&bf, k) == both); bf.cell[5][5] = 256 + 0x90;
    grid(&o, 53, 20, "INAV"); memcpy(o.cell, bf.cell, sizeof o.cell);           /* INAV's 0x90 is not Betaflight's */
    k = after(&w, &o, 4);
    CHECK(lit(&o, k) == letter);

    /* the card's: none there, then INAV's, both pages, all characters */
    osd_skin_chars(OSD_FONT_FILE);
    k = after(&w, &o, 4);
    CHECK(k->sheet.px && !w.file.lum && lit(&o, k) > 40);
    write_font(fonts, "BTFL_000.bmp", 36, 0);
    k = after(&w, &o, 2 * (int)CARD_EVERY);
    CHECK(!w.file.lum);                                                         /* never another flight controller's */
    write_font(fonts, "INAV_FHD_000.bmp", 36, 100);                             /* broken: the next one */
    write_font(fonts, "INAV_000.bmp", 36, 0);
    k = after(&w, &o, 2 * (int)CARD_EVERY);
    CHECK(w.file.lum && !strcmp(w.file_is, "INAV_000.bmp"));
    CHECK(lit(&o, k) == 3 * 36 * 54);

    /* the card goes: the font stays; the other grid: made anew for its cells */
    g_card = 0;
    o.cols = 50; o.rows = 18;
    k = after(&w, &o, 3);
    CHECK(k->sheet.cw == 38 && k->sheet.ch == 60 && lit(&o, k) == 3 * 38 * 60);
    /* another flight controller without a card: not INAV's symbols any more */
    k = after(&w, &bf, 4);
    CHECK(!w.file.lum && lit(&bf, k) > letter && lit(&bf, k) < 2 * 36 * 54);
    g_card = 1;
    k = after(&w, &bf, 2 * (int)CARD_EVERY);
    CHECK(!strcmp(w.file_is, "BTFL_000.bmp"));

    /* a file asked for in osd.conf */
    write_font(fonts, "small.bmp", 18, 0);
    FILE *f = fopen(S.conf, "w"); fputs("font=small.bmp\r\n", f); fclose(f);
    k = after(&w, &bf, 2 * (int)CONF_EVERY);
    CHECK(!strcmp(w.file_is, "small.bmp") && abs(lit(&bf, k) - 3 * 36 * 27) <= 3 * 36);

    /* the record switch is never drawn, in any font, and the grid as it came keeps it */
    grid(&o, 53, 20, "BTFL");
    o.cell[7][7] = '&'; o.cell[7][8] = '9';
    ofdm_osd_t shown = o;
    osd_prepare(&shown, 1);
    CHECK(lit(&shown, k) == 0 && lit(&o, k) > 0 && rec_switch_read(&o) == 1 && o.cell[7][8] == '9');
    shown = o; osd_prepare(&shown, 0);
    CHECK(!memcmp(&shown, &o, sizeof o));

    /* the probe */
    for (int c = 0; c < 53; c++) for (int r = 0; r < 20; r++) o.cell[r][c] = (uint16_t)(r * 53 + c) % 512;
    for (int chars = 0; chars < 4; chars++) {
        osd_skin_chars(chars);
        o.cols = 53; o.rows = 20; k = after(&w, &o, 4); probe(&o, k, W, H);
        o.cols = 50; o.rows = 18; k = after(&w, &o, 4); probe(&o, k, W, H);
        probe(&o, k, 1440, 1080); probe(&o, k, 960, 720);                       /* not what it was made for: the letters */
    }

    /* no pictures for a while: what the picture's thread has stays, however often the look changes */
    const osd_skin_t *mine = osd_skin_hold(W, H, &o);
    const int before = lit(&o, mine);
    for (int i = 0; i < 12; i++) { osd_skin_chars(i % 4); look_once(&w); }
    CHECK(lit(&o, mine) == before);
    pthread_t th;
    pthread_create(&th, NULL, changing, &w);
    int bad = 0;
    for (int i = 0; i < 60; i++) {
        k = osd_skin_hold(W, H, &o);
        const osd_skin_t was = *k;
        memset(a, 100, sizeof a); osd_draw_rows(a, W, W, H, &o, k, 0, H, 1);
        memset(b, 100, sizeof b); osd_draw_rows(b, W, W, H, &o, k, 0, H, 1);
        bad += memcmp(a, b, sizeof a) != 0 || memcmp(&was, k, sizeof was) != 0;
    }
    __atomic_store_n(&g_stop, 1, __ATOMIC_RELEASE);
    pthread_join(th, NULL);
    CHECK(bad == 0);

    snprintf(cmd, sizeof cmd, "/bin/rm -r '%s'", dir);
    if (system(cmd)) printf("(%s stays)\n", dir);
    printf("osd_skin: %s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}

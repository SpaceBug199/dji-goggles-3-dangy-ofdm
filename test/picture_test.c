/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* The page "Picture" and the bar over the live picture (picture.c) with keys from a list and a screen that only counts: what is
 * stored after which key, for the viewer to read, and that nothing is drawn beside the screen.
 *   cc -O1 -Wall -Wextra -std=gnu11 -D_GNU_SOURCE -I. -Igen -I<tinkerglass>/device/sdk -I<tinkerglass>/device/lib/ui -I<tinkerglass>/device/runtime/common -o t test/picture_test.c -lm */
#include "../src/picture.c"
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

/* ---- the screen ---- */
static uint32_t g_px[TG_UI_W * TG_UI_H];
static const char *g_keys;
static int g_beside, g_shown, g_closed, g_popup[4], g_no_popup;
static int64_t g_ms;
static void at(int x, int y, int w, int h) { g_beside += x < 0 || y < 0 || w < 0 || h < 0 || x + w > TG_UI_W || y + h > TG_UI_H; }
tg_ui *tg_ui_open_popup_at(const char *app, int x, int y, int w, int h) {
    (void)app;
    at(x, y, w, h);
    g_popup[0] = x; g_popup[1] = y; g_popup[2] = w; g_popup[3] = h;
    return g_no_popup ? NULL : (tg_ui *)(void *)g_px;
}
void tg_ui_close(tg_ui *ui) { (void)ui; g_closed++; }
uint32_t *tg_ui_pixels(tg_ui *ui) { (void)ui; return g_px; }
int tg_ui_present(tg_ui *ui) { (void)ui; g_shown++; return 0; }
void tg_ui_key_sounds(tg_ui *ui) { (void)ui; }
void tg_ui_key_sound(tg_ui *ui, int key) { (void)ui; (void)key; }
void tg_ui_rect(tg_ui *ui, int x, int y, int w, int h, int r, uint32_t c) { (void)ui; (void)r; (void)c; at(x, y, w, h); }
void tg_ui_outline(tg_ui *ui, int x, int y, int w, int h, int r, int b, uint32_t c) { (void)ui; (void)r; (void)b; (void)c; at(x, y, w, h); }
int tg_ui_text_width(tg_ui *ui, int font, const char *s) { (void)ui; return (int)strlen(s) * (font == TG_FONT_SMALL ? 13 : 18); }
int tg_ui_line_height(tg_ui *ui, int font) { (void)ui; return font == TG_FONT_SMALL ? 34 : 48; }
int tg_ui_text(tg_ui *ui, int font, int x, int y, const char *s, uint32_t c) {
    (void)c;
    const int w = tg_ui_text_width(ui, font, s);
    at(x, y, w, tg_ui_line_height(ui, font));
    return w;
}
/* u d l r: the joystick, o OK, b BACK, x EXIT, .: a wait that ran out */
int tg_ui_key(tg_ui *ui, int timeout_ms) {
    (void)ui;
    const char c = *g_keys ? *g_keys++ : '.';
    if (c == '.') { g_ms += timeout_ms; return TG_UI_NONE; }
    static const char K[] = "udlrobx";
    static const int V[] = { TG_UI_UP, TG_UI_DOWN, TG_UI_LEFT, TG_UI_RIGHT, TG_UI_OK, TG_UI_BACK, TG_UI_EXIT };
    return V[strchr(K, c) - K];
}

/* ---- the files ---- */
static char g_look[TGC_CFG_VALUE];
static int g_sets, g_atomic, g_refuse;
int tgc_cfg_get(const char *mod, const char *key, char *out, size_t n) { (void)mod; if (strcmp(key, "look")) return -1; return snprintf(out, n, "%s", g_look); }
int tgc_cfg_set(const char *mod, int count, const char *const *keys, const char *const *values, int *reload, char *bad, size_t badn) {
    (void)mod; (void)reload; (void)bad; (void)badn;
    if (g_refuse) return -1;
    CHECK(count == 1 && !strcmp(keys[0], "look"));
    snprintf(g_look, sizeof g_look, "%s", values[0]);
    g_sets++;
    return 0;
}
long tgc_read(const char *path, char *buf, size_t n) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    const size_t got = fread(buf, 1, n - 1, f);
    buf[got] = 0;
    fclose(f);
    return (long)got;
}
int tgc_write_atomic(const char *path, const void *data, size_t len, mode_t mode) {
    (void)mode;
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    fwrite(data, 1, len, f);
    fclose(f);
    g_atomic++;
    return 0;
}
int64_t tgc_mono_ms(void) { return g_ms; }
void tgc_log(char level, const char *tag, const char *fmt, ...) { (void)level; (void)tag; (void)fmt; }

static char g_dir[] = "picture_test.d", g_file[64];
static int page(const char *keys) { const page_env_t e = { g_dir }; g_keys = keys; return picture_page((tg_ui *)(void *)g_px, &e); }
static int bar(const char *keys) { const page_env_t e = { g_dir }; g_keys = keys; return picture_bar(&e); }
/* what the viewer reads */
static int is(const char *look, int b, int c, int s, int g, int w) {
    char t[512] = "";
    look_set_t v;
    const look_set_t want = { { b, c, s, g, w } };
    tgc_read(g_file, t, sizeof t);
    look_parse(t, &v);
    const int ok = !strcmp(g_look, look) && !memcmp(&v, &want, sizeof v);
    if (!ok) printf("have %s %d %d %d %d %d\n", g_look, v.v[0], v.v[1], v.v[2], v.v[3], v.v[4]);
    return ok;
}

int main(void) {
    snprintf(g_file, sizeof g_file, "%s/%s", g_dir, LOOK_FILE);
    remove(g_file);
    mkdir(g_dir, 0755);
    snprintf(g_look, sizeof g_look, "Natural");

    /* looked at and left: nothing is written */
    CHECK(page("ddddddduuuuuuub") == PAGE_LIST && !g_sets && !g_atomic && access(g_file, F_OK) != 0);
    CHECK(page("x") == PAGE_EXIT);
    /* the looks go round, both ways; Custom's file is left alone */
    CHECK(page("rb") == PAGE_LIST && !strcmp(g_look, "Vivid") && access(g_file, F_OK) != 0);
    page("llb"); CHECK(!strcmp(g_look, "Custom"));
    page("rb");  CHECK(!strcmp(g_look, "Natural"));
    /* a value moved: a Custom of what was shown, written while it moves and once more for good at the end */
    g_sets = g_atomic = 0;
    page("drrdlb");
    CHECK(is("Custom", 4, 95, 100, 100, 0) && g_sets == 1 && g_atomic == 1);
    page("rrddrb");                                     /* Custom -> Natural -> Vivid, contrast up */
    CHECK(is("Custom", 0, 115, 135, 100, 0));
    /* at the ends it stays, and nothing is written there */
    page("dddddrrrrrrrrrrrrrrrrrrrrb"); CHECK(is("Custom", 0, 115, 135, 100, 10));
    g_atomic = 0;
    page("dddddrrb"); CHECK(is("Custom", 0, 115, 135, 100, 10) && !g_atomic);
    /* back to Natural keeps Custom's values */
    page("dddddddob"); CHECK(is("Natural", 0, 115, 135, 100, 10));
    page("lb");        CHECK(is("Custom", 0, 115, 135, 100, 10));
    /* over the live picture: the last channel, and the bar with it */
    unsetenv(OFDM_OVER_ENV);
    CHECK(page("ddddddo") == PAGE_WATCH && getenv(OFDM_OVER_ENV) && !strcmp(getenv(OFDM_OVER_ENV), "--picture"));

    /* the bar: across to choose, up and down to change */
    page("dddddddob");
    g_closed = 0;
    CHECK(bar("ub") == 0 && !strcmp(g_look, "Vivid") && g_closed == 1);
    CHECK(g_popup[0] >= 0 && g_popup[1] > TG_UI_H * 3 / 4 && g_popup[1] + g_popup[3] <= TG_UI_H);
    bar("rrrrddb");    CHECK(is("Custom", 0, 110, 135, 90, 0));
    bar("rrrrrrrrob"); CHECK(is("Natural", 0, 110, 135, 90, 0));
    /* nobody touches it: it closes by itself, and what was moved is kept */
    const int64_t t0 = g_ms;
    g_atomic = 0;
    CHECK(bar("ru") == 0 && is("Custom", 2, 100, 100, 100, 0) && g_atomic == 1);
    CHECK(g_ms - t0 >= IDLE_MS && g_ms - t0 < IDLE_MS + 1000);
    g_no_popup = 1; CHECK(bar("u") == 1); g_no_popup = 0;

    /* the setting is refused: said, not lost without a word */
    g_refuse = 1;
    pic_t p;
    const page_env_t e = { g_dir };
    pic_load(&p, &e);
    pic_step(&p, 0, 1);
    CHECK(p.failed);
    CHECK(!g_beside && g_shown > 100);
    remove(g_file);
    rmdir(g_dir);
    puts(fails ? "picture: FAILED" : "picture: all good");
    return fails != 0;
}

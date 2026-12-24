/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* The page "OSD" (osd_page.c) with keys from a list and a screen that only counts: what is stored after which key, for the
 * viewer to read, fonts there and not there, and that nothing is drawn beside the screen.
 *   cc -O1 -Wall -Wextra -std=gnu11 -D_GNU_SOURCE -I. -Igen -I<tinkerglass>/device/sdk -I<tinkerglass>/device/lib/ui -I<tinkerglass>/device/runtime/common -o t test/osd_page_test.c -lm */
#include "../src/osd_page.c"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

/* ---- the screen ---- */
static uint32_t g_px[TG_UI_W * TG_UI_H];
static const char *g_keys;
static int g_beside, g_shown;
static void at(int x, int y, int w, int h) { g_beside += x < 0 || y < 0 || w < 0 || h < 0 || x + w > TG_UI_W || y + h > TG_UI_H; }
uint32_t *tg_ui_pixels(tg_ui *ui) { (void)ui; return g_px; }
int tg_ui_present(tg_ui *ui) { (void)ui; g_shown++; return 0; }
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
/* u d l r: the joystick, o OK, b BACK, x EXIT */
int tg_ui_key(tg_ui *ui, int timeout_ms) {
    (void)ui;
    const char c = *g_keys ? *g_keys++ : '.';
    (void)timeout_ms;
    if (c == '.') return TG_UI_EXIT;            /* waits for ever: the test forgot to leave */
    static const char K[] = "udlrobx";
    static const int V[] = { TG_UI_UP, TG_UI_DOWN, TG_UI_LEFT, TG_UI_RIGHT, TG_UI_OK, TG_UI_BACK, TG_UI_EXIT };
    return V[strchr(K, c) - K];
}

/* ---- the files ---- */
static char g_osd[8] = "1", g_font[40] = "Letters only";
static int g_sets, g_atomic, g_refuse, g_card_in;
static int card_in(const char *c) { (void)c; return g_card_in; }
int tgc_cfg_get(const char *mod, const char *key, char *out, size_t n) { (void)mod; return snprintf(out, n, "%s", !strcmp(key, "osd") ? g_osd : g_font); }
int tgc_cfg_set(const char *mod, int count, const char *const *keys, const char *const *values, int *reload, char *bad, size_t badn) {
    (void)mod; (void)reload; (void)bad; (void)badn;
    if (g_refuse) return -1;
    CHECK(count == 1);
    if (!strcmp(keys[0], "osd")) snprintf(g_osd, sizeof g_osd, "%s", values[0]);
    else { CHECK(!strcmp(keys[0], "osd_font")); snprintf(g_font, sizeof g_font, "%s", values[0]); }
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
void tgc_log(char level, const char *tag, const char *fmt, ...) { (void)level; (void)tag; (void)fmt; }

static char g_dir[] = "osd_page_test.d", g_file[64];
static int page(const char *keys) { const page_env_t e = { .data_dir = g_dir }; g_keys = keys; return osd_page((tg_ui *)(void *)g_px, &e); }
static osd_look_t now(void) {           /* what the viewer reads */
    char t[OSD_CONF_MAX] = "";
    osd_look_t l;
    tgc_read(g_file, t, sizeof t);
    osd_look_read(&l, t);
    return l;
}

static void le(uint8_t *p, int n, uint32_t v) { while (n--) { *p++ = (uint8_t)v; v >>= 8; } }
static void font(const char *name, int good) {      /* white blocks, or only the beginning of it */
    char p[200];
    const size_t n = 54 + 384u * 1152u * 3u;
    uint8_t *b = malloc(n);
    memset(b, 0, 54); memset(b + 54, 255, n - 54);
    b[0] = 'B'; b[1] = 'M'; le(b + 10, 4, 54); le(b + 14, 4, 40); le(b + 18, 4, 384); le(b + 22, 4, 1152); le(b + 26, 2, 1); le(b + 28, 2, 24);
    snprintf(p, sizeof p, "%s/OpenOFDM/fonts/%s", g_dir, name);
    FILE *f = fopen(p, "w");
    fwrite(b, 1, good ? n : 1000, f);
    fclose(f);
    free(b);
}

int main(void) {
    char p[200];
    g_card = g_dir; g_card_there = card_in;
    snprintf(g_file, sizeof g_file, "%s/%s", g_dir, OSD_CONF_FILE);
    mkdir(g_dir, 0755);
    snprintf(p, sizeof p, "%s/OpenOFDM", g_dir); mkdir(p, 0755);
    snprintf(p, sizeof p, "%s/OpenOFDM/fonts", g_dir); mkdir(p, 0755);
    font("a.bmp", 1); font("B.bmp", 0); font("._a.bmp", 1); font("c.txt", 1);
    remove(g_file);
    const osd_look_t normal = OSD_LOOK_DEFAULT;
    osd_look_t l;

    /* looked at and left, without a card: nothing is written */
    CHECK(page("dddddddddddduuuuuuuuuuuub") == PAGE_LIST && !g_sets && !g_atomic && access(g_file, F_OK) != 0);
    CHECK(page("x") == PAGE_EXIT);
    /* the two settings of the menu */
    page("rb"); CHECK(!strcmp(g_osd, "0")); page("ob"); CHECK(!strcmp(g_osd, "1"));
    page("dlb"); CHECK(!strcmp(g_font, "Font from SD card")); page("drrb"); CHECK(!strcmp(g_font, "With symbols"));
    CHECK(access(g_file, F_OK) != 0);
    /* no card: there is only one choice of font */
    page("ddrrb"); CHECK(!strcmp(g_font, "With symbols") && access(g_file, F_OK) != 0);
    /* fonts: only what is one by its name; to choose one means it is to be seen; both ways round */
    g_card_in = 1;
    page("ddrb"); l = now(); CHECK(!strcmp(l.font, "a.bmp") && !strcmp(g_font, "Font from SD card") && g_atomic == 1);
    page("ddrb"); l = now(); CHECK(!strcmp(l.font, "B.bmp"));       /* broken: chosen, told, drawn with another */
    page("ddrb"); l = now(); CHECK(!memcmp(&l, &normal, sizeof l));
    page("ddlb"); l = now(); CHECK(!strcmp(l.font, "B.bmp"));
    /* the card is out: the name stays until another is chosen */
    g_card_in = 0; page("dddlb"); l = now(); CHECK(!strcmp(l.font, "B.bmp") && l.size == 95);
    /* sizes, to both ends */
    page("dddllllllllllb"); l = now(); CHECK(l.size == OSD_SIZE_HDZERO);
    page("dddrb"); l = now(); CHECK(l.size == OSD_SIZE_MIN);
    page("dddrrrrrrrrrrrb"); l = now(); CHECK(l.size == OSD_SIZE_FULL);
    page("ddddlldrdldob"); l = now(); CHECK(l.x == -20 && l.y == 10 && l.bright == 95 && !l.outline);
    char keys[80] = "dddd";
    for (int i = 4; i < 64; i++) keys[i] = 'r';
    keys[64] = 'b'; page(keys); l = now(); CHECK(l.x == OSD_X_MAX);
    /* what is hidden */
    page("ddddddddoroddobdorob" "b"); l = now();
    CHECK(l.hide == (1u << OSD_EL_POSITION | 1u << OSD_EL_SPEED) && l.areas == 2);
    CHECK(page("ddddddddox") == PAGE_EXIT && page("dddddddddorrrdddox") == PAGE_EXIT);
    l = now(); CHECK(l.areas == (2 | 1 << 8));
    /* back to normal: all of the file, not the menu's settings */
    page("ddddddddddrlb"); CHECK(now().areas);
    page("ddddddddddob"); l = now(); CHECK(!memcmp(&l, &normal, sizeof l) && !strcmp(g_font, "Font from SD card"));

    /* a setting that is refused is said */
    static op_t o;
    const page_env_t e = { .data_dir = g_dir };
    g_refuse = 1; op_load(&o, &e); op_step(&o, R_ON, 1); CHECK(o.failed);
    CHECK(!g_beside && g_shown > 100);
    static const char *const LEFT[] = { "OpenOFDM/fonts/a.bmp", "OpenOFDM/fonts/B.bmp", "OpenOFDM/fonts/._a.bmp", "OpenOFDM/fonts/c.txt", "OpenOFDM/fonts", "OpenOFDM", OSD_CONF_FILE, "" };
    for (size_t i = 0; i < sizeof LEFT / sizeof LEFT[0]; i++) { snprintf(p, sizeof p, "%s/%s", g_dir, LEFT[i]); remove(p); }
    printf("osd_page: %s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}

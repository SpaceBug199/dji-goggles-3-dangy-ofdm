/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* venc_probe: can the goggles' video encoder be had outside DJI's media server? A program of its own for the USB shell
 * (build.sh, steps in docs/CONVERT.md); nothing is installed.
 *
 *   venc_probe look                     only looks: files, exports, who uses the encoder. Opens no device, loads no library
 *   venc_probe encode --yes [...]       makes synthetic pictures and lets the encoder encode them into --out, with exactly the
 *                                       converter's code (view/venc_omx.c, view/venc_ienc.c); always gives it back
 *       --codec h264|jpeg|sw            H.264 by OpenMAX; the JPEG hardware by DJI's HAL; JPEG on the processor (120 pictures say how fast)
 *       -n N                            pictures (60); 0: open, print what the component says of its ports, close
 *       --size WxH  --rate R  --mbit M  1280x720, 60, the converter's bitrate
 *       --out DIR                       the current folder
 *   venc_probe pattern --size WxH -n N  the same pictures as NV12 to the output, on a computer, to compare with
 *
 * encode refuses while OpenOFDM receives or DJI records. It works in a child: if that hangs it is ended, and the kernel
 * closes what it held. It never reads or prints a serial number. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../../view/convert_guard.h"
#include "../../view/mov_write.h"
#include "../../view/venc.h"
#include "../../view/venc_omx.h"
#include "tg_contract.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#if defined(__linux__)
#include <elf.h>
#include <sys/prctl.h>
#include <sys/sysmacros.h>
#include <sys/xattr.h>
#endif
#if defined(__ANDROID__)
#include <sys/system_properties.h>
#endif

/* the battery is not this program's business */
int hud_battery_read(const char *path, int *soc, int *charging, long *at) { (void)path; (void)soc; (void)charging; (void)at; return 0; }

static double now_s(clockid_t c) { struct timespec t; clock_gettime(c, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }

/* ---- the pictures: a slope that moves, a box, some grain; the same on the goggles and on a computer ---- */
static void pattern(uint8_t *y, uint8_t *uv, int w, int h, int k) {
    uint32_t s = (uint32_t)k * 2654435761u + 1u;
    for (int l = 0; l < h; l++) for (int x = 0; x < w; x++) {
        s = s * 1664525u + 1013904223u;
        int v = 40 + (x + 4 * k) * 120 / w % 120 + l * 40 / h + (int)(s >> 29);
        const int bx = (8 * k) % (w - 100), by = h / 3;
        if (x >= bx && x < bx + 100 && l >= by && l < by + 100) v = ((x ^ l) >> 3 & 1) ? 225 : 25;
        y[l * w + x] = (uint8_t)v;
    }
    for (int l = 0; l < h / 2; l++) for (int x = 0; x < w / 2; x++) {
        uv[l * w + 2 * x] = (uint8_t)(90 + x * 120 / w);
        uv[l * w + 2 * x + 1] = (uint8_t)(160 - l * 80 / h);
    }
}

/* ---- look ---- */
#if defined(__linux__)
static void node(const char *p) {
    struct stat s;
    char c[128] = "?";
    if (stat(p, &s) < 0) { printf("  %-22s not there\n", p); return; }
    const ssize_t n = getxattr(p, "security.selinux", c, sizeof c - 1);
    if (n > 0) c[n] = 0;
    printf("  %-22s %s %u:%u, mode %o, uid %u gid %u, %s, we may%s%s\n", p, S_ISCHR(s.st_mode) ? "char" : "?", major(s.st_rdev), minor(s.st_rdev),
           (unsigned)s.st_mode & 07777u, s.st_uid, s.st_gid, c, access(p, R_OK) == 0 ? " read" : "", access(p, W_OK) == 0 ? " write" : "");
}
static int wanted(const char *s) {
    return strstr(s, "venc") || strstr(s, "ienc") || strstr(s, "verislcon") || !strncmp(s, "OMX_", 4) || strstr(s, "OMX_Component");
}
/* A library's exports, read from its file: nothing of it runs */
static void exports(const char *path) {
    struct stat st;
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0 || fstat(fd, &st) < 0) { printf("  %s: not there\n", path); if (fd >= 0) close(fd); return; }
    uint8_t *b = malloc((size_t)st.st_size + 1);
    size_t got = 0;
    for (ssize_t r; b && got < (size_t)st.st_size && (r = read(fd, b + got, (size_t)st.st_size - got)) > 0;) got += (size_t)r;
    close(fd);
    printf("  %s: %zu bytes\n", path, got);
    const Elf64_Ehdr *e = (const void *)b;
    if (!b || got < sizeof *e || memcmp(e->e_ident, ELFMAG, SELFMAG) || e->e_ident[EI_CLASS] != ELFCLASS64 || e->e_shentsize != sizeof(Elf64_Shdr) ||
        e->e_shoff > got || (uint64_t)e->e_shnum * sizeof(Elf64_Shdr) > got - e->e_shoff) { printf("    (no 64-bit library with sections)\n"); free(b); return; }
    const Elf64_Shdr *sh = (const void *)(b + e->e_shoff);
    for (int i = 0; i < e->e_shnum; i++) {
        if (sh[i].sh_type != SHT_DYNSYM || sh[i].sh_link >= e->e_shnum) continue;
        const Elf64_Shdr *str = &sh[sh[i].sh_link];
        if (sh[i].sh_offset > got || sh[i].sh_size > got - sh[i].sh_offset || str->sh_offset > got || str->sh_size > got - str->sh_offset) continue;
        const Elf64_Sym *y = (const void *)(b + sh[i].sh_offset);
        int shown = 0, more = 0;
        for (size_t k = 0; k < sh[i].sh_size / sizeof *y; k++) {
            if (y[k].st_shndx == SHN_UNDEF || y[k].st_name >= str->sh_size) continue;
            char name[128];
            snprintf(name, sizeof name, "%.*s", (int)(str->sh_size - y[k].st_name < 127 ? str->sh_size - y[k].st_name : 127), (const char *)b + str->sh_offset + y[k].st_name);
            if (!wanted(name)) continue;
            if (shown++ < 80) printf("    %s (%llu bytes)\n", name, (unsigned long long)y[k].st_size); else more++;
        }
        if (more) printf("    and %d more\n", more);
        if (!shown) printf("    none of venc, ienc, OMX\n");
    }
    free(b);
}
static void names(const char *dir, int (*want)(const char *)) {
    DIR *d = opendir(dir);
    for (struct dirent *e; d && (e = readdir(d));) if (want(e->d_name)) {
        char p[600];
        struct stat s;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (stat(p, &s) == 0) printf("  %s: %lld bytes\n", p, (long long)s.st_size);
    }
    if (d) closedir(d);
}
static int tool_name(const char *n) { return strstr(n, "venc") || strstr(n, "ienc") || strstr(n, "omx") || (!strncmp(n, "test_", 5) && (strstr(n, "enc") || strstr(n, "codec"))); }
static int lib_name(const char *n) { return strstr(n, "Omx") || strstr(n, "venc") || strstr(n, "vcodec") || strstr(n, "VC8000") || strstr(n, "h26"); }
static int conf_name(const char *n) { return strstr(n, "omx") || strstr(n, "codec"); }
static int codec_file(const char *s) {
    return strstr(s, "/dev/hx280") || strstr(s, "/dev/codec") || strstr(s, "/dev/vc8000") || strstr(s, "libOmxCore") || strstr(s, "VC8000Enc") || strstr(s, "VsiJpeg");
}
static void lines_of(const char *path, int (*want)(const char *)) {
    char l[600];
    FILE *f = fopen(path, "re");
    if (!f) { printf("  %s: cannot be read\n", path); return; }
    while (fgets(l, sizeof l, f)) if (want(l)) printf("  %s", l);
    fclose(f);
}
static int irq_line(const char *l) { return strcasestr(l, "8000") || strcasestr(l, "hx") || strcasestr(l, "codec") || strcasestr(l, "enc") || strcasestr(l, "jpeg"); }
static int mem_line(const char *l) { return !strncmp(l, "MemFree", 7) || !strncmp(l, "MemAvail", 8) || !strncmp(l, "Cma", 3); }

static void users(void) {                                      /* who has the encoder's devices or libraries open */
    DIR *d = opendir("/proc");
    int hidden = 0;
    for (struct dirent *e; d && (e = readdir(d));) {
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        char p[400], comm[64] = "?", l[600], last[600] = "";
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        FILE *f = fopen(p, "re");
        if (f) { if (fgets(comm, sizeof comm, f)) comm[strcspn(comm, "\n")] = 0; fclose(f); }
        snprintf(p, sizeof p, "/proc/%s/fd", e->d_name);
        DIR *q = opendir(p);
        if (!q) hidden++;
        for (struct dirent *k; q && (k = readdir(q));) {
            char at[700];
            snprintf(at, sizeof at, "%s/%s", p, k->d_name);
            const ssize_t n = readlink(at, l, sizeof l - 1);
            if (n > 0) { l[n] = 0; if (codec_file(l)) printf("  %s (%s) has %s open\n", comm, e->d_name, l); }
        }
        if (q) closedir(q);
        snprintf(p, sizeof p, "/proc/%s/maps", e->d_name);
        f = fopen(p, "re");
        while (f && fgets(l, sizeof l, f)) {
            const char *path = strchr(l, '/');
            if (!path || !codec_file(path) || !strcmp(path, last)) continue;
            snprintf(last, sizeof last, "%s", path);
            printf("  %s (%s) has loaded %s", comm, e->d_name, path);
        }
        if (f) fclose(f);
    }
    if (d) closedir(d);
    if (hidden) printf("  (%d processes could not be looked into: not root?)\n", hidden);
}

static int look(void) {
    static const char *const N[] = { "/dev/hx280", "/dev/codec-h264e", "/dev/codec-h265e", "/dev/codec-cdma", "/dev/vc8000ej_pm", "/dev/ion", "/dev/ion0",
                                     "/dev/ienc", "/dev/venc0", "/dev/venc3" };
    static const char *const L[] = { "libOmxCore.so", "libOmxVC8000Enc.so", "libOmxVsiJpegEncoder.so", "libduml_vcodec.so", "libvenc_util.so" };
    struct utsname u;
    char c[200] = "?", p[300];
    if (uname(&u) == 0) printf("kernel %s %s\n", u.release, u.machine);
    FILE *f = fopen("/proc/self/attr/current", "re");
    if (f) { if (!fgets(c, sizeof c, f)) c[0] = 0; fclose(f); }
#if defined(__ANDROID__)
    char dev[PROP_VALUE_MAX] = "?";
    __system_property_get("ro.product.device", dev);           /* e3t_zv300 is an N3 */
    printf("goggles: %s\n", dev);
#endif
    printf("this program: uid %d, %s\n", (int)getuid(), c);
    printf("\ndevices (not opened)\n");
    for (size_t i = 0; i < sizeof N / sizeof N[0]; i++) node(N[i]);
    printf("\nlibraries (read, not loaded)\n");
    names("/system/lib64", lib_name); names("/vendor/lib64", lib_name);
    for (size_t i = 0; i < sizeof L / sizeof L[0]; i++) { snprintf(p, sizeof p, "/system/lib64/%s", L[i]); exports(p); }
    printf("\nDJI's own tools\n");
    names("/system/bin", tool_name); names("/vendor/bin", tool_name);
    printf("\nconfiguration\n");
    names("/system/etc", conf_name); names("/vendor/etc", conf_name);
    printf("\nwho uses it now\n");
    users();
    printf("\ninterrupts (their counts grow while it works)\n");
    lines_of("/proc/interrupts", irq_line);
    printf("\nmemory\n");
    lines_of("/proc/meminfo", mem_line);
    printf("\ntemperatures\n");
    for (int i = 0; i < 40; i++) {
        char t[64] = "", v[32] = "";
        snprintf(p, sizeof p, "/sys/class/thermal/thermal_zone%d/type", i);
        if (!(f = fopen(p, "re"))) break;
        if (fgets(t, sizeof t, f)) t[strcspn(t, "\n")] = 0;
        fclose(f);
        snprintf(p, sizeof p, "/sys/class/thermal/thermal_zone%d/temp", i);
        if ((f = fopen(p, "re"))) { if (fgets(v, sizeof v, f)) v[strcspn(v, "\n")] = 0; fclose(f); }
        printf("  %s: %s\n", t, v);
    }
    return 0;
}
#else
static int look(void) { fprintf(stderr, "look: only on the goggles\n"); return 2; }
#endif

/* ---- encode ---- */
static volatile sig_atomic_t g_stop;
static void on_sig(int s) { (void)s; g_stop = 1; }
typedef struct { mov_t m; int fd, movie; uint64_t bytes; uint32_t units; size_t most; } sink_t;
static int sink(void *a, const uint8_t *p, size_t n) {
    sink_t *s = a;
    s->bytes += n; s->units++;
    if (n > s->most) s->most = n;
    if (write(s->fd, p, n) != (ssize_t)n) { perror("the stream"); return -1; }
    if (s->movie && mov_picture(&s->m, p, n) < 0) { perror("the video: goes on without it"); mov_drop(&s->m); s->movie = 0; }
    return 0;
}

static int encode(const venc_ops_t *v, int w, int h, int n, int rate, double mbit, const char *dir) {
    char raw[400], movie[400];
    const char *why = NULL, *ext = v->codec == MOV_AVC ? "mp4" : "mov";
    snprintf(raw, sizeof raw, "%s/venc_probe.%s", dir, v->codec == MOV_AVC ? "h264" : "mjpeg");
    snprintf(movie, sizeof movie, "%s/venc_probe.%s", dir, ext);
    unlink(raw); unlink(movie);
    sink_t s = { .fd = open(raw, O_CREAT | O_TRUNC | O_WRONLY | O_CLOEXEC, 0644) };
    if (s.fd < 0) { perror(raw); return 1; }
    s.movie = mov_begin(&s.m, movie, v->codec, w, h, (uint32_t)rate * 1000u) == 0;
    uint8_t *y = malloc((size_t)w * (size_t)h * 3 / 2);
    par_t par;
    par_open(&par, 4);
    const venc_cfg_t c = { .w = w, .h = h, .rate_1000 = (uint32_t)rate * 1000u, .gop = rate, .par = &par, .out = sink, .user = &s,
                           .bitrate = mbit > 0 ? (uint32_t)(mbit * 1e6) : venc_bitrate(w, h, (uint32_t)rate * 1000u) };
    printf("%s: %dx%d, %d a second, %.1f Mbit/s, %d pictures\n", v->name, w, h, rate, c.bitrate * 1e-6, n);
    fflush(stdout);
    void *e = NULL;
    const double t0 = now_s(CLOCK_MONOTONIC);
    int r = y ? v->open(&e, &c, &why) : -1, k = 0;
    printf("open: %s (%.0f ms)\n", r ? why ? why : "no memory" : "ok", (now_s(CLOCK_MONOTONIC) - t0) * 1e3);
    fflush(stdout);
    double busy = 0, cpu = 0, longest = 0;
    for (; !r && k < n && !g_stop; k++) {
        pattern(y, y + w * h, w, h, k);
        const double a = now_s(CLOCK_MONOTONIC), b = now_s(CLOCK_PROCESS_CPUTIME_ID);
        r = v->picture(e, y, y + w * h, w, &why);
        const double d = now_s(CLOCK_MONOTONIC) - a;
        busy += d; cpu += now_s(CLOCK_PROCESS_CPUTIME_ID) - b;
        if (d > longest) longest = d;
    }
    if (!r && n && !g_stop) { const double a = now_s(CLOCK_MONOTONIC); r = v->finish(e, &why); busy += now_s(CLOCK_MONOTONIC) - a; }
    if (r && why) printf("failed at picture %d: %s\n", k, why);
    v->close(e);
    printf("given back\n");
    par_close(&par);
    if (k) printf("%d pictures: %.2f ms each (%.0f a second), longest %.1f ms, processor %.2f ms each (this program's); %.0f bytes each, the largest piece %zu\n",
                  k, busy * 1e3 / k, k / busy, longest * 1e3, cpu * 1e3 / k, (double)s.bytes / k, s.most);
    const int whole = s.movie && !r && n && mov_end(&s.m) == 0;
    if (s.movie && !whole) { if (n && !r) perror("the video"); if (r || !n) mov_drop(&s.m); }
    if (!whole) unlink(movie);
    fsync(s.fd); close(s.fd);
    if (!s.bytes) unlink(raw); else printf("%s\n", raw);
    if (whole) printf("%s\n", movie);
    free(y);
    printf("RESULT %s: %s\n", v->name, r ? "failed" : g_stop ? "stopped" : !n ? "opens and closes" : whole ? "ok" : "pictures, but no video of them");
    return r ? 1 : 0;
}

static int guarded(const venc_ops_t *v, int w, int h, int n, int rate, double mbit, const char *dir) {
    char run[300], analog[300];
    snprintf(run, sizeof run, "%s/open_ofdm", TG_PATH_RUN);
    snprintf(analog, sizeof analog, "%s", TG_PATH_ANALOG_DIR);
    guard_t g = { .run_dir = run, .analog_dir = analog, .thermal = "/sys/class/thermal", .dcim = "/mnt/media_rw/sdcard0/DCIM", .out = dir, .settle_ms = 1500 };
    const char *no = guard_begin(&g, 50u << 20);
    if (no) { printf("not now: %s\n", no); return 3; }
    printf("%d degrees, %.0f MB free in %s\n", g.degrees, g.free_bytes * 1e-6, dir);
    fflush(stdout);
    signal(SIGINT, on_sig); signal(SIGTERM, on_sig); signal(SIGHUP, on_sig); signal(SIGPIPE, SIG_IGN);
    const pid_t pid = fork();
    if (pid < 0) { perror("fork"); return 1; }
    if (!pid) {
#if defined(__linux__)
        prctl(PR_SET_PDEATHSIG, SIGTERM);
#endif
        const int r = encode(v, w, h, n, rate, mbit, dir);
        fflush(stdout);
        _exit(r);
    }
    const double end = now_s(CLOCK_MONOTONIC) + 30 + n * 0.2;
    int st = 0, told = 0;
    for (;;) {
        const pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid || (r < 0 && errno != EINTR)) break;
        const double over = now_s(CLOCK_MONOTONIC) - end;
        if ((g_stop || over > 0) && !told) { printf("ending it\n"); kill(pid, SIGTERM); told = 1; }
        if (over > 15) { printf("it hangs: killed; the kernel closes its devices\n"); kill(pid, SIGKILL); waitpid(pid, &st, 0); break; }
        usleep(50000);
    }
    if (WIFSIGNALED(st)) { printf("RESULT %s: ended by signal %d\n", v->name, WTERMSIG(st)); return 1; }
    return WEXITSTATUS(st);
}

int main(int argc, char **argv) {
    const char *cmd = argc > 1 ? argv[1] : "", *codec = "h264", *dir = ".";
    int w = 1280, h = 720, n = 60, rate = 60, yes = 0;
    double mbit = 0;
    for (int i = 2; i < argc; i++) {
        const int more = i + 1 < argc;
        if (!strcmp(argv[i], "--yes")) yes = 1;
        else if (!strcmp(argv[i], "--codec") && more) codec = argv[++i];
        else if (!strcmp(argv[i], "--size") && more && sscanf(argv[i + 1], "%dx%d", &w, &h) == 2) i++;
        else if (!strcmp(argv[i], "-n") && more) n = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--rate") && more) rate = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--mbit") && more) mbit = atof(argv[++i]);
        else if (!strcmp(argv[i], "--out") && more) dir = argv[++i];
        else { fprintf(stderr, "unknown: %s\n", argv[i]); return 2; }
    }
    if (w < 176 || w > 1920 || h < 144 || h > 1080 || (w | h) & 1 || n < 0 || n > 3000 || rate < 1 || rate > 120) { fprintf(stderr, "sizes 176x144 to 1920x1080, even; at most 3000 pictures\n"); return 2; }
    if (!strcmp(cmd, "look")) return look();
    if (!strcmp(cmd, "pattern")) {
        const size_t one = (size_t)w * (size_t)h * 3 / 2;
        uint8_t *y = malloc(one);
        if (!y || isatty(1)) { fprintf(stderr, "pattern: into a file or a pipe\n"); return 2; }
        for (int k = 0; k < n; k++) { pattern(y, y + w * h, w, h, k); if (fwrite(y, 1, one, stdout) != one) return 1; }
        free(y);
        return 0;
    }
    if (!strcmp(cmd, "encode")) {
        const venc_ops_t *v = !strcmp(codec, "h264") ? &venc_omx : !strcmp(codec, "jpeg") ? &venc_ienc : !strcmp(codec, "sw") ? &venc_jpeg : NULL;
        if (!v) { fprintf(stderr, "--codec h264, jpeg or sw\n"); return 2; }
        if (!yes && v != &venc_jpeg) { fprintf(stderr, "encode uses the goggles' encoder: say --yes, with nothing being received or recorded\n"); return 2; }
        venc_omx_talk = 1;
        return guarded(v, w, h, n, rate, mbit, dir);
    }
    fprintf(stderr, "venc_probe look | encode --yes [--codec h264|jpeg|sw] [-n N] [--size WxH] [--rate R] [--mbit M] [--out DIR] | pattern --size WxH -n N\n");
    return 2;
}

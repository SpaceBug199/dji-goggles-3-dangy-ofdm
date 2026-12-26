/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * aoa_bridge.c — the IQ stream (TGIQ, view/iq_capture.h) to a phone on a plain USB-C to USB-C cable.
 *
 * On such a cable the goggles are the USB host. When an Android phone attaches, the goggles' kernel (driver usb_aoa,
 * strings set by DJI's dji_sys: "DJI glass", www.dji.com) switches it into Android Open Accessory mode for DJI Fly; the
 * phone then never sees the Tinkerglass link. With dev.conf usb_aoa=1 this thread takes that accessory instead:
 *   1. it waits for a USB device 18d1:2d00/2d01 (a phone in accessory mode),
 *   2. unbinds usb_aoa from its interface 0 (DJI's own link over the cable stops) and claims the interface through usbfs,
 *   3. waits for the app's hello "TGAOA1\n" (the app sends it once it has opened the accessory), then
 *   4. relays both ways between the accessory's bulk endpoints and the IQ server on 127.0.0.1:47820 (it runs while a
 *      channel is open), until either side goes.
 * Off by default: DJI Fly over a USB cable keeps working unless usb_aoa=1. Switched off (Tester Logs > Phone over USB-C,
 * or usb_aoa=0) while it holds a phone, it lets the interface go and binds DJI's usb_aoa to it again within a second or
 * two: the cable is DJI's once more, with no need to plug it again.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "tg.h"
#include "aoa_bridge.h"

#define AOA_SYS "/sys/bus/usb/devices"
#define AOA_HELLO "TGAOA1\n"
#define AOA_CHUNK 16384

static const tg_host *aoa_h;
static char aoa_conf[220];

static int aoa_read_str(const char *path, char *out, size_t n) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t r = read(fd, out, n - 1);
    close(fd);
    if (r <= 0) return -1;
    out[r] = 0;
    char *e = strpbrk(out, "\r\n");
    if (e) *e = 0;
    return 0;
}

/* usb_aoa=1 in dev.conf, read every time (the setting can change while the goggles run) */
static int aoa_enabled(void) {
    FILE *f = fopen(aoa_conf, "re");
    if (!f) return 0;
    char line[128];
    int on = 0;
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, "usb_aoa=", 8)) on = atoi(line + 8) == 1;
    fclose(f);
    return on;
}

/* A phone in accessory mode: its sysfs name (e.g. "1-1") in name; 0 when found */
static int aoa_find(char *name, size_t n) {
    DIR *d = opendir(AOA_SYS);
    if (!d) return -1;
    struct dirent *e;
    int found = -1;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || strchr(e->d_name, ':')) continue;
        char p[256], v[16], pr[16];
        snprintf(p, sizeof p, AOA_SYS "/%s/idVendor", e->d_name);
        if (aoa_read_str(p, v, sizeof v) || strcmp(v, "18d1")) continue;
        snprintf(p, sizeof p, AOA_SYS "/%s/idProduct", e->d_name);
        if (aoa_read_str(p, pr, sizeof pr) || (strcmp(pr, "2d00") && strcmp(pr, "2d01"))) continue;
        snprintf(name, n, "%s", e->d_name);
        found = 0;
        break;
    }
    closedir(d);
    return found;
}

/* Interface 0 away from usb_aoa, if it holds it */
static void aoa_unbind(const char *dev) {
    char link[256], target[256];
    snprintf(link, sizeof link, AOA_SYS "/%s:1.0/driver", dev);
    ssize_t r = readlink(link, target, sizeof target - 1);
    if (r <= 0) return;
    target[r] = 0;
    const char *drv = strrchr(target, '/');
    drv = drv ? drv + 1 : target;
    if (strcmp(drv, "usb_aoa")) return;
    int fd = open("/sys/bus/usb/drivers/usb_aoa/unbind", O_WRONLY | O_CLOEXEC);
    if (fd < 0) return;
    char intf[64];
    int n = snprintf(intf, sizeof intf, "%s:1.0", dev);
    if (write(fd, intf, (size_t)n) == n) TG_LOG(aoa_h, TG_INFO, "usb aoa: took %s from DJI's usb_aoa", intf);
    close(fd);
}

/* Interface 0 back to DJI's usb_aoa, after this thread had it */
static void aoa_rebind(const char *dev) {
    char link[256], intf[64];
    snprintf(link, sizeof link, AOA_SYS "/%s:1.0/driver", dev);
    if (access(link, F_OK) == 0) return;                  /* someone has it already */
    const int n = snprintf(intf, sizeof intf, "%s:1.0", dev);
    const int fd = open("/sys/bus/usb/drivers/usb_aoa/bind", O_WRONLY | O_CLOEXEC);
    const int ok = fd >= 0 && write(fd, intf, (size_t)n) == n;
    const int e = errno;
    if (fd >= 0) close(fd);
    if (ok) TG_LOG(aoa_h, TG_INFO, "usb aoa: off: %s is DJI's usb_aoa's again (the cable works as without the bridge)", intf);
    else TG_LOG(aoa_h, TG_WARN, "usb aoa: off, but %s could not be given back to DJI's usb_aoa (%s): plug the cable again", intf, strerror(e));
}

/* The device's usbfs node, interface 0 claimed, its bulk IN and OUT endpoints; the fd, or -1 */
static int aoa_open(const char *dev, unsigned char *ep_in, unsigned char *ep_out) {
    char p[256], b[16], dn[16];
    snprintf(p, sizeof p, AOA_SYS "/%s/busnum", dev);
    if (aoa_read_str(p, b, sizeof b)) return -1;
    snprintf(p, sizeof p, AOA_SYS "/%s/devnum", dev);
    if (aoa_read_str(p, dn, sizeof dn)) return -1;
    snprintf(p, sizeof p, "/dev/bus/usb/%03d/%03d", atoi(b), atoi(dn));
    int fd = open(p, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    /* the descriptors: device, then the active configuration; the endpoints of interface 0 */
    unsigned char desc[1024];
    ssize_t n = read(fd, desc, sizeof desc);
    int intf = -1;
    *ep_in = *ep_out = 0;
    for (ssize_t i = 0; i + 2 <= n && desc[i] >= 2; i += desc[i]) {
        if (desc[i + 1] == 4 && i + 3 < n) intf = desc[i + 2];                     /* interface */
        if (desc[i + 1] == 5 && intf == 0 && i + 3 < n && (desc[i + 3] & 3) == 2) { /* bulk endpoint */
            if (desc[i + 2] & 0x80) { if (!*ep_in) *ep_in = desc[i + 2]; }
            else if (!*ep_out) *ep_out = desc[i + 2];
        }
    }
    unsigned int zero = 0;
    if (!*ep_in || !*ep_out || ioctl(fd, USBDEVFS_CLAIMINTERFACE, &zero) < 0) {
        TG_LOG(aoa_h, TG_WARN, "usb aoa: cannot use %s (in %02x out %02x): %s", p, *ep_in, *ep_out, strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

static int aoa_bulk(int fd, unsigned char ep, void *buf, unsigned len, unsigned timeout_ms) {
    struct usbdevfs_bulktransfer bt = { .ep = ep, .len = len, .timeout = timeout_ms, .data = buf };
    return ioctl(fd, USBDEVFS_BULK, &bt);
}

static int aoa_tcp(void) {
    int s = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) return -1;
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(47820) };
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(s, (struct sockaddr *)&a, sizeof a) < 0) { close(s); return -1; }
    int one = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    return s;
}

typedef struct { int usb, tcp; unsigned char ep_out; volatile int stop; } aoa_pipe;

/* goggles -> phone: the IQ server's bytes to the accessory's bulk OUT */
static void *aoa_down(void *arg) {
    aoa_pipe *p = arg;
    static unsigned char buf[AOA_CHUNK];
    while (!p->stop) {
        ssize_t n = read(p->tcp, buf, sizeof buf);
        if (n <= 0) break;
        for (ssize_t off = 0; off < n && !p->stop;) {
            int w = aoa_bulk(p->usb, p->ep_out, buf + off, (unsigned)(n - off), 3000);
            if (w < 0) { p->stop = 1; break; }           /* the app stopped reading or the cable went */
            off += w;
        }
    }
    p->stop = 1;
    shutdown(p->tcp, SHUT_RDWR);
    return NULL;
}

/* One accessory, until it goes (0) or the switch is turned off (1): wait for the hello, relay, again for a new hello */
static int aoa_serve(int usb, unsigned char ep_in, unsigned char ep_out) {
    static unsigned char buf[AOA_CHUNK];
    for (;;) {
        int n = aoa_bulk(usb, ep_in, buf, sizeof buf, 1000);
        if (n < 0 && errno == ETIMEDOUT) { if (!aoa_enabled()) return 1; continue; }
        if (n < 0) return 0;                              /* the phone went */
        if (n < (int)strlen(AOA_HELLO) || memcmp(buf, AOA_HELLO, strlen(AOA_HELLO))) continue;
        int tcp = aoa_tcp();
        if (tcp < 0) {
            TG_LOG(aoa_h, TG_WARN, "usb aoa: the app said hello, but no IQ server runs (open a channel)");
            continue;
        }
        TG_LOG(aoa_h, TG_INFO, "usb aoa: the app is connected over the USB-C cable");
        aoa_pipe p = { .usb = usb, .tcp = tcp, .ep_out = ep_out };
        pthread_t th;
        if (pthread_create(&th, NULL, aoa_down, &p)) { close(tcp); continue; }
        int rest = n - (int)strlen(AOA_HELLO);
        if (rest > 0 && write(tcp, buf + strlen(AOA_HELLO), (size_t)rest) != rest) p.stop = 1;
        int gone = 0, off = 0;
        while (!p.stop) {                                 /* phone -> goggles */
            n = aoa_bulk(usb, ep_in, buf, sizeof buf, 1000);
            if (n < 0 && errno == ETIMEDOUT) { if ((off = !aoa_enabled())) break; continue; }
            if (n < 0) { gone = 1; break; }
            if (n >= (int)strlen(AOA_HELLO) && !memcmp(buf, AOA_HELLO, strlen(AOA_HELLO))) break;   /* the app again */
            if (write(tcp, buf, (size_t)n) != n) break;
        }
        p.stop = 1;
        shutdown(tcp, SHUT_RDWR);
        pthread_join(th, NULL);
        close(tcp);
        TG_LOG(aoa_h, TG_INFO, "usb aoa: the app disconnected");
        if (gone) return 0;
        if (off) return 1;
    }
}

static void *aoa_thread(void *arg) {
    (void)arg;
    char dev[64], taken[64] = "";                         /* taken: the phone whose interface this thread took from usb_aoa */
    for (;;) {
        sleep(1);
        if (aoa_find(dev, sizeof dev)) { taken[0] = 0; continue; }      /* no phone (any more): its next plug is DJI's */
        if (!aoa_enabled()) {                             /* switched off: the cable is DJI's again */
            if (taken[0] && !strcmp(taken, dev)) aoa_rebind(dev);
            taken[0] = 0;
            continue;
        }
        aoa_unbind(dev);
        snprintf(taken, sizeof taken, "%s", dev);
        unsigned char in, out;
        int usb = aoa_open(dev, &in, &out);
        if (usb < 0) { sleep(4); continue; }
        TG_LOG(aoa_h, TG_INFO, "usb aoa: phone %s in accessory mode, endpoints in %02x out %02x; waiting for the app", dev, in, out);
        const int off = aoa_serve(usb, in, out);
        unsigned int zero = 0;
        ioctl(usb, USBDEVFS_RELEASEINTERFACE, &zero);
        close(usb);
        if (!off) TG_LOG(aoa_h, TG_INFO, "usb aoa: phone %s gone", dev);
    }
    return NULL;
}

void ofdm_aoa_start(const tg_host *h, const char *data_dir) {
    if (!data_dir || !data_dir[0]) return;
    aoa_h = h;
    snprintf(aoa_conf, sizeof aoa_conf, "%s/dev.conf", data_dir);
    pthread_t th;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_create(&th, &a, aoa_thread, NULL);
    pthread_attr_destroy(&a);
}

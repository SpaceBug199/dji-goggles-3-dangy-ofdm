/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "venc_hal.h"
#include <dlfcn.h>
#include <stdio.h>

typedef struct { const char *name; void *attach, *detach, *rsv; } hal_dev_t;

const venc_hal_t *venc_hal(int ienc, const char **why) {
    static venc_hal_t H;
    static const char *bad;
    static int done;
    if (done) { if (bad) *why = bad; return bad ? NULL : &H; }
    done = 1;
    void *h = dlopen("libduml_hal.so", RTLD_NOW | RTLD_GLOBAL);
    if (!h) { *why = bad = "no libduml_hal.so"; return NULL; }
#define L(f, n) if (!(*(void **)&H.f = dlsym(h, n))) { *why = bad = "no " n; return NULL; }
    L(initialize, "duss_hal_initialize")
    L(open, "duss_hal_device_open")
    L(start, "duss_hal_device_start")
    L(stop, "duss_hal_device_stop")
    L(close, "duss_hal_device_close")
    L(mem_alloc, "duss_hal_mem_alloc")
    L(mem_map, "duss_hal_mem_map")
    L(mem_sync, "duss_hal_mem_sync")
    L(mem_free, "duss_hal_mem_free")
#undef L
    *(void **)&H.mem_sync_ext = dlsym(h, "duss_hal_mem_sync_ext");
    static hal_dev_t devs[3];                                  /* ends with an empty one */
    devs[0] = (hal_dev_t){ "/dev/ion0", dlsym(h, "duss_hal_attach_ion_mem"), dlsym(h, "duss_hal_detach_ion_mem"), NULL };
    if (!devs[0].attach || !devs[0].detach) { *why = bad = "no memory device in the HAL"; return NULL; }
    H.vcodec = !ienc ? NULL : dlopen("libduml_vcodec.so", RTLD_NOW | RTLD_GLOBAL);
    void *a = H.vcodec ? dlsym(H.vcodec, "duss_hal_attach_verislcon_ienc") : NULL;
    void *d = H.vcodec ? dlsym(H.vcodec, "duss_hal_detach_verislcon_ienc") : NULL;
    if (a && d) { devs[1] = (hal_dev_t){ "/dev/ienc", a, d, NULL }; H.ienc = 1; }
    const int r = H.initialize(devs);
    if (r) { fprintf(stderr, "venc: HAL: %d\n", r); *why = bad = "DJI's HAL does not start"; return NULL; }
    return &H;
}

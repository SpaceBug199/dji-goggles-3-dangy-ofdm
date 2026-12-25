/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* cc -std=gnu11 -Iview -Igen -I../../device/sdk test/session_log_test.c -o t && ./t */
#include <assert.h>
#include <unistd.h>
#include "session_log.h"

static void check(const char *index, const char *version) {
    char path[512], expected[256], line[256];
    if (index) {
        snprintf(path, sizeof path, "%s/%s", ofdm_current_dir(), index);
        FILE *f = fopen(path, "w");
        assert(f);
        fputs("version 7.8.9\nmod core.hub 3.2.1 core\nmod open_ofdm_extra 9.9.9 mod\n", f);
        if (version) fprintf(f, "mod open_ofdm %s mod\n", version);
        fclose(f);
    }

    FILE *log = tmpfile();
    assert(log);
    ofdm_log_session(log, 1704067199);
    ofdm_log_load(log, "/example/assets/ap_ofdm4.bin", 1704067200);
    ofdm_log_load(log, "radio_hook.bin", 1704067203);
    rewind(log);
    snprintf(expected, sizeof expected, "==== open_ofdm version=%s utc=2023-12-31T23:59:59Z\n", version ? version : "unknown");
    assert(fgets(line, sizeof line, log) && !strcmp(line, "\n"));
    assert(fgets(line, sizeof line, log) && !strcmp(line, expected));
    assert(fgets(line, sizeof line, log) && !strcmp(line, "open_ofdm: Sparrow2 load image=ap_ofdm4.bin utc=2024-01-01T00:00:00Z\n"));
    assert(fgets(line, sizeof line, log) && !strcmp(line, "open_ofdm: Sparrow2 load image=radio_hook.bin utc=2024-01-01T00:00:03Z\n"));
    fclose(log);
    if (index) assert(!unlink(path));
}

int main(void) {
    char dir[] = "/tmp/ofdm-session-XXXXXX", utc[32];
    assert(mkdtemp(dir) && !setenv("TG_CURRENT_DIR", dir, 1));
    check("index", "0.2.3");
    check("flat.index", "0.2.4-rc.1");
    check("index", NULL);
    check(NULL, NULL);
    assert(!strcmp(ofdm_utc(utc, -1), "unknown"));
    assert(!strcmp(ofdm_utc(utc, 12), "unknown"));
    assert(!rmdir(dir));
    puts("session_log: ok");
}

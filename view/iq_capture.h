/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * iq_capture.h — Pure Raw IQ Capture & Phone Streaming mode for OpenOFDM on DJI Goggles 3 / N3.
 *
 * Streams raw packed Sparrow2 IQ frames (`struct iqp_frame_hdr` + payload, directly compatible with
 * `open_ofdm_view --replay`) wrapped in 12-byte `TGIQ` transport packets over:
 *   1. USB-C Direct via Tinkerglass Link stream (`tg_stream_listen("open_ofdm")` -> `stream.sock`)
 *   2. USB-C FunctionFS bulk (`/dev/usb-ffs/tgv/ep1` & `ep2` on Tinkerglass v0.4.0)
 *   3. TCP (`0.0.0.0:<iq_port>`, default 47820) + UDP auto-discovery (`0.0.0.0:47821`, `TGIQ?` -> `TGIQ!`)
 *      over Wi-Fi Hotspot (192.168.4.1), Wi-Fi LAN, USB RNDIS, or ADB port-forward.
 */
#ifndef OFDM_IQ_CAPTURE_H
#define OFDM_IQ_CAPTURE_H

#include <stdint.h>
#include "settings.h"

#define TGIQ_MAGIC        0x51494754u /* "TGIQ" little-endian */
#define TGIQ_PROTO_VER    1u
#define TGIQ_DEFAULT_PORT 47820
#define TGIQ_DISC_PORT    47821

enum {
    TGIQ_PKT_HELLO    = 1, /* Server -> Client on connect (tgiq_info_t, 64 B) */
    TGIQ_PKT_INFO     = 2, /* Server -> Client on retune / mode / gain change (tgiq_info_t, 64 B) */
    TGIQ_PKT_IQ_FRAME = 3, /* Server -> Client: struct iqp_frame_hdr (16 B) + iqp_payload_bytes(fmt, n) */
    TGIQ_PKT_STAT     = 4, /* Server -> Client: periodic 5 Hz RF & drop telemetry (tgiq_stat_t, 64 B) */
    TGIQ_CMD_TUNE     = 5, /* Client -> Server: tgiq_cmd_tune_t (4 B) */
    TGIQ_CMD_GAIN     = 6, /* Client -> Server: tgiq_cmd_gain_t (8 B) */
    TGIQ_CMD_MODE     = 7, /* Client -> Server: tgiq_cmd_mode_t (8 B) */
    TGIQ_CMD_PING     = 8, /* Client -> Server: tgiq_cmd_ping_t (8 B) */
    TGIQ_PKT_PONG     = 9, /* Server -> Client: tgiq_pkt_pong_t (16 B) */
    TGIQ_CMD_BYE      = 10, /* Client -> Server: 0 B graceful disconnect */
    TGIQ_PKT_LOG      = 11  /* Server -> Client: the next bytes of open_ofdm's log (UTF-8 text, lines as written);
                             * on connect the last <= 16 KiB first. Old clients skip unknown types. */
};

/* tgiq_pkt_hdr_t.flags of HELLO / INFO */
#define TGIQ_INFO_F_VIDEO 0x0001u /* video mode: the stream is what the video receiver decodes; TUNE, GAIN and
                                   * MODE are refused (answered with an unchanged INFO) */

enum {
    TGIQ_MODE_WIDE_27M_MRC    = 0, /* 27.00 MS/s IQ66 (4-antenna MRC combined, gapless ~40.5 MB/s) */
    TGIQ_MODE_WIDE_27M_SINGLE = 1, /* 27.00 MS/s IQ66 (pure single-antenna HW RXDFE, gapless ~40.5 MB/s) */
    TGIQ_MODE_NARROW_20M      = 2, /* 20.48 MS/s IQ44 (narrowband 3:2 decimated, gapless ~20.5 MB/s) */
    TGIQ_MODE_WIDE_30M        = 3, /* 30.72 MS/s IQ44 (direct wideband ring, gapless ~30.7 MB/s) */
    TGIQ_MODE_QUAD_15M_IQ8X4  = 4, /* 15.36 MS/s IQ8x4 (all 4 antennas [I0,Q0..I3,Q3] 8-bit snapshots) */
    TGIQ_MODE_COUNT           = 5
};

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t type;
    uint16_t flags;
    uint32_t len;
} tgiq_pkt_hdr_t;

typedef struct __attribute__((packed)) {
    uint32_t proto_ver;
    uint32_t mode_id;
    uint32_t sample_rate_hz;
    uint32_t iqp_fmt;
    uint32_t freq_mhz;
    int32_t  gain_db;
    uint32_t fast_agc;
    uint32_t ant_mask;
    uint32_t radio_flags;
    uint32_t hw27;
    char     ch_label[8];
    char     board[16];
} tgiq_info_t;

typedef struct __attribute__((packed)) {
    uint64_t total_frames;
    uint64_t total_samples;
    uint64_t total_bytes;
    uint64_t radio_ring_lost;
    uint64_t host_ring_drops;
    uint32_t ant_pwr[4];
    int32_t  cur_gain_db;
    uint32_t last_peak;
} tgiq_stat_t;

typedef struct __attribute__((packed)) {
    uint32_t freq_mhz;
} tgiq_cmd_tune_t;

typedef struct __attribute__((packed)) {
    int32_t  gain_db;
    uint32_t fast_agc;
} tgiq_cmd_gain_t;

typedef struct __attribute__((packed)) {
    uint32_t mode_id;
    uint32_t ant_mask;
} tgiq_cmd_mode_t;

typedef struct __attribute__((packed)) {
    uint64_t t_client_us;
} tgiq_cmd_ping_t;

typedef struct __attribute__((packed)) {
    uint64_t t_client_us;
    uint64_t t_goggles_us;
} tgiq_pkt_pong_t;

_Static_assert(sizeof(tgiq_pkt_hdr_t) == 12u, "tgiq_pkt_hdr_t must be 12 bytes");
_Static_assert(sizeof(tgiq_info_t) == 64u, "tgiq_info_t must be 64 bytes");
_Static_assert(sizeof(tgiq_stat_t) == 64u, "tgiq_stat_t must be 64 bytes");

int run_iq_capture(int freq_mhz, int band_sel, int gain_db, const char *hook_path,
                   const ofdm_settings_t *set, volatile int *stop_flag);

/* Video + IQ: while the E3T receiver shows video, the same raw frames go to a connected client.
 * iq_tap_start opens the listeners (USB-C link stream, TCP port, UDP discovery) and the sender
 * thread; iq_tap_frame never blocks: with no client it returns at once, when the client falls
 * behind the frame is dropped and counted (STAT host_ring_drops). 0 or -1. */
int  iq_tap_start(int freq_mhz, int gain_db, int tcp_port, volatile int *stop_flag);
void iq_tap_frame(const void *frame, uint32_t len, int freq_mhz, int gain_db);
void iq_tap_stop(void);

/* Mirror everything written to stderr (open_ofdm's log) into a ring the IQ sender streams as
 * TGIQ_PKT_LOG, still writing it where stderr went. Call after stderr is redirected; once. */
void iq_log_tee_start(void);

#endif /* OFDM_IQ_CAPTURE_H */

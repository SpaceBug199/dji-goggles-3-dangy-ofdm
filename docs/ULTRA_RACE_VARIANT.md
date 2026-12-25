# OpenOFDM Ultra-Race Variant (`v0.2.3-ultrarace`, earlynerd 4-Antenna Calibrated RF + 4 Ultra-Low-Latency Levers)

This variant builds directly on the calibrated 4-antenna Race Mode build (`feat/race-mode-earlynerd-rf`) — preserving earlynerd's dual-port live RC calibration, factory Band 4 RFIC gain trims, analog DCOC, `-92 kHz` / `-58 kHz` LO offset, 4-antenna dynamic MRC weights, and 60 Hz / 90 Hz native OLED scanline matching — while adding **4 additional latency-elimination levers** to close the remaining gap toward hardware-minimum scanline-raced FPV latency.

> **Important Note on Verification:** Latency deltas below are based on pipeline physics and closed-loop `test/genlock_test.c` simulations; live hardware optical Glass-to-Glass (G2G) verification on DJI Goggles 3 (`240 fps` rig) is pending.

## The 4 Ultra-Race Levers

| # | Lever | Default | Escape Hatch (`dev.conf` / env) | Analytical Delta vs Race Mode |
|---|---|---|---|---|
| **1** | **Front-Buffer Beam Racing (`direct=1`)** | ON (60/90 fps; auto-off at 1080p30) | `direct=0` in `dev.conf` | **-1.2 to -1.75 ms** (removes `BEAM_LATCH` page-flip wait) |
| **2** | **Closed-Loop `media0_pll` Fractional Pixel-Clock Genlock (`pll_lock=1`)** | ON (Goggles 3 only; off on N3 fixed LCD) | `pll_lock=0` in `dev.conf` | **-0.43 to -1.2 ms** (`GL_AHEAD` `680 -> 250 us`, zero thermal drift / zero mid-flight re-blanking) |
| **3** | **Zero-Hop Inline DSP Row Decode + Short-Spin `ps_wait` (`inline_row=1`)** | ON (DSP 4-ant front-buffer path; auto-falls back when USB ring depth >= 16 or `c2d` / `shot` / signal-loss recovery active) | `inline_row=0` in `dev.conf` | **-0.25 to -0.35 ms** (eliminates `ps_row` memcpy + `SYS_futex` wake + cross-core cache bounce) |
| **4** | **4-Symbol Single-Bank Sparrow2 USB Micro-Chunks (`S2_DEMOD_ULTRA_CHUNK`)** | ON (`4` syms = `156.4 us` @ 27M / `248.5 us` @ 17M; `1,920 B` normal / `2,368 B` with doubts, zero ZLP) | `OFDM_NO_ULTRA_CHUNK=1` (falls back to `8`-sym `312.9 us`), `OFDM_NO_FAST_CHUNK=1` (`32`-sym) | **-0.16 to -0.31 ms** (cuts AP->Host chunking latency in half again) |

**Combined analytical reduction vs Race Mode:** ~`2.1 – 3.5 ms` additional latency savings across `720p60` and `540p90 @ 90 Hz`, targeting **~11–13 ms** on `720p60` and **~8.5–10.5 ms** on `540p90 @ 90 Hz` (subject to independent 240 fps optical G2G verification).

## Safety & Fallbacks

1. **Receive-Only RF Integrity:** Strictly zero TXDFE or RFIC TX mutations. Preserves earlynerd's full dual-port RC calibration, factory Band 4 trims, analog DCOC, and `17/27 MS/s` auto-band LO offset.
2. **Hardware-Verified `media0_pll` Guard (`view/trim.c`):** Before mapping `/dev/mem`, verifies `/proc/device-tree/clocks/media0_pll` (`dji,clk-version == 32`, `dji,no-change-rate`, `M/N/P1/P2`, nominal rate). Writes only the 24-bit fractional register (`0.001 ppm/step`, clamped to `±200 ppm` inside `±250 ppm` `TRIM_MOST`, slew-limited to `4 ppm/tick`). Restores exact nominal `0 ppm` via `trim_own()` / `trim_close()` on `panel_set()`, `screen_own_rate()`, `screen_away()`, `screen_close()`, and crash signals (`SIGSEGV`/`SIGBUS`/`SIGABRT`). Disabled on `TG_PANEL_FIXED` (Goggles N3).
3. **Zero-Race Inline Decode Gate:** Inline front-buffer decode only activates at frame start when `ps_idle(&w->ps)` guarantees `oo_pic` is asleep, `s2_radio_depth() < 16`, `direct=1`, `!c2d`, `!shot`, `!panel_hides()`, `!avi`, `mode->frame <= 600`, and `screen_front()` matches `shown_mode`. Any backlog, signal-loss recovery, resolution change, or DJI camera-view transition seamlessly falls back to `pic_worker_fn`.
4. **SHARERAM Budget (`ant4/hook/ap_ofdm.c`):** Ultra-chunk mode uses 4 TX slots at `0x1000` (`4 KiB`) stride (`0x73300000..0x73303fff`), leaving `48 KiB` below `GPRE` (`0x73310000`) untouched.

## Telemetry Fields Added to `open_ofdm.log`

- `inl=<N>`: number of frames decoded via the zero-hop inline DSP front-buffer path in the 2 s window.
- `pll=<±X.X>ppm`: active closed-loop `media0_pll` fractional pixel-clock trim when `pll_lock` is engaged.
- `chunks/2s=<N>`: automatically reflects `4`-symbol chunks (~`12,784/2s` at 27 MS/s, ~`8,050/2s` at 17 MS/s) when `S2_DEMOD_ULTRA_CHUNK` is active.

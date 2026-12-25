# Race Mode + `earlynerd` 4-Antenna RF Frontend (`v0.2.3-racemode`)

## 1. Design Goals

1. **Respect `earlynerd`'s Complete 4-Antenna RF Frontend for Signal Strength & All-Band Coverage:**
   - Preserve `earlynerd`'s `+15 dB` FEM RX LNA GPIO IOMUX (`0x400050d0 = 0x00010060`), Band 4 (`5.47–5.97 GHz`) per-channel RFIC VCO / RX FE tank / 5.8 GHz LNA resonator tables, `-92 kHz` Wide / `-58 kHz` Narrow DC-hole LO offset with RXDFE `d[29]=0` hardware DCOC + phase-continuous CEVA-XC DSP NCO, and `Spacebug`'s `AFE_LOCK_REGISTER` warm-reset PLL re-init.
   - Restore all 4 `earlynerd` hardware RF calibrations (`2ddbbad` / `1d34efe`) into `ant4/`:
     - **Live Dual-Port RFIC RC Calibration (`S2_AMT_LITE_MEASURE_RC(port=2)`):** Bank 1 reference/LDO/clock wake (`0x47=0x1f`, `0x54=0x1f`, `0x56=0x27`), `10 µs` RC poll loop, and per-port `port_cap` filter tuning across both 2-antenna RFIC ports (`ant 0/1` and `ant 2/3`).
     - **Factory Band 4 Flatness Gain Trims (`S2_AMT_LITE_SET_RX_TRIM`, cmd `9`):** Loads `/cali/sdr/nvram/amt.bin` (`0x18..0x1b`) per-antenna Band 4 flatness offsets (`±12` steps, `2 dB/step`) into `gain_db_to_rfic_idx()`.
     - **Pre-ADC Closed-Loop Analog RFIC DCOC (`S2_AMT_LITE_CAL_DCOC`, cmd `10`):** 8-bit binary search across RX banks `5` and `6` (`0x4e..0x51`) using live RXDFE accumulator probing (`s2_amt_lite_rxdfe_measure_dc`) whenever `tuned_nco_step == 0`, preserving dynamic range before the 8-bit ADC.
     - **Native `17.000 MS/s` Narrowband on 4-Antenna CEVA-XC DSP (`S2_AMT_LITE_CFG_NARROW = 1u << 15`):** Programs `RXDFE_RESAMPLER_STEP_17M = 0x3a1e1e1e`, `-58 kHz` Narrow LO offset (placing the receiver DC spur at carrier `-4.49` inside the DC hole, matching `-92 kHz` at `27 MS/s`), dynamic `fe.fs_hz` pilot `cfo_scale`, and `band_memo_t` Wide27↔Narrow17 auto-band switching so **HDZero Race Mode 2 (`540p60` Narrow `17 MS/s`)** runs natively on the 4-antenna DSP instead of falling back to `"NO NARROW BAND"`.

2. **Full HDZero Goggle Refresh & Framerate Parity ("Race Mode" Pipeline):**
   - **8-Symbol (`312.9 µs` @ 27M / `497.0 µs` @ 17M) Sparrow2 Race Micro-Chunks (`S2_DEMOD_FAST_CHUNK = 1u << 24`):** Cuts Sparrow2 AP→Host USB chunk buffering from 32 symbols (`1.252 ms` Wide / `1.988 ms` Narrow) down to 8 symbols (`3,840 B` normal / `4,736 B` with doubts), shaving **`-0.94 ms` (Wide)** and **`-1.49 ms` (Narrow)** off transport latency while keeping all AGC, keep-shift, track-guard, relock, and 32-word `s2_rxlog` timers locked to the 32-symbol super-chunk clock (`OFDM_NO_FAST_CHUNK=1` escape hatch).
   - **Automatic `90 Hz` & `60 Hz` Micro-OLED VOP0 Refresh Parity + Row-Driven Scanout:**
     - `panel_90 = 1` and `panel_rows = 1` enabled by default (`dev.conf` overrideable), locking the Goggles 3 Sony ECX344C Micro-OLED panel directly to **`89.9996 Hz` (`2243 × 1177`)** in `540p90` / `540p90 crop` (eliminating the `100 Hz` `11.2%` uneven 1-in-9 double-frame beat and saving `2.1 ms` mean scanout wait) and **`60.00 Hz` (`3325 × 1191`)** in `720p60` / `540p60` (plus `2×` refresh in `1080p30`).
     - Expanded `video_mode` (`Auto`, `720p60`, `1080p30`, `540p90`, `540p90 crop`, `540p60`) and fixed `mr_symbol` (`MR_MID_FROM = 34..37`) so `Auto` mode cleanly distinguishes `540p90` (`picture_from = 38`) from `1080p30` (`picture_from = 34`) and `540p90 crop` (`picture_from = 55`) in a single frame.
     - Tightened `genlock.h` (`GL_AHEAD = 680 µs`, `GL_HAND = 1750 µs`), verified zero-tear across all 5-minute `+15 ppm` warming-camera Monte Carlo flights (`test/genlock_test.c`).
   - **ARM64 Cortex-A55 NEON Host Fast-Paths:**
     - `view/ofdm_rx_dsp.c`: 32-carrier/iteration NEON nibble unpack (`vshrq_n_u8` + `vzip1q_u8`/`vzip2q_u8`) and vectorized `vcntq_u8` inner/axes doubt counting.
     - `view/upscale.c`: Clamped `g_ygrab`/`g_cgrab` tail window to `sw - 16` (100% NEON `vqtbl1q_u8`, zero scalar tail) plus `2×` row-paired (`twice`) dual-destination stores for `540p90` and `540p60` `16:9` upscaling.
     - `view/screen.c`: `4×`-unrolled user-space `dc cvac` ION row cache clean and exact-height whole-frame cache flush (eliminating full-buffer `DMA_BUF_IOCTL_SYNC` syscalls).

---

## 2. Deployment Commands

### Install Standalone Mod Release (`zv902` Goggles 3 & `zv300` Goggles N3)
From the Tinkerglass `0.5.0` (`sdk ^1.5.0`) CLI directory (with Node 24 on `PATH`):
```bash
# Persistent /vendor install using the full Goggles 3 bundle zip:
node bin/tg.js install --bundle="<path>/tinkerglass-0.5.0-racemode-zv902.zip" --mods=open_ofdm --adb

# Or non-persistent RAM try (reverts cleanly on reboot):
node bin/tg.js dev push --bundle="<path>/tinkerglass-0.5.0-racemode-zv902.zip"
```

### Live Hardware Optical Latency Audit
Per project separation rules (`.agents/rules/optical-g2g-separation.md`), any live `< 15 ms` / `< 10 ms` Glass-to-Glass optical latency claim must be independently measured on physical hardware via `optical-g2g-auditor` (`tools/pixel8_g2g_capture/bench_preflight_calibrate.py` @ `240 fps`).

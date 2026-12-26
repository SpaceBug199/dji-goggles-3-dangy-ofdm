# Help testing

Best is a tester who has **both** goggles: Goggles 3 with this mod, and the video system's own goggles. Both can receive the same quad at the same time, so every comparison is fair.

The steps below are for the Goggles 3. For the Goggles N3 see [BUILD-N3.md](BUILD-N3.md).

## Before you start

- **Fly with the system's own goggles, never with the mod.** The Goggles 3 only lie next to you and record.
- Goggles 3 need firmware `01.00.1600`. [Install the mod](../README.md#install) into memory only: a restart removes it.
- Use 720p60, a channel and a power that are allowed where you are, and set **RF Band** to **Wide**.
- A quad on the bench gets hot: blow air at it, use low power and unplug it between the runs.
- Set **Settings** to `Advanced` to see all settings. After a change of **Engine**, press **BACK** and open the channel again.
- Leave every setting that is not named here at its default.

## The three setups

| | Engine | Also on |
|---|---|---|
| **A** | `E3T` | nothing |
| **B** | `E3T` | *E3T receiver* `v4` |
| **C** | `DSP (recommended)` | nothing (the defaults) |

If you only have time for two, take **A** and **C**.

## Test 1: does it work? (5 minutes)

Quad on the bench, 2 to 3 m away. Open the channel with A, B and C in turn and watch for one minute each. Is there a picture? Does it start every time? Does **BACK** bring the DJI radio back?

## Test 2: latency (15 minutes)

For this test also turn on **Panel at camera rate**, in all setups. Do not record on the goggles.

1. Put the quad on a table, fixed, with its camera towards a white wall. A lamp lights up the wall, not the camera.
2. Put both goggles side by side, both on the quad's channel. Rest a phone so that it sees **one lens of each** and **the lit wall**, all in one picture.
3. Film in slow motion at **240 fps**. Lock focus and exposure.
4. Open the channel and wait **60 seconds**: the panel goes black for a moment while it changes its rate.
5. Switch the lamp off and on 50 times, at uneven times, about one second apart.
6. Do the next setup. **Do not move anything in between.**

Send the clips as they are, not through a messenger that makes them smaller.

## Test 3: reception (3 flights of 2 to 3 minutes)

Turn **Panel at camera rate** off again: with it, the goggles record only 30 pictures a second.

1. Put the Goggles 3 as close as you can to the goggles you fly with, at the same height.
2. Record on **both** goggles.
3. Fly the same route with A, B and C: first near and slow, then near with fast turns and flips, then behind a tree or through a room.
4. Then farther away, in sight and only as far as your own goggles have a good picture.
5. Fly A once more at the end. If it differs from the first time, the place has changed and not the mod.

## IQ recorder

For range and receiver work without flying these goggles: they lie beside you and only record, while you fly on other
goggles (HDZero with its DVR). Goggles 3 only.

1. Unplug USB: while a computer has the SD card, the goggles cannot write to it.
2. Settings → Advanced, **Open channels as: IQ recorder**. Then open OpenOFDM, pick the channel, OK. The page says `READY`: antenna, gain, level, room on the card.
   There is no picture, and the channel you last watched stays the one that is resumed.
3. **OK or Record** starts, the same again stops and saves; repeat as often as you like. While it records the page shows
   the time, size, MB/s and lost samples.
4. **BACK** saves and leaves. Set *Open channels as* back to *Picture* to watch again (on *Simple* it always is).

`engine=IQ recorder` or `iq_rec=1` in `dev.conf` opens the same page from the normal channel list and records at once.

- One antenna (`iq_ant`, default the strongest at the start), the radio ring's 30.72 MS/s as they are, with its
  +500 kHz NCO (the channel at 0 Hz), 8+8-bit I/Q: **61.4 MB/s**, 3.7 GB a minute. A 256 GB card holds about 68 minutes.
  (Not the radio's own 27 MS/s: with L1C's rate word at 27000000 the ring never starts, measured 2026-12-23.)
- Files in `OpenOFDM/` on the card: `IQ_NNNN.iqp` (and `IQ_NNNN_2.iqp`, ... every 3.9 GB: one stream, `cat` joins them)
  and `IQ_NNNN.json` (frequency, antenna, gain, start time UTC, every gain change with its sample, what was lost).
- An `.iqp` is the radio's frames back to back, as `OFDM_DUMP` writes them: a 16-byte header (`struct iqp_frame_hdr`,
  [`view/iq_pack.h`](../view/iq_pack.h)) with the frame's shift and the samples lost before it, then int8 I, int8 Q a
  sample (fmt 12, `IQ88_30M`). `open_ofdm_view --replay IQ_0001.iqp` reads that format with E3T, resampling to 27 MS/s
  (host test: the 30.72 MS/s IQ88 frames decode; the replay command itself not yet run on a recording).
- [`tools/iq2cs16.py`](../tools/iq2cs16.py) makes plain samples of it, lost ones as zeros so the time is kept:
  `-f demod` is `open_ofdm_view demod-batch <file> --ant1 --offset 0` input (8 bytes a sample at 27 MS/s, resampled
  225/256, the antenna in both slots), `-f cs16` / `cs8` / `cf32` at the file's 30.72 MS/s for other tools; `--start`/`--seconds` cut a window, `--info` only summarizes.
- The log has a line every 2 s: `iq rec: card .. MB/s, radio .. MS/s; queue .. of .. MB (fullest ..); dropped ..`.
  Frames are dropped only when the card stands still longer than the queue holds (`iq_ram_mb`, 48 MB: 0.8 s); if it keeps
  dropping, the card is too slow for 61.4 MB/s: try `iq_bits=6` (6+6 bits resampled to 27 MS/s on the radio's second
  core, 40.5 MB/s; that single-antenna path is untested on the goggles).
- Check in the log: `the radio sends fmt 12 (8+8 bits, 30.72 MS/s)`, then `usb/2s=` about 3870 frames with `ovr=0
  rlost=0`. Seen on the Goggles 3 (2026-12-24): 3873 frames, nothing lost, `cyc=13.8 ucyc=1.4` of about 20 cycles a sample.
  Recordings of 28 s and 15 s went to the card at 58 to 62 MB/s: longest write 147 ms, at most 17 of the 48 MB queued,
  no frame missing in the files. Not yet: one of a flying quad, and `demod-batch` on a recording from the goggles.

## IQ stream

Raw samples, telemetry and logs live to a phone or a computer (TGIQ protocol, [`view/iq_capture.h`](../view/iq_capture.h)),
with an app that speaks it. The client can also fetch the log files of the power-on session.

- Settings → Advanced, **Open channels as: IQ stream**, then pick the channel in OpenOFDM: no picture; the app can change channel, gain and format.
- **Stream IQ while watching** (settings, Advanced, off by default): the picture stays, the engine is E3T, the app cannot retune.
- It goes over USB-C. For Wi-Fi set `iq_net=1` in `dev.conf`, only in a network you trust: there is no password.
- The logs can hold more than radio data (the goggles' system log, device details): look at them before you pass them on.

## Reading the receiver log

Each live or IQ capture session in `open_ofdm.log` starts with the installed plugin version and the goggles' UTC time.
Each Sparrow2 load attempt records its own start time and image name, including retries.

```text
==== open_ofdm version=0.2.3 utc=2026-12-24T16:30:01Z
open_ofdm: Sparrow2 load image=ap_ofdm4.bin utc=2026-12-24T16:30:02Z
```

The version comes from the Tinkerglass install index. An unavailable version or unset clock appears as `unknown`.
The viewer build date identifies when the code was compiled.

## What to send

- The recordings of both goggles and the clips, named by setup (`A`, `B`, `C`)
- Goggles firmware, the VTX, camera, channel and power, and which antennas each pair of goggles has
- The log, under **Home → OpenOFDM log**. Look through it before you send it
- What you saw yourself: breakup, freezes, delay, anything strange

Post it on [Discord](https://discord.gg/6zQ3ApQqKN) or as an [issue](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/issues). "It did not work" helps too.

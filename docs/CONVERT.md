# Lossless recordings to a video, on the goggles

**State: built and tested on a computer, never run on goggles.** Nothing of it is offered until the video encoder was
seen working outside DJI's media server. On a computer, `tools/cells2video.py` does the same job today.

What it does: reads `OFDM_nnnn.cells` from the card, hides broken blocks as *Glitch cleanup* is set, draws the OSD in,
makes the pixels square, encodes, and writes the video next to the recording. The recording is only ever read.

## Try it

1. Run the [probe](#the-probe) first.
2. Put `convert=1` into [`dev.conf`](SETTINGS.md#development-devconf). The channel list then has **Convert** in its side
   list, below Lowband. The last recording is on top; OK converts it, BACK stops.

| `convert=` | Makes | With |
|---|---|---|
| `1`, `auto` | `.mp4`, or `.mov` if the H.264 encoder cannot be had | `h264`, then `jpeg` |
| `h264` | `.mp4` (H.264) | the goggles' encoder through OpenMAX (`view/venc_omx.c`) |
| `jpeg` | `.mov` (Motion JPEG) | the processor (`view/jpeg_sw.c`) |
| `ienc` | `.mov` (Motion JPEG) | the goggles' JPEG encoder (`view/venc_ienc.c`), as the AVI recorder on the N3 |

A Motion JPEG file is **not an MP4** and is never called one: the pages say MOV.

By hand, over USB: `open_ofdm_view convert --last --backend jpeg` (all options: `view/convert_run.h`).

## The menu, once an encoder works

The menu of `mod.json` cannot depend on `dev.conf`, so its entry is added only then. Directly below OpenOFDM (210), with
the entries after it moved down by one:

```json
{ "label": "Convert last recording", "subtitle": "Lossless recording to MP4", "run": "convert", "kind": "app", "priority": 211 }
```

In `channels.c`, `g_side` then starts at 4. Check `python3 tools/test/test_manifest_size.py`.

## How it behaves

- **Rate:** every picture goes where its time stamp puts it at the camera's 60, 90 or 30 a second, as in `tools/cells.c`
  (both use `view/cells_read.h`). Missing pictures show the last one; a hole of more than 60 s is left out.
- **Size:** 1280x720, 960x536 (540p), 1920x1080. The recording does not say if the camera was 4:3; it is taken for 16:9.
- **Colours:** H.264 in BT.709, limited range; JPEG as the camera sends them (BT.601, full range).
- **Files:** `OFDM_0006.mp4`; if there is one, `OFDM_0006-v2.mp4`. Above 3.9 GB it goes on in `_2`. It is `.part` until it is
  whole. Stop, error or a full card leave nothing; what a crash left is deleted at the next start.
- **Refused:** while OpenOFDM or Analog receives, while DJI's recorder writes, battery below 20 % and not charging, not
  enough space (300 MB stay free), a second conversion.
- **Ended:** when one of these begins, battery below 10 %, card full or gone. OpenOFDM opened meanwhile wins.
- **Waits:** from 80 °C on the hottest sensor until 72 °C. **These two numbers are guesses**, to be set from a real run.
- A battery level or temperature that cannot be read does not stop it; the log says so.

## The encoders compared

Measured on an Apple M5 Pro, one thread, 1199 pictures of a real, noisy 720p60 night flight. PSNR is luma against the
picture that went in. The columns for the goggles are **estimates**: 18 times the Mac's time, from decoding (0.54 ms on the
Mac, some 10 ms on a core of the goggles), spread over four cores where the encoder can.

| | Mac, a picture | Size a minute | PSNR | Goggles, a minute of 720p60 | Plays |
|---|---|---|---|---|---|
| **Hardware H.264** (OpenMAX) | not run | 125 MB as set (16.6 Mbit/s) | not known | not known; reading and drawing alone about 20 s on four cores | everywhere |
| **Hardware JPEG** (`ienc`) | not run | about 470 MB (N3: 130 KB a picture, synthetic) | not known | as above; the encoder took about 1 ms of processor on the N3 | as JPEG |
| **Processor JPEG**, quality 85 | 2.1 ms | 460 MB | 44.7 dB | about 1 min | QuickTime, VLC, editors; many phones and web pages do not |
| Processor JPEG, quality 75 | 1.9 ms | 342 MB | 41.7 dB | about 1 min | the same |
| x264 `ultrafast` | 3.4 ms | 123 MB | 39.4 dB | 1 to 1.5 min | everywhere |
| x264 `veryfast` | 12.9 ms | 124 MB | 40.8 dB | 4 to 5 min | everywhere |
| minih264, speed 10 | 2.4 ms | 111 MB | 37.2 dB | 2 to 3 min (one thread) | everywhere |

The recording itself is 620 MB a minute.

- **x264** is GPL-2.0-or-later, which this mod's AGPL-3.0 can take, but the source is large. **openh264** (BSD-2) was not
  measured. **minih264** is one CC0 file of 12,000 lines and the worst picture here. H.264 is also covered by patents,
  whoever writes the encoder. None of the three is in the repository.
- **Recommendation:** hardware H.264 if the probe says yes. If not, x264 `ultrafast` as a library of its own is the way to a
  real MP4 on the goggles; Motion JPEG is only the stopgap that works without it.

Checked: ffmpeg and macOS' own player framework (QuickTime's) decode every picture of a 70 s Motion JPEG `.mov` from this
converter, and of `.mp4` files whose H.264 came from x264 and minih264 through `view/mov_write.c`.

## The probe

`tools/venc_probe` answers the open question. It is one program for the USB shell of both goggles; nothing is installed.

```sh
ANDROID_NDK_HOME=<Android SDK>/ndk/28.2.13676358 tools/venc_probe/build.sh <tinkerglass checkout> <output folder>
cd <output folder>
D=/data/local/tmp/vprobe
adb -d shell "mkdir -m 700 $D" && adb -d push venc_probe $D/ && adb -d shell "chmod 700 $D/venc_probe"
```

**Stage 1, only looks.** Opens no device, loads no library:

```sh
adb -d shell "$D/venc_probe look" | tee look.txt
```

It lists the device nodes with owner and label, the libraries' exports for `venc`, `ienc` and `OMX` (read from the file), DJI's
own test tools, who has the encoder open, its interrupts, memory and temperatures. Go on only if `libOmxCore.so` has
`OMX_Init` and `OMX_GetHandle`, and `libOmxVC8000Enc.so` is there.

**Stage 2, encodes.** OpenOFDM, Analog and DJI's live view closed, no recording. In this order, each only if the one before
said `RESULT ... ok` (the first: `opens and closes`):

```sh
adb -d shell "cd $D && timeout 90 ./venc_probe encode --yes --codec h264 -n 0"      # open, port data, close
adb -d shell "cd $D && timeout 90 ./venc_probe encode --yes --codec h264 -n 5"
adb -d shell "cd $D && timeout 90 ./venc_probe encode --yes --codec h264 -n 300"    # speed
adb -d shell "cd $D && timeout 90 ./venc_probe encode --yes --codec jpeg -n 60"     # N3 known to work; Goggles 3 not
adb -d shell "cd $D && timeout 90 ./venc_probe encode --codec sw -n 120"            # the processor, for the estimates above
adb -d shell "$D/venc_probe look" | tee after.txt                                    # nothing of ours still open
adb -d pull $D/venc_probe.mp4 . ; adb -d pull $D/venc_probe.h264 .
adb -d shell "rm -r $D; ls -A /data/local/tmp"
```

Then see that DJI's own recording still works. If it does not: restart the goggles.

The work is done in a child process. If it hangs it is ended after 30 s and more, and the kernel closes its devices.
Whether the encoder's firmware takes a hard end well is not known: that is why `-n 0` comes first.

**Is the picture right?** On the computer (the first line builds the same pictures; about 40 dB is good, below 25 means a wrong
stride or colour order):

```sh
./venc_probe-host pattern -n 300 > p.nv12
ffmpeg -i venc_probe.mp4 -f rawvideo -pix_fmt nv12 -s 1280x720 -framerate 60 -i p.nv12 \
  -lavfi "[0]settb=1/60,setpts=N,format=yuv420p[a];[1]settb=1/60,setpts=N,format=yuv420p[b];[a][b]psnr" -f null -
```

### What the answers mean

| Seen | Then |
|---|---|
| H.264 `ok`, PSNR good | `convert=h264` in `dev.conf`, a real recording, then the menu entry |
| `OMX_GetHandle` fails, or `open` never ends | the media server keeps the encoder, or it needs a service first: see below |
| `ports are not as expected`, `not the standard's` | the component differs from OpenMAX 1.1: `look.txt` and the `omx:` lines tell where |
| works in the shell, not from the menu | SELinux: apps run as `u:r:dji_services:s0`; read the denials in the kernel log |
| only `--codec jpeg` works | `convert=ienc`: a `.mov`, no MP4 |

**If OpenMAX does not give the encoder**, the other way is DJI's HAL (`duss_hal_*`, device names `/dev/venc0`, `/dev/venc3`), as
for JPEG. Its structures are **not known**; none are guessed here. They have to be read from these files, pulled for that
purpose and kept out of the repository: `/system/lib64/libduml_vcodec.so`, `libvenc_util.so`, `libduml_hal.so`,
`libOmxVC8000Enc.so`, `/system/etc/omx_config.json`, `codec_debug_conf.json`, and any `/system/bin/test_*enc*` that stage 1 lists.
To derive: the attach/detach pair of the H.264 encoder, its start configuration, the stream struct's offsets (address,
length, valid, key picture), how SPS and PPS come out, and how to ask for a key picture.

## Still open

- Everything on goggles: encoder, speed, heat, battery, the card's speed for reading and writing at once.
- Whether the goggles go to sleep during a long conversion. `stock_ui.c` keeps them awake while the viewer runs; the
  converter does not hold that yet.
- The JPEG encoder's structures are proven on the N3 only.

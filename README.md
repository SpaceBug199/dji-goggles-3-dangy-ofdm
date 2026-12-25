# OpenOFDM for DJI Goggles 3 and Goggles N3

**A [tinkerglass](https://github.com/tinkerglass-org/tinkerglass) mod that lets DJI Goggles 3 and Goggles N3 receive HDZero-compatible 5.8 GHz OFDM digital video, with the goggles' own radio. No extra receiver, no soldering.**

[![Discord](https://img.shields.io/badge/Discord-join%20us-5865F2?logo=discord&logoColor=white)](https://discord.gg/6zQ3ApQqKN)
![Status](https://img.shields.io/badge/status-experimental-orange)

<a href="docs/media/demo.mp4"><img src="docs/media/demo.jpg" alt="Demo video: a flight seen through the goggles" width="480"></a>

*Click for the demo video. Music: ZERTAL, "pyro - slowed" (not covered by this repository's license).*

> [!CAUTION]
> **Experimental. Do not rely on it for flying.** The picture can break up, freeze or disappear at any time. No warranty.

## What's new in v0.2.4

*In testing on the `dev` branch, not released yet: the catalog still has v0.2.3. [Try it now](docs/INSTALL.md#c-try-the-dev-branch).*

| | |
|---|---|
| <img src="docs/media/readme/channels.png" alt="The new channel list"> | <img src="docs/media/readme/recordings.jpg" alt="The Recordings page with small pictures of every recording"> |
| **New menu.** One look for all pages. Picture, OSD and Recordings are in the channel list. | **Recordings.** Watch your flights in the goggles, export them as MP4, delete them. No computer needed. |
| <img src="docs/media/readme/picture.png" alt="The Picture page with sliders and a sample"> | <img src="docs/media/readme/osd.png" alt="The OSD page with a sample"> |
| **Picture.** Natural, Vivid, Night, Sun or your own colours. While watching: push the joystick right. | **OSD.** Size, position, brightness, fonts from the SD card, and hide what you do not need. |

- **Analog and OpenOFDM** hand the radio to each other: pick a channel in the other one, no restart (j4sper).
- **Native (1:1) picture** keeps the low latency path: about 1.5 ms later than fullscreen, before about 15 ms.
- **Panel follows the camera** (koorya, Advanced, off by default): the latency no longer creeps up during a long flight.
- **DSP 16-bit (test)** engine (earlynerd): finer samples from all 4 antennas.
- **Goggles N3** (DoTheDIY): finds a weak signal again after a loss, shows a damaged picture instead of a frozen one, calmer colours.
- **For testers:** IQ recorder, IQ stream (Spacebug), sync offset and manual resync (j4sper).

The menus as on a Goggles 3; the flights in the pictures are drawn samples. New in v0.2.3 were +15 dB reception on the Goggles 3, the Goggles N3, 540p90 and the last picture staying on signal loss. All changes: [CHANGELOG.md](CHANGELOG.md)

## Supported goggles

| Goggles | Firmware | Platform | State |
|---|---|---|---|
| DJI Goggles 3 | **01.00.1600** | `zv902` | Experimental. Released builds, flown |
| DJI Goggles N3 | **01.00.0900** | `zv300` | **Extremely experimental.** Test flights, glitchy at times: [Goggles N3](#goggles-n3) |

Any other firmware is not supported. Do not update or downgrade the goggles for this mod.

## What you need

- One of the goggles above
- An HDZero VTX (720p60 tested most)
- A computer with Chrome, Edge or Brave and a USB cable

## Install on Goggles 3

This section is for the Goggles 3. For the N3 see [Goggles N3](#goggles-n3).

Read tinkerglass' [safety notes](https://github.com/tinkerglass-org/tinkerglass/blob/main/docs/safety.md) first. There is no known way to reflash Goggles 3 if something goes badly wrong.

**Easiest: from the tinkerglass mod catalog**

<img src="docs/media/readme/catalog.png" alt="The mod in the tinkerglass catalog" width="260" align="right">

1. Open <https://dev.tinkerglass.org/app/> and connect the goggles by USB. Install tinkerglass (or update to the version it offers).
2. **More → Developer mode** on, then tick **Show and install untrusted mods** (only for this page visit).
3. **Mods**: find **OpenOFDM** (from fpvdangy), pick the newest version and install. **Try** keeps it until the next restart.
4. On the goggles: **Apps → OpenOFDM**, pick your channel or press **Scan** (v0.2.3: *Scan Now*). **BACK** leaves the mod and brings the DJI radio back.

dev.tinkerglass.org is tinkerglass' development build; *untrusted* means not reviewed by tinkerglass yet.

**Or on tinkerglass 0.4.0 (tinkerglass.org):** download `tinkerglass-0.4.0-open-ofdm-0.2.3.zip` from the [latest release](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/releases/latest) (tinkerglass 0.4.0 with the mod built in), run `node serve.mjs`, open <http://localhost:5199/app/>, turn on Developer mode and tick OpenOFDM.

Step by step: [docs/INSTALL.md](docs/INSTALL.md)

## Settings

<img src="docs/media/readme/settings-simple.png" alt="The Simple settings on the goggles" width="420">

On the goggles: **More → tinkerglass → Mods → OpenOFDM**. **What do these do?** on that page explains them.

| Setting | Options | Start with |
|---|---|---|
| **Settings** | Simple / Advanced | Simple |
| **Engine** | DSP / DSP 16-bit (test) / E3T | DSP (recommended) |
| **Recording** | Off / DJI 30 fps / Lossless 60 fps / Both | Lossless 60 fps |
| **Start recording** | Switch or button / Automatic | Switch or button |
| **Resume last channel** | On / Off | On |
| **OSD** | On / Off | On |
| **HUD** | Position of the reception strip, or Off | Center |
| **On signal loss** | How long the last picture stays | Last picture 8 s |
| **Video mode** | Auto / 720p60 / 1080p30 / 540p90 | Auto |
| **Picture** | 16:9 Fullscreen / Native (1:1) / Camera aspect ratio | 16:9 Fullscreen |
| **Picture look** | Natural / Vivid / Night / Sun / Custom | Natural |

- **DSP** decodes on the radio chip with all 4 antennas: lowest latency, cleanest picture in flight tests.
- **E3T** decodes on the goggles' processor: about 10 ms more latency, needed for 540p60 / narrow band.

All settings: [docs/SETTINGS.md](docs/SETTINGS.md)

## Record, watch, get an MP4

**Record.** Press the Record button while you watch a channel (OK on the N3), or use [a switch on your radio](docs/SETTINGS.md#record-with-a-switch-on-your-radio). **Lossless 60 fps**, the default, saves every received picture to the SD card: folder `OpenOFDM`, files `OFDM_0001.cells`, about 620 MB a minute. Use a fast card.

**On the goggles (Goggles 3, new in v0.2.4).** No computer, no tools:

1. Unplug the USB cable. While it is in, the computer has the SD card.
2. **Apps → OpenOFDM → Recordings**. **OK** plays the marked recording: pause, 5 seconds back or on, frame by frame, 1/4 to 4 times the speed.
3. Press **right**, choose **Export MP4**, and keep the goggles on. A 70-second flight took a bit over 2 minutes.
4. The video is on the card beside the recording: `OpenOFDM/OFDM_0001.mp4`, 60 fps, about 125 MB a minute, with your OSD as set on the OSD page. The recording stays until you delete it.

| Watch | Export MP4 |
|---|---|
| <img src="docs/media/readme/player.jpg" alt="A recording playing in the goggles"> | <img src="docs/media/readme/export.jpg" alt="An export at 58 percent"> |

**On a computer (v0.2.3, Goggles N3, or many files at once).** Put the card into the computer, get this repository and [ffmpeg](https://ffmpeg.org/download.html), then:

```bash
python3 tools/cells2video.py
```

It finds the card and writes `OpenOFDM-videos/OFDM_0001.mp4` and so on; the card is only read. It needs a C compiler (macOS: `xcode-select --install`; Linux: `build-essential`; Windows: run it in WSL). Options such as `--small`, `--no-osd` and `--look vivid`: [tools/README.md](tools/README.md#cells2videopy-lossless-recordings-to-mp4-the-easy-way).

**DJI 30 fps** makes a normal video at once, in 30 fps. **Both** records the two together, but DJI's file often breaks up then.

## Goggles N3

> [!WARNING]
> **Extremely experimental.** It flies in tests, but the picture glitches at times
> and range is shorter than on the Goggles 3. It can freeze, show no picture or need a reboot. For testers who send logs: do not rely on it.

Each release has an N3 zip for testers (`tinkerglass-mod-zv300.zip`); it installs only on an N3. The Recordings page is not on the N3 yet: use `cells2video.py`. What works, what does not, how it differs from the Goggles 3 and how to build it: [docs/N3.md](docs/N3.md) and [docs/BUILD-N3.md](docs/BUILD-N3.md).

## Results

Goggles 3 (for the N3 see [docs/N3.md](docs/N3.md)):

- **Latency:** about 3 ms behind the HDZero Goggle 2 on the same flashes (own bench +2.6 ms with lossy DVR, Spacebug's LED bench +2.6 ms).
- **Drift:** without *Panel follows the camera* the latency grows by about 0.4 ms a minute; with it, none in 30 minutes ([koorya's bench](https://lab.kdf.kz/tinkerglass/open_ofdm/0.2.4-panel-follow/)).
- **In flight (R5, DSP):** 88 % of 2-second windows with a clean picture.
- Small tests on few goggles: take them as a rough guide.

Details: [docs/RESULTS.md](docs/RESULTS.md) · [docs/MEASUREMENTS.md](docs/MEASUREMENTS.md) · Help testing: [docs/TESTING.md](docs/TESTING.md)

## For AI agents

Read [AGENTS.md](AGENTS.md) first.

## More

- [Integrating into tinkerglass](docs/TINKERGLASS.md)
- [Technical notes](docs/TECHNICAL.md): how reception works, logs, command line
- [Tools](tools/README.md): recordings to video on a computer, repair recordings, measure latency
- **Help:** ask on [Discord](https://discord.gg/6zQ3ApQqKN) with your goggles firmware, VTX, camera, video mode, channel and the log (**Home → OpenOFDM log**; look through it before you post it).

## Credits

**Where it comes from**

- **[yi5 / 0x796935](https://github.com/0x796935)**: started this mod and wrote the E3T engine.
- **[earlynerd](https://github.com/earlynerd)**: the DSP engine with all 4 antennas, reception and recovery, 16-bit samples ([#14](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/14)). This repository comes from [their fork](https://github.com/earlynerd/tinkerglass-mod-open-ofdm).

**Contributors**

- **[Spacebug](https://github.com/SpaceBug199)**: [early HDZero video on Goggles 3](https://www.reddit.com/r/hackg3/comments/1ym4q04/), radio and panel fixes, latency benches, IQ stream ([#1](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/1), [#13](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/13)).
- **[DoTheDIY](https://github.com/apoorv1in)**: the Goggles N3 port and its test flights ([#3](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/3), [#5](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/5), [#6](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/6), [#11](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/11), [#12](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/12)).
- **[j4sper](https://github.com/j4sper-FPV)**: switch from Analog, display resync, menu and log improvements, a lot of testing on G3 and N3 ([#2](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/2), [#7](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/7), [#15](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/15), [#16](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/16)).
- **[koorya](https://github.com/koorya)**: brought the Analog mod's panel clock sync to OpenOFDM, [latency measurements](https://lab.kdf.kz/).
- **[FLORIANSV35](https://github.com/FLORIANSV35)**: the OPENOFDM row in *Select Aircraft*.
- **[basil2fxs](https://github.com/basil2fxs)**: fuzz tests, binary check, resampler fixes ([#8](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/8)).
- **Testing and feedback:** laker, Mad, theyamasaur, Harddrive, poopee256, caakkcne, fpv_am, nemanjan00, theone and everyone else on [Discord](https://discord.gg/6zQ3ApQqKN).

**Built on**

- **Decoder:** [Auburn/fpvDROID](https://github.com/Auburn/fpvDROID) and [gilankpam/kepyur](https://github.com/gilankpam/kepyur) (`GPL-2.0`).
- **Platform:** [tinkerglass](https://github.com/tinkerglass-org/tinkerglass) by zuim and contributors. The way to DJI's recorder and to the panel's clock is from its [Analog mod](https://github.com/tinkerglass-org/tinkerglass-mod-analog) by MacieGx, yi5, LAP87 and others.
- **Radio:** [OpenDJI](https://github.com/LAP87/OpenDJI) by LAP87 and contributors (receive hook, radio bring-up); Sparrow2 DSP tracking work by [lukdmine](https://github.com/lukdmine).
- **Goggles N3:** Analog mod PR #33 (addresses), [OpenN3Display](https://github.com/nitinbngowda/OpenN3Display) by nitinbngowda (seize gate, scan slot), [TamairNV/analog-n3](https://github.com/TamairNV/analog-n3) (DSP boot through L1C, `GPL-3.0-or-later`).
- **OSD font:** [betaflight-configurator](https://github.com/betaflight/betaflight-configurator) (`GPL-3.0`).

Something missing or wrong here? Tell us on Discord or open an issue. File by file: [NOTICE](NOTICE).

## License

`AGPL-3.0-or-later`: see [LICENSE](LICENSE), [NOTICE](NOTICE) and [THIRD-PARTY-NOTICES](licenses/THIRD-PARTY-NOTICES). The decoder files in `view/ofdm_*` are ported from fpvDROID and kepyur (`GPL-2.0`). This repository is a modified version of [earlynerd/tinkerglass-mod-open-ofdm](https://github.com/earlynerd/tinkerglass-mod-open-ofdm), a fork of the mod that yi5 started; NOTICE lists what came from where.

- **Receive-only, RAM-only:** nothing is written to flash and all transmit paths stay off. Leaving the mod or restarting the goggles restores the stock radio. You are responsible for hardware safety and local RF rules.
- **No affiliation:** not affiliated with, endorsed by or supported by DJI, HDZero or any other maker. Product names and trademarks belong to their owners.
- **No third-party firmware:** the repository contains no firmware files, keys or artwork of DJI or of a video system's maker. Where the stock `l1c.img` is used, it is the one already on the user's goggles, in RAM.

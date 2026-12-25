# OpenOFDM for DJI Goggles 3 and Goggles N3

**A [tinkerglass](https://github.com/tinkerglass-org/tinkerglass) mod that lets DJI Goggles 3 and Goggles N3 receive HDZero-compatible 5.8 GHz OFDM digital video, with the goggles' own radio. No extra receiver, no soldering.**

[![Discord](https://img.shields.io/badge/Discord-join%20us-5865F2?logo=discord&logoColor=white)](https://discord.gg/6zQ3ApQqKN)
![Status](https://img.shields.io/badge/status-experimental-orange)

<a href="docs/media/demo.mp4"><img src="docs/media/demo.jpg" alt="Demo video: a flight seen through the goggles" width="480"></a>

*Click for the demo video. Music: ZERTAL, "pyro - slowed" (not covered by this repository's license).*

> [!CAUTION]
> **Experimental. Do not rely on it for flying.** The picture can break up, freeze or disappear at any time. No warranty.

## What's new in v0.2.3

- **+15 dB reception on the Goggles 3** (earlynerd): the receive amplifiers are really on now. Flown side by side with an HDZero Goggle 2: at 200 mW about as good as the previous version at 1 W.
- **Goggles N3 support** (extremely experimental), by DoTheDIY.
- **540p90**: 90 Hz panel and 90 fps recording, new **Video mode** setting.
- **On signal loss** the last picture stays instead of jumping to the search page.
- **Cleaner picture**: the diagonal stripes of broken blocks are hidden; new *Hide (cells)* option.
- **DJI's camera view** (double tap) works while OpenOFDM runs, and the top bar no longer blinks.
- **Picture** setting in the Simple menu (j4sper).

All changes: [CHANGELOG.md](CHANGELOG.md#v023--earlynerds-lna-fix-goggles-n3-extremely-experimental)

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
3. **Mods**: find **OpenOFDM** (from fpvdangy), pick the newest version (**v0.2.3**) and install. **Try** keeps it until the next restart.
4. On the goggles: **Apps → OpenOFDM**, pick your channel or press **Scan Now**. **BACK** leaves the mod and brings the DJI radio back.

dev.tinkerglass.org is tinkerglass' development build; *untrusted* means not reviewed by tinkerglass yet.

**Or on tinkerglass 0.4.0 (tinkerglass.org):** download `tinkerglass-0.4.0-open-ofdm-0.2.3.zip` from the [latest release](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/releases/latest) (tinkerglass 0.4.0 with the mod built in), run `node serve.mjs`, open <http://localhost:5199/app/>, turn on Developer mode and tick OpenOFDM.

Step by step: [docs/INSTALL.md](docs/INSTALL.md)

## Settings

<img src="docs/media/readme/settings-simple.png" alt="The Simple settings page on the goggles" width="420">

| Setting | Options | Start with |
|---|---|---|
| **Settings** | Simple / Advanced | Simple |
| **Engine** | DSP / DSP 16-bit (test) / E3T | DSP (recommended) |
| **Recording** | Off / DJI 30 fps / Lossless 60 fps / Both | Lossless 60 fps |
| **Start recording** | Switch or button / Automatic | Switch or button |
| **Resume last channel** | On / Off | On |
| **OSD** | On / Off | On |
| **HUD** | Position of the reception strip, or Off | Your choice |
| **Picture** | 16:9 Fullscreen / Native (1:1) / Camera aspect ratio | 16:9 Fullscreen |

- **DSP** decodes on the radio chip with all 4 antennas: lowest latency, cleanest picture in flight tests.
- **E3T** decodes on the goggles' processor: about 10 ms more latency, needed for 540p60 / narrow band.

Advanced settings: [docs/SETTINGS.md](docs/SETTINGS.md)

## Your recordings as videos

**Lossless 60 fps** is the default: the goggles write every received picture to the SD card (folder `OpenOFDM`, about 620 MB a minute, use a fast card). On the Goggles 3, **Apps → OpenOFDM → Recordings** plays these `.cells` files and exports them as MP4. On a computer, one command turns them into normal MP4 videos on your computer, at the camera's rate (60 fps; 90 fps for 540p90, about 550 MB a minute), with the OSD in it:

1. Put the goggles' SD card into your computer.
2. Get this repository (`git clone` or **Code → Download ZIP**) and install [ffmpeg](https://ffmpeg.org/download.html) (macOS: `brew install ffmpeg`, Linux: `sudo apt install ffmpeg build-essential`).
3. In the repository's folder run:

```bash
python3 tools/cells2video.py
```

It finds the card by itself, builds its converter the first time (needs a C compiler: macOS `xcode-select --install`), and writes `OpenOFDM-videos/OFDM_0001.mp4` and so on. The card is only read. Options: `-o FOLDER`, `--small` for sharing, `--no-osd`, `--raw` (broken blocks as received, for comparing reception), `--list`. Windows: run it in WSL (Ubuntu), the card is `/mnt/d` or similar.

*Both* (DJI's own recorder and lossless at the same time) is still there, but DJI's recording often breaks up then; use it only if you need the DJI file. More: [tools/README.md](tools/README.md#cells2videopy-lossless-recordings-to-mp4-the-easy-way).

## Goggles N3

> [!WARNING]
> **Extremely experimental.** Test flights have been done, but the picture glitches at times, and the v0.2.3 build itself
> has not run on an N3 yet. It can freeze, show no picture or need a reboot. For testers who send logs: do not rely on it.

Each release has an N3 zip for testers (`tinkerglass-mod-zv300.zip`); it installs only on an N3. What works, what does not, how it differs from the Goggles 3 and how to build it: [docs/N3.md](docs/N3.md) and [docs/BUILD-N3.md](docs/BUILD-N3.md).

## Results

Goggles 3 (for the N3 see [docs/N3.md](docs/N3.md)):

- **Latency:** about 3 ms behind the HDZero Goggle 2 on the same flashes (own bench +2.6 ms with lossy DVR, Spacebug's LED bench +2.6 ms).
- **In flight (R5, DSP):** 88 % of 2-second windows with a clean picture.
- Small tests on few goggles: take them as a rough guide.

Details: [docs/RESULTS.md](docs/RESULTS.md) · [docs/MEASUREMENTS.md](docs/MEASUREMENTS.md) · Help testing: [docs/TESTING.md](docs/TESTING.md)

## For AI agents

Read [AGENTS.md](AGENTS.md) first.

## More

- [Integrating into tinkerglass](docs/TINKERGLASS.md)
- [Technical notes](docs/TECHNICAL.md): how reception works, logs, command line
- [Tools](tools/README.md): lossless recordings to video, repair recordings, measure latency
- **Help:** ask on [Discord](https://discord.gg/6zQ3ApQqKN) with your goggles firmware, VTX, camera, video mode, channel and the log (**Home → OpenOFDM log**; look through it before you post it).

## Credits

**Where it comes from**

- **[yi5 / 0x796935](https://github.com/0x796935)**: started this mod. The first version for the goggles and the E3T demodulator are theirs, and most of the code still is.
- **[earlynerd](https://github.com/earlynerd)**: carried it on in [their fork](https://github.com/earlynerd/tinkerglass-mod-open-ofdm), which this repository comes from. The DSP engine on the Sparrow2 radio chip with all 4 antennas, much of the reception and recovery work since, and 16-bit samples ([#14](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/14)).

**Contributors**

- **[Spacebug](https://github.com/SpaceBug199)**: had HDZero video running on Goggles 3 on their own early on ([r/hackg3](https://www.reddit.com/r/hackg3/comments/1ym4q04/)) and joined forces. Radio and panel fixes, Setup D, the latency benches (LED and phototransistor) and their measurements ([#1](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/1)), the IQ stream ([#13](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/13)).
- **[DoTheDIY](https://github.com/apoorv1in)**: the Goggles N3 port: DSP engine, receive amplifiers, finding a weak signal again, AVI recording and colours, with test flights and side-by-side videos ([#3](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/3), [#5](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/5), [#6](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/6), [#11](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/11), [#12](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/12)).
- **[koorya](https://github.com/koorya)**: brought the Analog mod's way of keeping the panel's clock on the camera's to OpenOFDM, so the delay no longer creeps; [latency measurements](https://lab.kdf.kz/) picture by picture.
- **[j4sper](https://github.com/j4sper-FPV)**: switching from Analog to OpenOFDM ([#2](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/2)), *Picture* in the Simple menu ([#7](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/7)), display resync and sync offset ([#15](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/15)), version and time in the log ([#16](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/16)); range tests of G3 and N3 against HDZero goggles.
- **[FLORIANSV35](https://github.com/FLORIANSV35)**: the OPENOFDM row in DJI's *Select Aircraft* menu.
- **[basil2fxs](https://github.com/basil2fxs)**: fuzz tests, the check that rebuilds the shipped binaries, resampler fixes ([#8](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/8)).

**Testing and feedback on [Discord](https://discord.gg/6zQ3ApQqKN)**

- **laker**: first 540p90 report, with log and recording; found that Analog did not hand over the radio.
- **Mad**: independent latency measurements of 720p60 and 540p90.
- **theyamasaur**: N3 side by side with an HDZero monitor. **Harddrive**: about 20 packs indoors on two versions.
- **poopee256**, **caakkcne**, **fpv_am**: logs and reports on Analog switching, SD cards, 540p90 and the Native picture.
- **nemanjan00**: found the manifest too large for tinkerglass, install notes. **theone**: a finding on the receive amplifiers.
- And everyone else who flies it and sends logs.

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

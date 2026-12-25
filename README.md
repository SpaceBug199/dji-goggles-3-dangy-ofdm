# OpenOFDM for DJI Goggles 3 and Goggles N3

**Watch HDZero-compatible digital video on your DJI goggles, with their own radio. No extra receiver, no soldering.**

[![Discord](https://img.shields.io/badge/Discord-join%20us-5865F2?logo=discord&logoColor=white)](https://discord.gg/6zQ3ApQqKN)
![Status](https://img.shields.io/badge/status-experimental-orange)

<a href="docs/media/demo.mp4"><img src="docs/media/demo.jpg" alt="Demo video: a flight seen through the goggles" width="560"></a>

*Click for the demo video.* OpenOFDM is a mod for [tinkerglass](https://github.com/tinkerglass-org/tinkerglass), a free mod platform for DJI goggles that you install from your browser.

> [!CAUTION]
> **Experimental. Do not rely on it for flying.** The picture can break up, freeze or disappear at any time. There is no known way to reflash Goggles 3 if something goes badly wrong. No warranty.

## Features

- **Low latency:** about 3 to 5 ms behind an HDZero Goggle 2, [measured side by side](docs/RESULTS.md).
- **All 4 antennas** of the Goggles 3 work together for a steadier picture.
- **720p60 and 540p90**, 4:3 and 16:9 cameras. 540p60 and 1080p30 are there too, but hardly tested.
- **Channel scan** over Raceband, E1, F1, F2, F4 and L4 to L8. Your last channel opens by itself.
- **Lossless 60 fps recording**, started with the button or [a switch on your radio](docs/SETTINGS.md#record-with-a-switch-on-your-radio).
- **Watch your flights and [export them as MP4](#record-and-get-an-mp4)** in the goggles, no computer needed. ★
- **Your OSD, your way:** size, position, brightness, and hide what you do not need. ★
- **Picture looks:** Natural, Vivid, Night, Sun or your own colours. ★
- **Signal lost?** The last picture stays while it searches, and small glitches are hidden.
- **Easy way back:** BACK returns to DJI's radio, so your O4 quads keep working.

★ Goggles 3, new in v0.2.4 (picture looks and OSD also on the N3). [What's new](#whats-new-in-v024)

| | |
|---|---|
| <img src="docs/media/readme/channels.png" alt="The channel list"> | <img src="docs/media/readme/recordings.jpg" alt="The Recordings page"> |
| <img src="docs/media/readme/picture.png" alt="The Picture page"> | <img src="docs/media/readme/osd.png" alt="The OSD page"> |

## What you need

- **DJI Goggles 3** on firmware **01.00.1600**, or **Goggles N3** on **01.00.0900** ([very early, see below](#goggles-n3)). Other firmware does not work: do not update or downgrade for this mod.
- **An HDZero VTX.** 720p60 is tested most. Channels L1 to L3 are too low for the goggles' radio.
- **A computer** with Chrome, Edge or Brave and a USB cable, only to install.

## Install

For the Goggles 3. Read tinkerglass' [safety notes](https://github.com/tinkerglass-org/tinkerglass/blob/main/docs/safety.md) first.

1. Open <https://dev.tinkerglass.org/app/>, connect the goggles by USB and install tinkerglass.
2. Turn on **More → Developer mode** and tick **Show and install untrusted mods** (*untrusted*: not reviewed by tinkerglass yet).
3. Under **Mods** find **OpenOFDM** from fpvdangy, pick the newest version and install. **Try** keeps it only until the next restart.
4. On the goggles: **Apps → OpenOFDM**, then pick your channel or **Scan**.

**Update:** install the newer version the same way. **Remove:** untick OpenOFDM under **Mods → Add or remove mods**. More ways, Windows driver and troubleshooting: [docs/INSTALL.md](docs/INSTALL.md)

## Use

- **UP / DOWN** changes the channel, **BACK** leaves.
- **Push right** while watching to change brightness and colours (v0.2.4).
- **Settings:** More → tinkerglass → Mods → OpenOFDM. The defaults are the ones that flew best. For 540p60 set **Engine** to `E3T`. [All settings](docs/SETTINGS.md)

## Record and get an MP4

Press **Record** while you watch (**OK** on the N3). The flight is saved to the SD card without loss, about 620 MB a minute: use a fast card.

**On the Goggles 3 (v0.2.4):**

1. Unplug the USB cable, or the computer keeps the SD card.
2. Open **Apps → OpenOFDM → Recordings**. **OK** plays the marked flight.
3. Press **right**, choose **Export MP4** and keep the goggles on. It takes about twice as long as the flight.
4. The MP4 is on the card in the folder `OpenOFDM`, with your OSD in it.

<img src="docs/media/readme/export.jpg" alt="An export at 58 percent" width="560">

**On a computer** (v0.2.3, Goggles N3 or many files at once): `python3 tools/cells2video.py` turns a whole card into MP4s. [How to](tools/README.md#cells2videopy-lossless-recordings-to-mp4-the-easy-way)

## Goggles N3

**Extremely experimental, for testers who send logs.** It flies in tests, but the picture glitches, range is shorter than on the Goggles 3, and it can freeze or need a reboot. Not there yet: the Recordings page and DJI's camera view. Lossless recording is hardly tested: if it stutters, set **Recording** to DJI 30 fps.

Each release has an N3 zip (`tinkerglass-mod-zv300.zip`). Install and details: [docs/N3.md](docs/N3.md), [docs/BUILD-N3.md](docs/BUILD-N3.md)

## What's new in v0.2.4

*In testing on the `dev` branch. The catalog still has v0.2.3. [Try it now](docs/INSTALL.md#c-try-the-dev-branch)*

- **New menu** with Recordings, OSD and Picture pages.
- **From OpenOFDM to Analog** without a restart. The other way came with v0.2.3.
- **Native (1:1) picture** now keeps the low latency.
- **Goggles N3:** finds a weak signal again after a loss.
- **To try out:** DSP 16-bit engine, *Panel follows the camera* against creeping latency, and an IQ recorder.

v0.2.3 brought +15 dB reception on the Goggles 3. All changes: [CHANGELOG.md](CHANGELOG.md)

## Help and docs

- **Help:** ask on [Discord](https://discord.gg/6zQ3ApQqKN) with your firmware, VTX, camera, video mode, channel and the log (**Home → OpenOFDM log**; look through it before you post it).
- **Guides:** [Install](docs/INSTALL.md) · [Settings](docs/SETTINGS.md) · [Help testing](docs/TESTING.md) · [Results](docs/RESULTS.md)
- **Developers:** [How it works](docs/TECHNICAL.md) · [Tools](tools/README.md) · [tinkerglass catalog](docs/TINKERGLASS.md) · [AI agents](AGENTS.md)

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

<details>
<summary><b>Built on</b></summary>

- **Decoder:** [Auburn/fpvDROID](https://github.com/Auburn/fpvDROID) and [gilankpam/kepyur](https://github.com/gilankpam/kepyur) (`GPL-2.0`).
- **Platform:** [tinkerglass](https://github.com/tinkerglass-org/tinkerglass) by zuim and contributors. The way to DJI's recorder and to the panel's clock is from its [Analog mod](https://github.com/tinkerglass-org/tinkerglass-mod-analog) by MacieGx, yi5, LAP87 and others.
- **Radio:** [OpenDJI](https://github.com/LAP87/OpenDJI) by LAP87 and contributors (receive hook, radio bring-up); Sparrow2 DSP tracking work by [lukdmine](https://github.com/lukdmine).
- **Goggles N3:** Analog mod PR #33 (addresses), [OpenN3Display](https://github.com/nitinbngowda/OpenN3Display) by nitinbngowda (seize gate, scan slot), [TamairNV/analog-n3](https://github.com/TamairNV/analog-n3) (DSP boot through L1C, `GPL-3.0-or-later`).
- **OSD font:** [betaflight-configurator](https://github.com/betaflight/betaflight-configurator) (`GPL-3.0`).

</details>

Demo music: ZERTAL, "pyro - slowed" (not covered by this repository's license). Something missing or wrong here? Tell us on Discord or open an issue. File by file: [NOTICE](NOTICE).

## License

`AGPL-3.0-or-later`: see [LICENSE](LICENSE), [NOTICE](NOTICE) and [THIRD-PARTY-NOTICES](licenses/THIRD-PARTY-NOTICES). The decoder files in `view/ofdm_*` are ported from fpvDROID and kepyur (`GPL-2.0`). This repository is a modified version of [earlynerd/tinkerglass-mod-open-ofdm](https://github.com/earlynerd/tinkerglass-mod-open-ofdm), a fork of the mod that yi5 started; NOTICE lists what came from where.

- **Receive-only, RAM-only:** DJI's firmware on the goggles is never changed, the radio code runs in RAM, and all transmit paths stay off. Leaving the mod or restarting the goggles restores the stock radio. You are responsible for hardware safety and local RF rules.
- **No affiliation:** not affiliated with, endorsed by or supported by DJI, HDZero or any other maker. Product names and trademarks belong to their owners.
- **No third-party firmware:** the repository contains no firmware files, keys or artwork of DJI or of a video system's maker. Where the stock `l1c.img` is used, it is the one already on the user's goggles, in RAM.

# Bench results, 2026-12-20

Goggles 3, firmware `01.00.1600`, `720p60` on R1 (5658 MHz), strong signal, quad standing still.
Filmed at 240 fps with the rig in [`tools/g2g_bench`](../../README.md). The videos are not included (about 50 MB each).

Every run has two stages, one right after the other:

1. **Running lights:** an 8×8 LED matrix lights one LED every 2 ms. Shows when each part of the picture arrives on the panel (`*_perled_report.json`, `*_perled_verify.png`, frame strips `*_audit_seq_*.png`).
2. **Flash:** all LEDs switch from dark to full white at uneven times. Includes the camera's random wait for its next picture (0 to 16.7 ms) (`*_flash_report.json`, `*_flash_verify.png`).

`*_audit_verdict.json` holds both, plus the settings and the checksum of the running `open_ofdm_view`.

## The setups

| Folder | Reception engine | Also on | Flash, median | Running lights, 50 % |
|---|---|---|---|---|
| `setup_A_clean` | `E3T` | Panel at camera rate | 17.1 ms | 12.0 ms |
| `setup_B_clean` | `E3T` | Receiver `v4`, Panel at camera rate | 24.6 ms | 21.0 ms |
| `setup_C_clean` | `DSP 4 antennas` | Weights that follow, Panel at camera rate | 12.6 ms | 8.3 ms |
| `setup_D_clean` | `DSP 4 antennas` + this branch's Setup D changes | Weights that follow, Panel at camera rate | 11.0 ms | 7.5 ms |
| `setup_D_rerun2` | same as D, newer build, the system's own goggles in the same clip | same | 13.0 ms | 9.7 ms |

`setup_D_rerun` only has the log of a run that stopped in calibration (camera shake and focus).
Flash medians for B, C and D use the wider screen area (`*_wide_flash_report.json`) where there is one.

## Setup D against the system's own goggles

In `setup_D_rerun2` both goggles were filmed in the same clip, so every flash reached both at the same moment.
Flash by flash, Goggles 3 showed the picture **2.6 ms later (± 0.5, 23 flashes, from 0.8 to 4.2 ms)**.
The running-lights result of the system's own goggles is not usable: their lens sat at the edge of the picture and the LEDs were too faint.

![Setup D against the system's own goggles](infographics/setup_D_latency_infographic.png)

![All setups](infographics/decoding_modes_latency.png)

## Read with care

- One pair of Goggles 3, one bench, one day.
- No run passed every check of the audit: the camera shook more than the 0.85 px allowed (1.5 to 2.0 px). All other checks passed.
- The camera was moved between `setup_D_clean` and `setup_D_rerun2`, and the build changed.
- `make_setup_D_infographic.py` redraws the first picture: `python make_setup_D_infographic.py <this folder> <output.png>`.

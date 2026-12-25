# Radio chip firmware

Sources of the images that run on the goggles' radio chip (Sparrow2), loaded into RAM at the start and gone after a restart.
The built images are in [`../assets/`](../assets).

| Folder | What |
|---|---|
| `hook/` | raw-IQ hook (E3T) and the 2-antenna DSP engine |
| `dsp/` | assembler, simulator and builder of the CEVA-XC DSP images |
| [`ant4/`](ant4/README.md) | 4-antenna firmware of `DSP (recommended)` |
| [`ant4w/`](ant4w/README.md) | the same with 16-bit samples, for `DSP 16-bit (test)` |
| [`ant4u/`](ant4u/README.md) | earlynerd's 4-antenna firmware as upstream, and the N3's L1C |

Paths inside `ant4/`, `ant4u/` and `ant4w/` are relative to that folder. The name is short because the paths are part of the
mod's manifest, which the goggles limit to 12288 bytes.

<!-- SPDX-License-Identifier: AGPL-3.0-or-later -->
# 4-antenna firmware of the DSP engine with 16-bit samples (test)

For the setting **Engine: DSP 16-bit (test)**, Goggles 3 only. A copy of [`../ant4/`](../ant4/README.md) with
[earlynerd](https://github.com/earlynerd/tinkerglass-mod-open-ofdm)'s `240c444` and `ce7eab0` ported into it (pull request
\#14), kept apart so that `DSP (recommended)` stays byte for byte as it was. A fix in `../ant4/` has to be made here too.

What differs from `../ant4/`:

- **Door 2**: the front end writes 16-bit samples of each antenna into a ring of its own (4 x 256 KiB from `0x73200000`),
  instead of 4 x 8 bits in one ring. The DSP's `OP_OFDM_ZIP_4ANT` puts them together for the same FFT and combining.
- **The external amplifier** of each antenna is bypassed on a strong signal: gain -33 to +45 dB instead of -15 to +45 dB.
- Fixes for repeated stop and start, the level measurement and false restarts from a single noisy symbol.

**Copies in the background** (ours). The 16-bit samples are twice the bytes, and the DSP waited for every copy
(`OP_DDMA_IN`): a chunk of 1252 us took 1168 us of the radio processor's time, with earlynerd's own images too, and chunks
were lost. Now `OP_DDMA_IN` with `a3 != 0` only starts the copy; the next copy and `OP_OFDM_ZIP_4ANT` wait for the one
before (`dsp/dsp_kernels.py`, `dsp/build_dsp.py`). `hook/ap_ofdm.c` (`s2_demod_push_p16`) starts a symbol's four lanes
between the commands of the symbol before it, and copies only the samples the FFT needs. Measured on a Goggles 3 without a
transmitter: 948 us, no chunk lost. Without a signal the search takes a little longer than with 8 bits (97 % real time).
On the bench with a 720p60 transmitter: EVM -22 to -23 dB, nothing lost. Flown once, 2 minutes
indoors: the picture held, with short bands of broken blocks for one picture now and then (cause open).

**The search for the symbols' start** (ours, `s2_auto_cp_acquire`). It takes 1.83 ms with four 16-bit rings (0.84 ms with
8 bits). The ring turns in 2.43 ms and the search begins 18 symbols behind the writing, so after 1.7 ms a whole turn was lost
from the count. A turn is 62 symbols and 64 samples: the receiver locked 64 samples late, with good pilots and an EVM of about
-7 dB. `s2_ring_moved` counts the turns by the clock, and the fine scan moves on to the newest symbols.

| Image in `../../assets/` | From |
|---|---|
| `ap_ofdm4w.bin`, `ap_ofdm4wd.bin` (*Hide (cells)*), `cp_ofdm4w.bin` | `python3 hook/build_ap_ofdm.py --toolchain ndk` (NDK 28.2.13676358) |
| `dsp_rpc4w.bin`, `dsp_rpc4wd.bin` (*Hide (cells)*) | `python3 dsp/build_dsp.py -o ../../assets/dsp_rpc4w.bin --boot-out <file>`, the second with `--doubt`; the boot image is `dsp_boot.bin` |
| `l1c_ofdm4w.bin` | the package builds it from `hook/l1c_ofdm.c` |

There are no images for the other weights of `dev.conf` (steadier, corrected after combining, extra log): with those the
usual engine starts, and the log says so.

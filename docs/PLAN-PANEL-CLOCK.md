# Plan: the panel's clock follows the camera

Status 2026-12-25, branch `panel-clock-follow`: steps A to D are done. E: 55 minutes on Goggles 3 by the goggles' log, no creep;
the measurement with a camera, the recorder and the front camera are open. Written by koorya; on by default in koorya's fork, off here. `panel_follow` is a setting of the menu since, not of `dev.conf` as written below.

## The problem

With **Panel at camera rate** the panel is set once to a refresh that is a few ppm longer than the camera's picture, and
nothing corrects it afterwards. The difference adds up:

- Measured (https://lab.kdf.kz/tinkerglass/open_ofdm/0.2.2/sweep/, v0.2.2): +0.41 ms a minute. After about 35 minutes the
  sync slips by one refresh, and for 2.3 minutes pictures are repeated and skipped.
- Cause: `GL_SLOWER` (2 ppm) + `GL_GUESS` (3 ppm, stays for good once the panel was set with a stored rate) + what the
  choice of `h x v` rounds up. For the measured camera (+2.1 ppm) that is 3486x1136, 6.9 ppm too long = 0.41 ms a minute.
- `gl_watch()` sees it, but `gl_panel()` may only set the panel again on the ground, because that makes it black.

No `h x v` fits exactly, so a better choice only makes the drift slower.

## The idea, from the Analog mod

https://github.com/tinkerglass-org/tinkerglass-mod-analog (`view/trim.c`, `view/pace.h`, AGPL-3.0-or-later, read at
`bae86d2`). The pixel clock is `media0_pll / 10`; the PLL's 24-bit fraction can be written while it runs, in steps of
0.001 ppm, and the picture does not blink. A slow control loop keeps the sync where it is wanted. Our `genlock.h` came
from `pace.h` without this part; the constants (`TG_CLOCK_*`) are in our contract already.

## Design

| Part | What |
|---|---|
| `view/trim.c`, `view/trim.h` | The PLL. Taken over with all its checks: nothing is written unless the device tree and the registers are those of the known PLL. At most `TG_CLOCK_MOST_PPM` (250) from its own rate |
| `view/genlock.h` | The loop, plain arithmetic. The timing is chosen as without `lock` (`GL_SLOWER` and `GL_GUESS` too), so a clock that does nothing leaves today's behaviour; clock = fit + learnt + pull on `gl_slack` |
| `view/panel_clock.c`, `view/panel_clock.h` | Who may move the clock and when: one lock, DJI's camera view, crash, the mark for a viewer that was killed |
| `view/view.c`, `view/screen.c` | `panel_fn()` moves the clock every 50 ms; the clock gets its own rate back on every way out |
| `dev.conf` `panel_follow` | `0` (default) or `1`. Off until it has run on the goggles: no tester's behaviour changes |

Interface between the parts:

```c
/* trim.h */
int  trim_open(void);        /* 0 ok, and at its own rate; -1 not the known PLL; -2 known, not reachable. Nothing touched on failure */
void trim_set(double ppm);   /* faster by that much than its own rate; ignored beyond TRIM_MOST */
void trim_own(void);         /* its own rate; one register write, may be called from a crash handler */
void trim_close(void);       /* its own rate, and unmapped */

/* genlock.h; ppm > 0: the panel's clock is faster, its refresh shorter */
static inline void   gl_lock(genlock_t *g, int on);                               /* survives gl_camera() */
static inline void   gl_unclock(genlock_t *g);                                    /* somebody else gave the clock its own rate */
static inline double gl_follow(genlock_t *g, const beam_t *b, int shows, double now); /* every 50 ms: what the clock is to be now */
```

Rules for the loop:

1. `gl_slack()` > 0 (sync too late) asks for a faster clock.
2. Gentle near the aim, faster far from it, never more than 250 ppm; the clock moves by at most 10 ppm a refresh.
3. No pictures, rhythm not steady, camera not known yet: hold the last good rate, do not learn, do not pull.
4. What the rate was measured wrong by is learnt slowly; not while far off or at the end of the range.
5. In flight a large offset (camera restarted) is worked off by the clock and not by a black panel. On the ground a new
   setting stays allowed when the clock would take too long: the sync more than `GL_FAR` (5 ms) late.
6. Without `lock` everything is exactly as before.
7. Where the sync is wanted (`req`) is corrected once, at `GL_LOOK` (8 s), by the clock and not by setting the panel again.
8. Where the sync goes is compared with what the clock was told (`gl_vain`: every 0.6 ms that it should have made). Twice in a
   row as if the clock stood still, or once the wrong way round: `lock` goes and the rest is as without. In the simulation that
   takes half a minute, at most about one. Another camera's rate, or a wrong stored one, is then put right as without `lock`: on the
   ground, by setting the panel.
9. The tune ends but the same camera is looked for again (`G.keep`): the clock goes back to fit + learnt, without the pull.

The clock gets its own rate back: end of the viewer, panel back to 100 Hz, setting off, DJI's camera view, a crash (signal
handler). After a SIGKILL the next start of the viewer puts it back, if the file `data/open_ofdm/panel-clock-moved` is
there; a restart of the goggles always does. When the same camera is only looked for again (`G.keep`) the panel keeps its timing and
the clock its rate.

Out of scope: Goggles N3 (`TG_PANEL_FIXED`): never opened there. No firmware, no flash, no partition is written.

## Steps

1. **A. PLL** (`view/trim.*`, `test/trim_test.c`, `NOTICE`): port, host test with a faked device tree and register file.
2. **B. Loop** (`view/genlock.h`, `test/genlock_test.c`): regulator; simulator with a panel clock that can be moved, runs of
   60 minutes. First show the saw-tooth without `lock`.
3. **C. Integration** (after A and B): `view.c`, `screen.c`, `dev_conf.h`, settings, log, `mod.json` capabilities, docs.
4. **D. Review** by an agent that did not write it.
5. **E. On the goggles**, by hand: below.

## Done when

- Without `lock`, the old simulator results are unchanged and all old checks pass.
- With `lock` and a clock that has no effect: no worse than without `lock`.
- With `lock`, 60 minutes, cameras of -30 to +30 ppm, also warming up, stored rates wrong by up to 20 ppm: after the first two
  minutes the slack stays within ±0.3 ms, the panel is set once, no uneven or lost pictures.
- A camera that restarts in flight is followed again without a black panel.
- `trim_test` shows that an unknown PLL is never written, and that the original fraction comes back.
- The device build passes, if the toolchain is there.

## On the goggles (step E)

Load into RAM only (`./tg dev push open_ofdm --experimental`), `panel_follow=1` in `dev.conf`. A restart undoes it.

1. Log: `trim` opened, `clock=` settles near the camera's rate, `slack` near 0.
2. Look for flicker, a front camera that fails, artefacts in DJI's menus; leave the mod and check the stock liveview.
3. Record with the goggles' recorder while following.
4. Repeat the 45-minute measurement: slope within ±0.01 ms a minute, no repeated or skipped pictures.
5. Only then decide about the default, with the maintainers.

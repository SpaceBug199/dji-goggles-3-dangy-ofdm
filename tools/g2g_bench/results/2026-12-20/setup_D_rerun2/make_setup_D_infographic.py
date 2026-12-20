import json, math, statistics as st, sys
from pathlib import Path
import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib import font_manager

RUNS = Path(sys.argv[1])
OUT = Path(sys.argv[2])

def load(p):
    d = json.load(open(RUNS / p))
    return {e["flash_idx"]: e["rise50_ms"] for e in d["events"]}

g3 = load("setup_D_rerun2/audit_setup_D_rerun_dsp4_follow_60hz_20261220_212745_flash_w100_flash_report.json")
hdz = load("setup_D_rerun2/audit_setup_D_rerun_dsp4_follow_60hz_20261220_212745_flash_w100_comp_flash_report.json")
old = load("setup_D_clean/audit_setup_D_enhanced_dsp4_follow_60hz_direct_flash_w100_wide_flash_report.json")
g3_walk = json.load(open(RUNS / "setup_D_rerun2/audit_setup_D_rerun_dsp4_follow_60hz_20261220_212745_g2g_audit_verdict.json"))["latency_ms"]["mid_edge_r50"]
old_walk = json.load(open(RUNS / "setup_D_clean/audit_setup_D_enhanced_dsp4_follow_60hz_direct_g2g_audit_verdict.json"))["wide_roi_latency_ms"]["mid_edge_r50"]
paired = [g3[k] - hdz[k] for k in sorted(g3) if k in hdz]

def ci(v):
    return 1.96 * st.stdev(v) / math.sqrt(len(v))

# ---- style -------------------------------------------------------------
BG = "#1b1b1b"; GRID = "#333333"; WHITE = "#ffffff"; SUB = "#b4b4b4"; FOOT = "#9a9a9a"; FOOT2 = "#7d7d7d"
GREEN = "#2ecc8f"; GREEN_DIM = "#1f8f64"; AMBER = "#f2a33a"; DIFF = "#c9c9c9"
fams = {f.name for f in font_manager.fontManager.ttflist}
FONT = "Segoe UI" if "Segoe UI" in fams else "DejaVu Sans"
BOLD = "Segoe UI Semibold" if "Segoe UI Semibold" in fams else FONT
plt.rcParams["font.family"] = FONT

W, H = 1500, 1065
fig = plt.figure(figsize=(W / 100, H / 100), dpi=100, facecolor=BG)
ax = fig.add_axes([0, 0, 1, 1]); ax.set_xlim(0, W); ax.set_ylim(H, 0); ax.axis("off")

def T(x, y, s, size, color=WHITE, bold=False, **kw):
    ax.text(x, y, s, fontsize=size, color=color, fontfamily=BOLD if bold else FONT,
            fontweight="bold" if bold else "normal", va="baseline", **kw)

T(64, 95, "DJI Goggles 3 vs the system's own goggles: latency, setup D", 25, bold=True)
T(64, 127, "From light in front of the quad's camera to the picture in the goggles. Lower is better.", 13, SUB)
T(64, 155, "One dot per flash (dark to full white), white line: median. Both goggles filmed in the same 240 fps clip.", 13, SUB)

# plot area
X0, X1, XMAX = 576, 1424, 40.0
def px(ms): return X0 + (X1 - X0) * ms / XMAX
TOP, BOT = 195, 790
for t in range(0, 41, 10):
    ax.plot([px(t), px(t)], [TOP, BOT], color=GRID, lw=1, zorder=0)
    ax.text(px(t), BOT + 25, f"{t} ms" if t == 40 else str(t), color=SUB, fontsize=12, ha="center", va="center")

rng = np.random.default_rng(7)
def row(y, vals, color, title, sub, big, extra, line=True, edge=None):
    T(64, y, title, 16.5, bold=True)
    T(64, y + 29, sub, 11.5, SUB)
    T(64, y + 79, big, 24, bold=True)
    # extra text placed after the big number
    bw = 19.5 * len(big) + 14
    T(64 + bw, y + 76, extra, 12, SUB)
    cy = y + 30
    jit = rng.uniform(-30, 30, len(vals))
    ax.scatter([px(v) for v in vals], cy + jit, s=95, color=color, edgecolors=edge or BG, linewidths=1.2, zorder=3)
    if line:
        m = st.median(vals)
        ax.plot([px(m), px(m)], [cy - 44, cy + 44], color=WHITE, lw=3, zorder=4, solid_capstyle="butt")

gv, hv, ov = list(g3.values()), list(hdz.values()), list(old.values())
row(240, hv, AMBER, "The video system's own goggles (reference)",
    "same flashes, same clip",
    f"{st.median(hv):.1f} ms", f"\u00b1 {ci(hv):.1f} \u00b7 {len(hv)} flashes   (scanline LED walk: not measured)")
row(392, gv, GREEN, "DJI Goggles 3 \u00b7 DSP decoding, 4 antennas (tuned)",
    "display at camera rate, 60 Hz \u00b7 weights that follow + fast display \u00b7 this session",
    f"{st.median(gv):.1f} ms", f"\u00b1 {ci(gv):.1f} \u00b7 {len(gv)} flashes   (scanline LED walk: {g3_walk:.1f} ms)")
row(544, ov, GREEN_DIM, "DJI Goggles 3 \u00b7 DSP decoding, 4 antennas (tuned), earlier",
    "same settings \u00b7 earlier session (20:46), older build, camera placed differently",
    f"{st.median(ov):.1f} ms", f"\u00b1 {ci(ov):.1f} \u00b7 {len(ov)} flashes   (scanline LED walk: {old_walk:.1f} ms)")

# paired difference row
y = 696
T(64, y, "Goggles 3 minus own goggles, flash by flash", 16.5, bold=True)
T(64, y + 29, "same flash seen by both \u00b7 no camera frame wait", 11.5, SUB)
mean_d = st.mean(paired)
T(64, y + 79, f"+{mean_d:.1f} ms", 24, bold=True)
T(64 + 19.5 * len(f"+{mean_d:.1f} ms") + 14, y + 76,
  f"\u00b1 {ci(paired):.1f} \u00b7 {len(paired)} pairs   (range {min(paired):.1f} to {max(paired):.1f} ms)", 12, SUB)
cy = y + 30
ax.scatter([px(v) for v in paired], cy + rng.uniform(-30, 30, len(paired)), s=95, color=DIFF,
           edgecolors=BG, linewidths=1.2, zorder=3)
ax.plot([px(mean_d), px(mean_d)], [cy - 44, cy + 44], color=WHITE, lw=3, zorder=4, solid_capstyle="butt")
ax.text(px(mean_d) + 14, cy + 58, "mean", color=SUB, fontsize=10.5, va="center")

# key finding band
ax.add_patch(plt.Rectangle((64, 852), X1 - 64, 74, facecolor="#232323", edgecolor="#2e2e2e", lw=1, zorder=0))
T(84, 882, f"On the same flashes, Goggles 3 with setup D shows the picture {mean_d:.1f} ms after the system's own goggles.", 13.5, bold=True)
T(84, 910, "Medians alone (13.0 vs 12.0 ms) understate the gap: the camera's random frame wait spreads both rows by ~17 ms.", 12, SUB)

# footnotes
fy = 975
T(64, fy, "Bench test, OFDM 720p60 on R1 (5658 MHz), strong signal (-18 dB EVM), DJI Goggles 3 firmware 01.00.1600, OpenOFDM 0.1.0-setupd. "
          "\u00b1 is the 95 % range.", 11, FOOT)
T(64, fy + 28, "Full-white flash includes random 0..16.7 ms wait for the 60 Hz quad camera frame; scanline LED walk (56 LEDs) shows direct scanout arrival.", 11, FOOT2)
T(64, fy + 56, "Note: own goggles' LED walk not shown (its eyepiece sat at the frame edge, LEDs too faint: 12.9 \u03c3 < 15 \u03c3). "
               "Camera shake 1.48 px during capture, above the 0.85 px audit limit.", 11, FOOT2)

fig.savefig(OUT, dpi=100, facecolor=BG)
print("saved", OUT, "| g3", st.median(gv), "hdz", st.median(hv), "old", st.median(ov), "paired mean", mean_d, ci(paired))

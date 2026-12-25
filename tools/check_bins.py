#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""
check_bins.py: every .bin that mod.json ships from assets/ is built again from the sources in this repository and
compared with the shipped file, byte for byte. For a reviewer who has to know where a blob comes from, and for CI.

  python3 tools/check_bins.py            # needs Python 3.10+ and the Android NDK (ANDROID_NDK_HOME, r28.2 as in the READMEs)

It runs the builders that the images were made with and changes nothing in the repository:
  fw/dsp/build_dsp.py, fw/ant4/dsp/build_dsp.py (also with --doubt)   the DSP images, no compiler needed
  fw/ant4/hook/build_ap_ofdm.py                                     every target of the 4-antenna radio images
  fw/ant4w/dsp/build_dsp.py, fw/ant4w/hook/build_ap_ofdm.py            the images of "DSP 16-bit (test)"
  fw/ant4u/hook/build_ap_ofdm.py                                    in a copy of fw/ant4u/hook beside an empty assets/, as fw/ant4u/README.md says
  fw/hook/build_ap_ofdm.py --check                                  the 2-antenna AP image
Exit 0: every shipped .bin was rebuilt. Exit 1: some were not, they are listed.
"""
from __future__ import annotations

import importlib.util
import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent


def shipped() -> dict[str, bytes]:
    manifest = json.loads((REPO / "mod.json").read_text(encoding="utf-8"))
    names = [a for a in manifest.get("assets", []) if isinstance(a, str) and a.endswith(".bin")]
    return {Path(a).name: (REPO / a).read_bytes() for a in names}


def load(path: Path):
    spec = importlib.util.spec_from_file_location(f"b{abs(hash(str(path)))}", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def dsp_images(tmp: Path) -> list[tuple[str, bytes]]:
    """The builders write only where they are told, so the committed assets stay as they are."""
    out: list[tuple[str, bytes]] = []
    runs = [
        ("fw/dsp/build_dsp.py", ["-o", "a_rpc.bin", "--boot-out", "a_boot.bin", "--fe-out", "a_fe.bin",
                              "--fe-test-out", "a_fe27_test.bin", "--fe-live-out", "a_fe27_live.bin"]),
        ("fw/ant4/dsp/build_dsp.py", ["-o", "b_rpc.bin", "--boot-out", "b_boot.bin"]),
        ("fw/ant4/dsp/build_dsp.py --doubt", ["-o", "c_rpc.bin", "--boot-out", "c_boot.bin"]),
        ("fw/ant4w/dsp/build_dsp.py", ["-o", "d_rpc.bin", "--boot-out", "d_boot.bin"]),
        ("fw/ant4w/dsp/build_dsp.py --doubt", ["-o", "e_rpc.bin", "--boot-out", "e_boot.bin"]),
    ]
    for how, args in runs:
        script, *extra = how.split()
        full = [str(tmp / a) if a.endswith(".bin") else a for a in args]
        r = subprocess.run([sys.executable, str(REPO / script), "--no-verify", *extra, *full], capture_output=True, text=True)
        if r.returncode != 0:
            print(f"  {how}: failed\n{r.stderr[-400:]}")
            continue
        for a in args:
            if a.endswith(".bin") and (tmp / a).is_file():
                out.append((how, (tmp / a).read_bytes()))
    return out


def radio_images(script: Path, how: str) -> list[tuple[str, bytes]]:
    b = load(script)
    kind, tool = b.detect_toolchain("ndk", None)
    out: list[tuple[str, bytes]] = []
    for key, cfg in b.TARGETS.items():
        try:
            raw, _elf = b.compile_image(kind, tool, cfg)
        except (subprocess.CalledProcessError, SystemExit) as e:
            print(f"  {how} --target {key}: failed ({e})")
            continue
        out.append((f"{how} --target {key}", raw))
    return out


def main() -> int:
    want = shipped()
    built: list[tuple[str, bytes]] = []
    with tempfile.TemporaryDirectory(prefix="check_bins_") as t:
        tmp = Path(t)
        built += dsp_images(tmp)
        built += radio_images(REPO / "fw" / "ant4" / "hook" / "build_ap_ofdm.py", "fw/ant4/hook/build_ap_ofdm.py")
        built += radio_images(REPO / "fw" / "ant4w" / "hook" / "build_ap_ofdm.py", "fw/ant4w/hook/build_ap_ofdm.py")
        # ant4u's images are built in a copy of its fw/hook/ beside an empty assets/ (fw/ant4u/README.md)
        shutil.copytree(REPO / "fw" / "ant4u" / "hook", tmp / "u" / "hook")
        (tmp / "u" / "assets").mkdir()
        built += radio_images(tmp / "u" / "hook" / "build_ap_ofdm.py", "fw/ant4u/hook/build_ap_ofdm.py")
    by_bytes: dict[bytes, str] = {}
    for how, raw in built:
        by_bytes.setdefault(raw, how)
    # the 2-antenna AP image has a builder that compares by itself
    r = subprocess.run([sys.executable, str(REPO / "fw" / "hook" / "build_ap_ofdm.py"), "--check"], capture_output=True, text=True)
    two = "fw/hook/build_ap_ofdm.py" if r.returncode == 0 else None

    missing = []
    for name, raw in sorted(want.items()):
        how = by_bytes.get(raw) or (two if name == "ap_ofdm.bin" else None)
        print(f"{'ok ' if how else 'NOT'}  {name:24s} {len(raw):7d} B  {how or 'no build gave these bytes'}")
        if not how:
            missing.append(name)
    print(f"{len(want) - len(missing)} of {len(want)} shipped binaries rebuilt byte for byte")
    if "ap_ofdm.bin" in missing:
        tail = (r.stdout + r.stderr).strip().splitlines()[-1:] or [""]
        print(f"ap_ofdm.bin: fw/hook/build_ap_ofdm.py --check said: {tail[0][:200]}")
    return 1 if missing else 0


if __name__ == "__main__":
    raise SystemExit(main())

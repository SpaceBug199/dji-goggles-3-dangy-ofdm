#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-or-later
# Builds venc_probe for the goggles (one for both), and for this computer (its "pattern" makes the pictures to compare with).
# usage: ANDROID_NDK_HOME=... tools/venc_probe/build.sh <tinkerglass checkout> <output folder>
set -eu
[ $# = 2 ] || { sed -n 3,4p "$0"; exit 2; }
sdk="$1/device/sdk"
[ -f "$sdk/tg_contract.h" ] || { echo "no $sdk/tg_contract.h" >&2; exit 1; }
out="$2"
[ -d "$out" ] || mkdir "$out"
cd "$(dirname "$0")/../.."
src="tools/venc_probe/venc_probe.c view/venc_omx.c view/venc_ienc.c view/venc_jpeg.c view/venc_hal.c view/jpeg_sw.c view/mov_write.c view/convert_guard.c"
inc="-Iview -Igen -I$sdk -DGUARD_FREE=52428800"     # a few MB to the goggles' own memory, not a recording to a card
for cc in "${ANDROID_NDK_HOME:?the NDK}"/toolchains/llvm/prebuilt/*/bin/clang; do break; done
"$cc" --target=aarch64-linux-android30 -std=gnu11 -O3 -mcpu=cortex-a55 -Wall -Wextra $inc -o "$out/venc_probe" $src -ldl -lm
cc -std=gnu11 -O2 -Wall -Wextra -D_GNU_SOURCE $inc -o "$out/venc_probe-host" $src -lm -lpthread
ls -l "$out"

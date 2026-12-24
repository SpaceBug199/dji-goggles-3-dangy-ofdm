// SPDX-License-Identifier: AGPL-3.0-or-later
// The picture's look (view/look.h): identity, the fast ways against the plain ones, and every way a picture takes.
// Run: from a tinkerglass checkout with this mod in mods-external/open_ofdm: tsx --test mods-external/open_ofdm/test/look.test.ts
import assert from "node:assert/strict";
import { execFileSync, spawnSync } from "node:child_process";
import { rmSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { tmpDir } from "../../../host/leftovers.ts";
import { linuxC } from "../../../host/testing.ts";

const { after, before, test } = linuxC;

const MOD = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const BIN = tmpDir("tg-ofdm-look-");

before(() => {
  for (const n3 of [0, 1]) execFileSync("cc", [
    "-O2", "-ffast-math", "-Wall", "-Wextra", "-std=gnu11", "-D_GNU_SOURCE", `-DLOOK_N3=${n3}`, "-I", join(MOD, "view"), "-I", join(MOD, "gen"),
    "-o", join(BIN, `look_test${n3}`), join(MOD, "test/look_test.c"),
    ...["settings.c", "ofdm_blocks.c", "ofdm_tables.c", "upscale.c", "ofdm_conceal.c"].map((f) => join(MOD, "view", f)), "-lm", "-lpthread",
  ], { stdio: "inherit" });
});
after(() => rmSync(BIN, { recursive: true, force: true }));

for (const n3 of [0, 1]) test(`a look changes a picture as its table says, on every way (${n3 ? "Goggles N3" : "Goggles 3: Natural not at all"})`, () => {
  const r = spawnSync(join(BIN, `look_test${n3}`), { cwd: MOD, encoding: "utf8", timeout: 60_000 });
  assert.equal(r.status, 0, `the C test failed:\n${r.stdout ?? ""}${r.stderr ?? ""}`);
});

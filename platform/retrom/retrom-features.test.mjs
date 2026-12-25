import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { execFileSync } from "node:child_process";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(here, "..", "..");

test("synthetic C encoding codepage & INI/game detection regression suite compiles and passes", () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "ai5-retrom-features-test-"));
  const binPath = path.join(tmpDir, "retrom_features_test");
  try {
    const cc = process.env.CC || "cc";
    const args = [
      "-std=gnu11",
      "-O2",
      "-Wall",
      "-Wno-unused-parameter",
      "-Wno-unused-function",
      "-Wno-sign-compare",
      "-Itests/stub_sdl",
      "-Iinclude",
      "-Isrc",
      "-Isubprojects/libai5/include",
      "-Isubprojects/libai5/nulib/include",
      "tests/retrom_features_test.c",
      "src/retrom_encoding.c",
      "src/retrom_text_hook.c",
      "src/ini.c",
      "subprojects/libai5/src/arc/open.c",
      "subprojects/libai5/src/game.c",
      "subprojects/libai5/src/anim.c",
      "subprojects/libai5/src/lzss.c",
      "subprojects/libai5/src/mes/codes.c",
      "subprojects/libai5/src/mes/system.c",
      "subprojects/libai5/nulib/src/buffer.c",
      "subprojects/libai5/nulib/src/file.c",
      "subprojects/libai5/nulib/src/port.c",
      "subprojects/libai5/nulib/src/sds.c",
      "subprojects/libai5/nulib/src/utfsjis.c",
      "-lm",
      "-o",
      binPath,
    ];
    execFileSync(cc, args, { cwd: repoRoot, stdio: "pipe" });
    const fixtureRoot = path.join(tmpDir, "fixtures");
    fs.mkdirSync(fixtureRoot, { recursive: true });
    const out = execFileSync(binPath, [fixtureRoot], { cwd: repoRoot, encoding: "utf8" });
    assert.match(out, /ALL AI5WIN RETROM ENCODING & DETECTION TESTS PASSED/);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

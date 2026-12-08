import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { execFileSync } from "node:child_process";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(here, "..", "..");

test("synthetic C VM/syscall audit regression suite compiles and passes", () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "ai5-vm-audit-test-"));
  const binPath = path.join(tmpDir, "vm_audit_regression_test");
  try {
    const cc = process.env.CC || "cc";
    const args = [
      "-std=gnu11",
      "-O2",
      "-Wall",
      "-Wno-unused-parameter",
      "-Itests/stub_sdl",
      "-Iinclude",
      "-Isrc",
      "-Isubprojects/libai5/include",
      "-Isubprojects/libai5/nulib/include",
      "tests/vm_audit_regression_test.c",
      "src/vm.c",
      "src/classics.c",
      "src/anim.c",
      "src/audio.c",
      "src/menu.c",
      "src/yuno.c",
      "src/doukyuusei.c",
      "src/isaku/isaku.c",
      "subprojects/libai5/src/anim.c",
      "subprojects/libai5/src/mes/codes.c",
      "subprojects/libai5/src/mes/system.c",
      "subprojects/libai5/nulib/src/buffer.c",
      "subprojects/libai5/nulib/src/port.c",
      "subprojects/libai5/nulib/src/sds.c",
      "-lm",
      "-o",
      binPath,
    ];
    execFileSync(cc, args, { cwd: repoRoot, stdio: "pipe" });
    const out = execFileSync(binPath, [], { cwd: repoRoot, encoding: "utf8" });
    assert.match(out, /ALL AI5WIN VM AUDIT REGRESSION TESTS PASSED/);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

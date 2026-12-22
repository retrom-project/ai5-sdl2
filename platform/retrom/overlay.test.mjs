import test from "node:test";
import assert from "node:assert/strict";
import {
  AI5_TEXT_CODEPAGE_BYTES,
  normalizeSafeRelativePath,
  prepareOverlayMount,
} from "./overlay.mjs";

test("normalizeSafeRelativePath accepts valid paths and rejects traversal", () => {
  assert.equal(normalizeSafeRelativePath(".retrom/patches/chs/font.ttf"), ".retrom/patches/chs/font.ttf");
  assert.equal(normalizeSafeRelativePath("sub\\file.arc"), "sub/file.arc");
  assert.equal(normalizeSafeRelativePath(""), null);
  assert.equal(normalizeSafeRelativePath("/abs/path"), null);
  assert.equal(normalizeSafeRelativePath("../escape"), null);
  assert.equal(normalizeSafeRelativePath("a/../b"), null);
  assert.equal(normalizeSafeRelativePath("a/./b"), null);
  assert.equal(normalizeSafeRelativePath("bad\0name"), null);
});

test("prepareOverlayMount hides .retrom/ completely when overlayRoots is empty", () => {
  const files = [
    { path: "AI5WIN.INI", sizeBytes: 120 },
    { path: "MES.ARC", sizeBytes: 1000 },
    { path: ".retrom/launches/chs.json", sizeBytes: 256 },
    { path: ".retrom/patches/chs/MES.ARC", sizeBytes: 2000 },
    { path: ".retrom/patches/chs/font.ttf", sizeBytes: 4096 },
  ];
  const res = prepareOverlayMount({ files, overlayRoots: [] });
  assert.deepEqual(
    res.mountedFiles.map((f) => f.mountPath),
    ["AI5WIN.INI", "MES.ARC"],
  );
  assert.deepEqual(res.extraCliArgs, []);
});

test("prepareOverlayMount shadows base files by priority and exposes overlay font + codepage", () => {
  const files = [
    { path: "AI5WIN.INI", sizeBytes: 120 },
    { path: "MES.ARC", sizeBytes: 1000 },
    { path: "BG.ARC", sizeBytes: 5000 },
    { path: ".retrom/patches/chs/mes.arc", sizeBytes: 2222 },
    { path: ".retrom/patches/chs/font.ttf", sizeBytes: 8192 },
    { path: ".retrom/patches/chs/metadata/text-codepage.bin", sizeBytes: AI5_TEXT_CODEPAGE_BYTES },
    { path: ".retrom/patches/other/MES.ARC", sizeBytes: 3333 },
  ];
  const res = prepareOverlayMount({
    files,
    overlayRoots: [".retrom/patches/chs"],
    overlayFontPath: ".retrom/patches/chs/font.ttf",
    textCodepagePath: ".retrom/patches/chs/metadata/text-codepage.bin",
  });

  const byMount = new Map(res.mountedFiles.map((f) => [f.mountPath.toLowerCase(), f]));
  assert.equal(byMount.get("mes.arc")?.sourcePath, ".retrom/patches/chs/mes.arc");
  assert.equal(byMount.get("mes.arc")?.sizeBytes, 2222);
  assert.equal(byMount.get("bg.arc")?.sourcePath, "BG.ARC");
  assert.equal(byMount.has("metadata/text-codepage.bin"), false);
  assert.equal(byMount.has(".retrom/patches/other/mes.arc"), false);
  assert.equal(byMount.get(".retrom/patches/chs/font.ttf")?.sourcePath, ".retrom/patches/chs/font.ttf");
  assert.equal(
    byMount.get(".retrom/patches/chs/metadata/text-codepage.bin")?.sourcePath,
    ".retrom/patches/chs/metadata/text-codepage.bin",
  );
  assert.deepEqual(res.extraCliArgs, [
    "--overlay-font=/game/.retrom/patches/chs/font.ttf",
    "--codepage=/game/.retrom/patches/chs/metadata/text-codepage.bin",
  ]);
});

test("prepareOverlayMount fails closed on invalid or missing overlay font/codepage", () => {
  const files = [
    { path: "AI5WIN.INI", sizeBytes: 120 },
    { path: ".retrom/patches/chs/font.ttf", sizeBytes: 8192 },
    { path: ".retrom/patches/chs/metadata/bad-cp.bin", sizeBytes: 64 },
    { path: ".retrom/patches/other/metadata/text-codepage.bin", sizeBytes: AI5_TEXT_CODEPAGE_BYTES },
  ];

  // .retrom/ font disallowed without active overlayRoot
  assert.throws(
    () => prepareOverlayMount({ files, overlayRoots: [], overlayFontPath: ".retrom/patches/chs/font.ttf" }),
    /AI5_OVERLAY_FONT_INVALID/,
  );

  // Codepage outside active overlayRoot rejected
  assert.throws(
    () =>
      prepareOverlayMount({
        files,
        overlayRoots: [".retrom/patches/chs"],
        textCodepagePath: ".retrom/patches/other/metadata/text-codepage.bin",
      }),
    /AI5_TEXT_CODEPAGE_INVALID/,
  );

  // Wrong byte length codepage rejected
  assert.throws(
    () =>
      prepareOverlayMount({
        files,
        overlayRoots: [".retrom/patches/chs"],
        textCodepagePath: ".retrom/patches/chs/metadata/bad-cp.bin",
      }),
    /AI5_TEXT_CODEPAGE_INVALID/,
  );

  // Missing font rejected
  assert.throws(
    () =>
      prepareOverlayMount({
        files,
        overlayRoots: [".retrom/patches/chs"],
        overlayFontPath: ".retrom/patches/chs/missing.ttf",
      }),
    /AI5_OVERLAY_FONT_NOT_FOUND/,
  );

  // Traversal in overlayRoots rejected
  assert.throws(
    () => prepareOverlayMount({ files, overlayRoots: ["../escape"] }),
    /AI5_OVERLAY_ROOT_INVALID/,
  );
});

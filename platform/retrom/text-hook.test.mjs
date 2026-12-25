import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { execFileSync } from "node:child_process";
import { fileURLToPath } from "node:url";

import { AI5_TEXT_HOOK_MOUNT_PATH, normalizeTextHook } from "./text-hook.mjs";

const here = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(here, "..", "..");

const SC_PROBE_CPS = [
  0x8fd9, 0x4eec, 0x8bf4, 0x6ca1, 0x5bf9, 0x8ba9, 0x8fd8, 0x8fdb,
  0x7ed9, 0x8fc7, 0x4f1a, 0x6765, 0x7740, 0x91cc, 0x4e48, 0x4e3a,
  0x79cd, 0x6837, 0x70b9, 0x5934, 0x9cb7, 0x908b, 0x9062, 0x9aa4,
];

const ANOMALY_CPS = [
  0x3010, 0x52, 0x65, 0x74, 0x72, 0x6f, 0x6d, 0x5b9e, 0x6d4b, 0x3011,
  0x9cb7, 0x9c7c, 0x70e7, 0x00b7, 0x908b, 0x9062, 0x9aa4,
];

function u16be(n) {
  const b = Buffer.alloc(2);
  b.writeUInt16BE(n & 0xffff, 0);
  return b;
}

function i16be(n) {
  const b = Buffer.alloc(2);
  b.writeInt16BE(n, 0);
  return b;
}

function u32be(n) {
  const b = Buffer.alloc(4);
  b.writeUInt32BE(n >>> 0, 0);
  return b;
}

function i32be(n) {
  const b = Buffer.alloc(4);
  b.writeInt32BE(n | 0, 0);
  return b;
}

function pad4(buf) {
  const rem = buf.length & 3;
  return rem === 0 ? buf : Buffer.concat([buf, Buffer.alloc(4 - rem)]);
}

function tableChecksum(buf) {
  const padded = pad4(buf);
  let sum = 0;
  for (let i = 0; i < padded.length; i += 4) {
    sum = (sum + padded.readUInt32BE(i)) >>> 0;
  }
  return sum;
}

/**
 * Build a minimal valid TrueType font covering `codepoints` (all BMP) with an optional
 * variable `wght` axis (100..900, default=100) and `gvar` widening glyph 1 by `+dx` at wght=900.
 */
function buildSyntheticTtfTables(codepoints, { varWghtDx = 0, namedWghtInstances = [] } = {}) {
  const sorted = [...new Set(codepoints)].filter((cp) => cp > 0 && cp < 0xffff).sort((a, b) => a - b);
  const numGlyphs = 2; // glyph 0 = .notdef, glyph 1 = solid rectangle

  // Build simple rectangle glyph (4 points: (100,100)-(300,800))
  const buildSimpleRect = (x0, y0, x1, y1) => {
    // 1 contour, endPtsOfContours=[3], instructionLength=0
    // flags: 0x01 (on-curve) x 4
    // dx: x0, (x1-x0), 0, (x0-x1)
    // dy: y0, 0, (y1-y0), (y0-y1)
    return pad4(Buffer.concat([
      i16be(1), i16be(x0), i16be(y0), i16be(x1), i16be(y1),
      u16be(3), u16be(0),
      Buffer.from([0x01, 0x01, 0x01, 0x01]),
      i16be(x0), i16be(x1 - x0), i16be(0), i16be(x0 - x1),
      i16be(y0), i16be(0), i16be(y1 - y0), i16be(y0 - y1),
    ]));
  };

  const g0 = Buffer.alloc(0);
  const g1 = buildSimpleRect(100, 100, 260, 800);
  const glyf = Buffer.concat([g0, g1]);
  const loca = Buffer.concat([u32be(0), u32be(g0.length), u32be(glyf.length)]);

  const head = Buffer.alloc(54);
  head.writeUInt32BE(0x00010000, 0);
  head.writeUInt32BE(0x00010000, 4);
  head.writeUInt32BE(0x5f0f3cf5, 12); // magic
  head.writeUInt16BE(0x000b, 16);     // flags
  head.writeUInt16BE(1000, 18);       // unitsPerEm
  head.writeInt16BE(100, 36);
  head.writeInt16BE(100, 38);
  head.writeInt16BE(900, 40);
  head.writeInt16BE(800, 42);
  head.writeUInt16BE(8, 46);
  head.writeInt16BE(2, 48);
  head.writeInt16BE(1, 50); // indexToLocFormat = long (32-bit)

  const hhea = Buffer.alloc(36);
  hhea.writeUInt32BE(0x00010000, 0);
  hhea.writeInt16BE(850, 4);  // ascender
  hhea.writeInt16BE(-150, 6); // descender
  hhea.writeUInt16BE(1000, 10);
  hhea.writeUInt16BE(numGlyphs, 34);

  const maxp = Buffer.alloc(32);
  maxp.writeUInt32BE(0x00010000, 0);
  maxp.writeUInt16BE(numGlyphs, 4);
  maxp.writeUInt16BE(4, 6);  // maxPoints
  maxp.writeUInt16BE(1, 8);  // maxContours

  const hmtx = Buffer.concat([
    u16be(1000), i16be(0),
    u16be(1000), i16be(100),
  ]);

  const os2 = Buffer.alloc(78);
  os2.writeUInt16BE(1, 0);
  os2.writeInt16BE(1000, 2);
  os2.writeUInt16BE(400, 4);
  os2.writeUInt16BE(5, 6);
  os2.writeUInt16BE(0x0040, 62);
  os2.writeUInt16BE(sorted[0] ?? 0x20, 64);
  os2.writeUInt16BE(sorted[sorted.length - 1] ?? 0x20, 66);
  os2.writeInt16BE(850, 68);
  os2.writeInt16BE(-150, 70);

  const post = Buffer.alloc(32);
  post.writeUInt32BE(0x00030000, 0);

  // Build cmap format 4 mapping each sorted codepoint -> glyph 1
  const segs = [];
  for (const cp of sorted) {
    if (segs.length > 0 && segs[segs.length - 1].end + 1 === cp) {
      segs[segs.length - 1].end = cp;
    } else {
      segs.push({ start: cp, end: cp });
    }
  }
  segs.push({ start: 0xffff, end: 0xffff });

  // Use glyphIdArray so every mapped codepoint resolves to glyph 1
  const endCodes = [];
  const startCodes = [];
  const idDeltas = [];
  const idRangeOffsets = [];
  const glyphIdArray = [];
  const segCount = segs.length;
  for (let i = 0; i < segCount; i++) {
    const s = segs[i];
    endCodes.push(u16be(s.end));
    startCodes.push(u16be(s.start));
    if (s.start === 0xffff) {
      idDeltas.push(i16be(1));
      idRangeOffsets.push(u16be(0));
    } else {
      idDeltas.push(i16be(0));
      const offsetWords = (segCount - i) + glyphIdArray.length;
      idRangeOffsets.push(u16be(offsetWords * 2));
      for (let cp = s.start; cp <= s.end; cp++) {
        glyphIdArray.push(u16be(1));
      }
    }
  }
  const segCountX2 = segCount * 2;
  let searchRange = 2;
  let entrySelector = 0;
  while (searchRange * 2 <= segCountX2) {
    searchRange *= 2;
    entrySelector += 1;
  }
  const rangeShift = segCountX2 - searchRange;
  const fmt4Body = Buffer.concat([
    u16be(segCountX2), u16be(searchRange), u16be(entrySelector), u16be(rangeShift),
    ...endCodes, u16be(0), ...startCodes, ...idDeltas, ...idRangeOffsets, ...glyphIdArray,
  ]);
  const fmt4 = Buffer.concat([u16be(4), u16be(fmt4Body.length + 6), u16be(0), fmt4Body]);
  const cmap = Buffer.concat([
    u16be(0), u16be(1),
    u16be(3), u16be(1), u32be(12),
    fmt4,
  ]);

  const name = Buffer.concat([u16be(0), u16be(0), u16be(6)]);

  const tables = new Map([
    ["OS/2", os2],
    ["cmap", cmap],
    ["glyf", glyf],
    ["head", head],
    ["hhea", hhea],
    ["hmtx", hmtx],
    ["loca", loca],
    ["maxp", maxp],
    ["name", name],
    ["post", post],
  ]);

  if (varWghtDx > 0) {
    // fvar: 1 axis 'wght' min=100, default=100, max=900
    const instParts = [];
    for (let i = 0; i < namedWghtInstances.length; i++) {
      const w = namedWghtInstances[i];
      instParts.push(Buffer.concat([u16be(256 + i), u16be(0), i32be(Math.round(w * 65536))]));
    }
    const fvar = Buffer.concat([
      u16be(1), u16be(0), // major, minor
      u16be(16),          // axesArrayOffset
      u16be(2),           // reserved
      u16be(1),           // axisCount
      u16be(20),          // axisSize
      u16be(namedWghtInstances.length), // instanceCount
      u16be(8),           // instanceSize (4 + 1*4)
      Buffer.from("wght", "ascii"),
      i32be(100 * 65536),
      i32be(100 * 65536),
      i32be(900 * 65536),
      u16be(0),
      u16be(256),
      ...instParts,
    ]);
    tables.set("fvar", fvar);

    // gvar: 1 shared tuple [+1.0] (wght=900) widening right edge points (idx 1, 2) by +varWghtDx
    // Points for glyph 1: 4 outline points + 4 phantom points = 8 points total.
    // All-points delta encoding: shared points = [0x00] (all points),
    // X deltas (16-bit, run count=7 => control byte 0x47): [0, +dx, +dx, 0, 0, 0, 0, 0]
    // Y deltas (all zeros, run count=7 => control byte 0x87)
    const serialized = Buffer.concat([
      Buffer.from([0x00]), // point numbers: all points
      Buffer.from([0x47]), // 8 int16 X deltas
      i16be(0), i16be(varWghtDx), i16be(varWghtDx), i16be(0),
      i16be(0), i16be(0), i16be(0), i16be(0),
      Buffer.from([0x87]), // 8 zero Y deltas
    ]);
    // TupleVariationHeader: variationDataSize, tupleIndex=0x2000 (PRIVATE_POINT_NUMBERS) | 0 (shared tuple 0)
    const g1VarData = pad4(Buffer.concat([
      u16be(1),          // tupleVariationCount = 1 (no shared points)
      u16be(4 + 4),      // dataOffset = header(4) + 1 tuple header(4)
      u16be(serialized.length),
      u16be(0x2000),     // PRIVATE_POINT_NUMBERS, shared tuple index 0
      serialized,
    ]));

    // gvar header (20 bytes) + 3 uint32 offsets (12 bytes) + sharedTuples (2 bytes -> padded to 4) + data
    const sharedTuplesOff = 20 + (numGlyphs + 1) * 4;
    const sharedTuples = pad4(i16be(0x4000)); // +1.0 in F2DOT14
    const glyphVarDataOff = sharedTuplesOff + sharedTuples.length;
    const gvar = Buffer.concat([
      u16be(1), u16be(0),          // version 1.0
      u16be(1),                    // axisCount
      u16be(1),                    // sharedTupleCount
      u32be(sharedTuplesOff),
      u16be(numGlyphs),
      u16be(1),                    // flags: bit 0 = 32-bit offsets
      u32be(glyphVarDataOff),
      u32be(0),                    // glyph 0 offset
      u32be(0),                    // glyph 1 offset (glyph 0 empty)
      u32be(g1VarData.length),     // end offset
      sharedTuples,
      g1VarData,
    ]);
    tables.set("gvar", gvar);
  }

  return tables;
}

function serializeTtf(tables) {
  const tags = [...tables.keys()].sort();
  const n = tags.length;
  let searchRange = 16;
  let entrySelector = 0;
  while (searchRange * 2 <= n * 16) {
    searchRange *= 2;
    entrySelector += 1;
  }
  const rangeShift = n * 16 - searchRange;
  const header = Buffer.concat([
    u32be(0x00010000), u16be(n), u16be(searchRange), u16be(entrySelector), u16be(rangeShift),
  ]);
  let offset = 12 + n * 16;
  const records = [];
  const bodies = [];
  for (const tag of tags) {
    const raw = tables.get(tag);
    const padded = pad4(raw);
    records.push(Buffer.concat([
      Buffer.from(tag, "ascii"),
      u32be(tableChecksum(raw)),
      u32be(offset),
      u32be(raw.length),
    ]));
    bodies.push(padded);
    offset += padded.length;
  }
  return Buffer.concat([header, ...records, ...bodies]);
}

function serializeTtc(tableSets) {
  // TTC v1 header: 'ttcf' + version(0x00010000) + numFonts + offsets[numFonts]
  const numFonts = tableSets.length;
  const ttcHeaderSize = 12 + numFonts * 4;
  const sfntHeaders = [];
  let tableDirEnd = ttcHeaderSize;
  const fontOffsets = [];
  for (const tables of tableSets) {
    fontOffsets.push(tableDirEnd);
    tableDirEnd += 12 + tables.size * 16;
  }
  let dataOffset = tableDirEnd;
  const bodies = [];
  for (const tables of tableSets) {
    const tags = [...tables.keys()].sort();
    const n = tags.length;
    let searchRange = 16;
    let entrySelector = 0;
    while (searchRange * 2 <= n * 16) {
      searchRange *= 2;
      entrySelector += 1;
    }
    const rangeShift = n * 16 - searchRange;
    const hdr = Buffer.concat([
      u32be(0x00010000), u16be(n), u16be(searchRange), u16be(entrySelector), u16be(rangeShift),
    ]);
    const records = [];
    for (const tag of tags) {
      const raw = tables.get(tag);
      const padded = pad4(raw);
      records.push(Buffer.concat([
        Buffer.from(tag, "ascii"),
        u32be(tableChecksum(raw)),
        u32be(dataOffset),
        u32be(raw.length),
      ]));
      bodies.push(padded);
      dataOffset += padded.length;
    }
    sfntHeaders.push(Buffer.concat([hdr, ...records]));
  }
  return Buffer.concat([
    Buffer.from("ttcf", "ascii"),
    u32be(0x00010000),
    u32be(numFonts),
    ...fontOffsets.map(u32be),
    ...sfntHeaders,
    ...bodies,
  ]);
}

function findRealNotoSansSc() {
  let cur = repoRoot;
  for (let i = 0; i < 6; i++) {
    for (const rel of [
      "dist/retrom-inputs/font/NotoSansSC.ttf",
      "project/retrom-core/OpenShiina/dist/retrom-inputs/font/NotoSansSC.ttf",
      "project/retrom-core/ai5-sdl2/dist/retrom-inputs/font/NotoSansSC.ttf",
    ]) {
      const cand = path.join(cur, rel);
      if (fs.existsSync(cand)) return cand;
    }
    const parent = path.dirname(cur);
    if (parent === cur) break;
    cur = parent;
  }
  return "";
}

test("normalizeTextHook validates RTXTTHK1 host input cleanly", () => {
  assert.equal(AI5_TEXT_HOOK_MOUNT_PATH, "/retrom/text_hook.bin");
  assert.equal(normalizeTextHook(null), null);
  assert.equal(normalizeTextHook(undefined), null);
  assert.equal(normalizeTextHook(new Uint8Array(0)), null);
  assert.equal(normalizeTextHook(new ArrayBuffer(0)), null);

  const src = new Uint8Array([0, 1, 0x52, 0x54, 0x58, 0x54, 9]);
  const sliceView = src.subarray(2, 6);
  const normView = normalizeTextHook(sliceView);
  assert.ok(normView instanceof Uint8Array);
  assert.deepEqual([...normView], [0x52, 0x54, 0x58, 0x54]);
  // Verify defensive copy
  src[2] = 0xff;
  assert.equal(normView[0], 0x52);

  const ab = new Uint8Array([10, 20, 30]).buffer;
  const normAb = normalizeTextHook(ab);
  assert.ok(normAb instanceof Uint8Array);
  assert.deepEqual([...normAb], [10, 20, 30]);

  for (const bad of ["RTXTTHK1", 123, {}, [], true]) {
    assert.throws(() => normalizeTextHook(bad), /AI5_TEXT_HOOK_INVALID/);
  }
});

test("RTXTTHK1 hook, VM UTF-8 interception, SC_COVERAGE_PROBE & wght=400 pinning pass", () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), "ai5-text-hook-test-"));
  const fixtureDir = path.join(tmpDir, "fixtures");
  fs.mkdirSync(fixtureDir, { recursive: true });
  const binPath = path.join(tmpDir, "retrom_text_hook_test");
  try {
    const fullScCps = [...new Set([...SC_PROBE_CPS, ...ANOMALY_CPS, 0x0041])];
    const jpOnlyCps = [0x0041, 0x3042, 0x3044, 0x30a2, 0x65e5, 0x672c];
    const missing3 = new Set([0x9cb7, 0x908b, 0x9062]); // 鲷, 邋, 遢
    const subsetMissing3Cps = fullScCps.filter((cp) => !missing3.has(cp));

    const fullScTables = buildSyntheticTtfTables(fullScCps);
    const jpOnlyTables = buildSyntheticTtfTables(jpOnlyCps);
    const subsetTables = buildSyntheticTtfTables(subsetMissing3Cps);
    const varNamelessTables = buildSyntheticTtfTables(fullScCps, { varWghtDx: 500 });
    const varNamedTables = buildSyntheticTtfTables(fullScCps, {
      varWghtDx: 500,
      namedWghtInstances: [100, 400, 700],
    });

    fs.writeFileSync(path.join(fixtureDir, "full_sc.ttf"), serializeTtf(fullScTables));
    fs.writeFileSync(path.join(fixtureDir, "jp_only.ttf"), serializeTtf(jpOnlyTables));
    fs.writeFileSync(path.join(fixtureDir, "subset_missing_3.ttf"), serializeTtf(subsetTables));
    fs.writeFileSync(path.join(fixtureDir, "mixed.ttc"), serializeTtc([jpOnlyTables, fullScTables]));
    fs.writeFileSync(path.join(fixtureDir, "var_wght_nameless.ttf"), serializeTtf(varNamelessTables));
    fs.writeFileSync(path.join(fixtureDir, "var_wght_named.ttf"), serializeTtf(varNamedTables));

    const cc = process.env.CC || "cc";
    let ftCflags = ["-I/usr/include/freetype2"];
    let ftLibs = ["-lfreetype"];
    try {
      ftCflags = execFileSync("pkg-config", ["--cflags", "freetype2"], { encoding: "utf8" })
        .trim()
        .split(/\s+/)
        .filter(Boolean);
      ftLibs = execFileSync("pkg-config", ["--libs", "freetype2"], { encoding: "utf8" })
        .trim()
        .split(/\s+/)
        .filter(Boolean);
    } catch {
      // Fall back to default system FreeType flags.
    }

    const args = [
      "-std=gnu11",
      "-O2",
      "-Wall",
      "-Wno-unused-parameter",
      "-Wno-sign-compare",
      "-Itests/stub_sdl",
      "-Iinclude",
      "-Isrc",
      "-Isubprojects/libai5/include",
      "-Isubprojects/libai5/nulib/include",
      ...ftCflags,
      "tests/retrom_text_hook_test.c",
      "src/retrom_text_hook.c",
      "src/retrom_encoding.c",
      "src/retrom_font.c",
      "src/vm.c",
      "src/yuno.c",
      "src/doukyuusei.c",
      "src/isaku/isaku.c",
      "src/aishimai.c",
      "src/shuusaku/shuusaku.c",
      "subprojects/libai5/src/mes/codes.c",
      "subprojects/libai5/src/mes/system.c",
      "subprojects/libai5/nulib/src/buffer.c",
      "subprojects/libai5/nulib/src/file.c",
      "subprojects/libai5/nulib/src/port.c",
      "subprojects/libai5/nulib/src/sds.c",
      "subprojects/libai5/nulib/src/utfsjis.c",
      ...ftLibs,
      "-lm",
      "-o",
      binPath,
    ];
    execFileSync(cc, args, { cwd: repoRoot, stdio: "pipe" });
    const realNoto = findRealNotoSansSc();
    const out = execFileSync(binPath, [repoRoot, fixtureDir, realNoto], {
      cwd: repoRoot,
      encoding: "utf8",
    });
    assert.match(out, /ALL AI5WIN RETROM TEXT HOOK & FONT COVERAGE TESTS PASSED/);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

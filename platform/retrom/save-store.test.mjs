import assert from "node:assert/strict";
import test from "node:test";
import {SaveStore, savePath} from "./save-store.mjs";

test("savePath lowercases ASCII paths and rejects traversal", () => {
  assert.equal(savePath("FLAG01"), "flag01");
  assert.equal(savePath("Save/FLAG09"), "save/flag09");
  assert.throws(() => savePath("../flag00"), /AI5_SAVE_PATH_INVALID/);
  assert.throws(() => savePath("foo\\bar"), /AI5_SAVE_PATH_INVALID/);
  assert.throws(() => savePath(""), /AI5_SAVE_PATH_INVALID/);
});

test("SaveStore tracks FLAG save writes, exports, restores, and acknowledges", () => {
  const store = new SaveStore("game-scope");
  assert.equal(store.status().progress, false);
  assert.equal(store.status().changed, false);
  assert.throws(() => store.export(), /AI5_NO_SAVE/);

  const slotData = new Uint8Array(4096);
  slotData[0] = 0x53;
  slotData[1] = 0x54;
  store.write("FLAG01", slotData);

  const st1 = store.status();
  assert.equal(st1.progress, true);
  assert.equal(st1.changed, true);
  assert.equal(st1.revision, "1");

  const exported = store.export();
  assert.equal(exported.snapshot.format, "ai5-save-files");
  assert.equal(exported.snapshot.version, 1);
  assert.equal(exported.snapshot.files.length, 1);
  assert.equal(exported.snapshot.files[0].path, "flag01");

  store.acknowledge(exported.revision);
  assert.equal(store.status().changed, false);

  // Idempotent write does not bump revision
  store.write("flag01", slotData);
  assert.equal(store.status().changed, false);
  assert.equal(store.status().revision, "1");

  // Restore roundtrip
  const restored = new SaveStore("game-scope", exported.snapshot);
  assert.equal(restored.status().progress, true);
  assert.equal(restored.status().changed, false);
  assert.equal(restored.entries().length, 1);
  assert.deepEqual(restored.entries()[0].bytes, slotData);
});

test("SaveStore rejects wrong scope or malformed snapshot", () => {
  assert.throws(
    () => new SaveStore("scope-a", {format: "ai5-save-files", version: 1, scope: "scope-b", files: []}),
    /AI5_SAVE_INVALID/,
  );
  assert.throws(
    () => new SaveStore("scope-a", {format: "other", version: 1, scope: "scope-a", files: []}),
    /AI5_SAVE_INVALID/,
  );
});

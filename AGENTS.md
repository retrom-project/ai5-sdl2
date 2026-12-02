# ai5-sdl2 Retrom Fork Guide

This repository is the Retrom WebAssembly fork of `nunuhara/ai5-sdl2` (GPL-2.0-or-later) for elf's AI5WIN / AIWIN engine.

## Branching & Provenance

- `master` mirrors `https://github.com/nunuhara/ai5-sdl2` (do not commit Retrom patches onto `master`).
- `retrom/gad7a703f1c9f` is the Retrom maintenance branch for upstream commit `ad7a703f1c9f56e127d23c10d54fec0dcd4eaef3`.
- Keep `subprojects/libai5` and `subprojects/libai5/nulib` clean and untouched; Retrom Web overrides live in `src/` and `platform/retrom/`.

## Architecture Boundaries

- Emscripten builds run `ai5` on a dedicated pthread (`-pthread -sPROXY_TO_PTHREAD=1 -sOFFSCREEN_FRAMEBUFFER=1 -sWASM_WORKERS=1 -sAUDIO_WORKLET=1 -sWASMFS=1`) using SDL2 software renderer to avoid pthread WebGL warnings.
- `/game` uses a custom case-insensitive read-only WASMFS backend (`src/retrom_wasmfs.cpp`) with O(1) directory lookups and a bounded 256 KiB block LRU backed by Retrom's `SharedArrayBuffer` Content I/O bridge (`IndexedProjectContent`). `.arc` packs are read lazily via `fseek`/`fread` and never materialized upfront or `mmap`ped.
- `/save` uses a custom writable tracking WASMFS backend (`src/retrom_wasmfs.cpp`) with copy-on-write from `/game` for pre-shipped `FLAG*` save slots so `/game` remains immutable and all save/quicksave mutations persist via Retrom `GAME_SAVE`.
- Secondary SDL2 windows (`src/isaku/item_window.c`, `src/popup_menu.c`, `src/shuusaku/schedule.c`, `src/shuusaku/status.c`) are folded into in-canvas overlays under `#ifdef __EMSCRIPTEN__`.
- Browser native `window.alert`, `window.confirm`, `window.prompt`, `SDL_ShowSimpleMessageBox`, and `SDL_ShowMessageBox` are strictly forbidden; all dialogs route through `retrom_show_dialog()` to the custom in-page `<dialog>` modal in `platform/retrom/dialogs.mjs`.
- Audio uses `libsndfile` (PCM, IMA ADPCM, MS ADPCM, OGG/Vorbis) + `sts_mixer` rendered in an Emscripten Wasm AudioWorklet connected to host master volume control.

## Candidate Build Interface

- Entrypoint: `.github/rpg-runtime/build-candidate.sh <absolute-empty-output-dir>`
- Invokes `tools/build_retrom_candidate.py` using pinned Emscripten 6.0.9, verifies zero native browser dialog calls in built JS, runs JS unit tests (`platform/retrom`), packages GPL-2.0 corresponding source (`ai5-source.tar.gz`, deterministic mtime=0/uid=0/gid=0) and licenses, and writes `retrom-core-candidate.json`.

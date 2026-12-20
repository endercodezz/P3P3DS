---
name: n3ds-platform
description: Guide native New Nintendo 3DS backend implementation using libctru, citro3d, PICA200 GPU translation, NDSP audio, and SDMC storage.
---

# New 3DS platform

Use when working on `platform/3ds/` (libctru, citro3d, ndsp, threads, memory), the PICA200 GE renderer, the `.3dsx` build and its diagnosis in Azahar, or the P3P3DS Builder and its releases.

## 1. Boundaries and references

- `core/` stays target-agnostic; PC-only code (Win32, SDL, ...) goes to `platform/pc/`, 3DS code to `platform/3ds/`.
- Read `3ds/libctru/`, `3ds/citro3d/`, `3ds/3ds-examples/`; a complete MIPS-on-3DS backend: `references/DaedalusX64-3DS/Source/SysCTR/` (`Graphics/GraphicsContextCTR.cpp`, `Graphics/NativeTextureCTR.cpp`, `HLEAudio/`).
- Design and measurements: `docs/3DS_PLATFORM.md` (debug switches in section 10).

## 2. Hardware facts to respect

- `osSetSpeedupEnable(true)` raises the clock to 804 MHz with L2 cache, but fails silently when `ptm:sysm` cannot be opened: check the clock before trusting speed numbers.
- `APT_SetAppCpuTimeLimit` unlocks a thread on core 1 (system core), not core 2. Core 2 needs exheader kernel flag 0x2000 or the BASE memory region (libctru `thread.h`). `threadCreate` returns NULL when a core is unavailable: fall back to core 0, and join threads on exit.
- Memory: `linearAlloc` for anything the GPU reads by DMA (command buffers, vertex arrays, textures), `vramAlloc` for render targets and depth buffers, `malloc` for the rest including the 32 MiB guest RAM. Check every allocation.
- Texture formats and swizzling: verify against `3ds/citro3d` (`C3D_TexUpload`, `C3D_SyncDisplayTransfer`) and measure before choosing a path.

## 3. Build, run and diagnose the .3dsx

- Build only from devkitPro's msys2 bash (Windows cmake is rejected by `3DS.cmake`):
  `<devkitPro>/msys2/usr/bin/bash.exe -lc "export DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM; cd <repo> && make -C build/3ds -j10"`
  (first time: `cmake -S platform/3ds -B build/3ds -G 'Unix Makefiles' -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/3DS.cmake -DCMAKE_BUILD_TYPE=Release`, plus `-DPython3_EXECUTABLE=<host python>` if msys2 has none).
- Code size is the constraint (`docs/3DS_PLATFORM.md` 8.5). Never add a define that changes `Runtime`'s layout to only some targets; a define in `p3p_aot`'s flags rebuilds all 237 units (~9 min): put runtime-only defines on `psprecomp_runtime`.
- Azahar (New 3DS mode), ISO in its virtual `sdmc/p3p3ds/`. Unattended runs use `sdmc/p3p3ds/autotest/` (`input.txt`, `stop.txt`, `dump_every.txt`, `ms0/`); PC input scripts need other timings there (`docs/CURRENT_STATE.md`). A killed run writes no final report: create an empty `sdmc/p3p3ds/report_live.txt` first, or quit with START+SELECT.
- Never write an autotest route blind. Play it one step at a time with `tools/live_play.py` (portable Azahar only): `start --app <3dsx> --ms0 <saves> --savedata <slot>`, `press CROSS --wait 60` (the paused screen goes to `.tmp/live/frame.png`), `stop --save <route>`. After a load use `--idle 120`. The saved route is an `input.txt`; check that the report's `marks` show `btl@`/`btlend@` before comparing battle speed. The same tool is an MCP server, off by default: `claude --mcp-config tools/live_play.mcp.json`.
- `sdmc/p3p3ds/report.txt`: `stage`, heap, linear memory, `failed alloc: <bytes> from <addr>`. Resolve addresses, and the PC/LR of a Luma crash screen, with `arm-none-eabi-addr2line -f -C -i -e build/3ds/p3p3ds.elf <addr>` on the ELF of exactly that build (`build <id>` in the report).
- The maintainer may run Azahar too: do not kill an instance you did not start; check a report's build id and timestamp before trusting it. Window screenshot: `powershell -NoProfile -ExecutionPolicy Bypass -File .claude/skills/n3ds-platform/scripts/azahar_shot.ps1 -Out .tmp/azahar/shot.png`.
- Never write the maintainer's `sdmc` or emulator paths into tracked files.

## 4. P3P3DS Builder and releases

- Sources in `platform/pc/builder/`: `pipeline.cpp` (build steps), `psp_eboot.cpp` (decryption), `builder_main.cpp` (Win32 wizard), `fun_facts.hpp`. The flags in `pipeline.cpp` (`kSizeFlags`, `kHotFlags`) must match `P3P_AOT_OPT` and `P3P_AOT_HOT_OPT` in `platform/3ds/CMakeLists.txt`; unit count, load base and the `-O2` unit list come from `profiles/p3p/config/aot_layout.cmake`; runtime-layout defines must match the prebuilt objects.
- Without `profiles/p3p/game/eboot.elf` both CMake projects skip game-derived targets (`P3P_HAVE_GAME`); the runner objects are the object library `p3p3ds_objects`.
- Test without the window: `P3P3DS-Builder.exe --cli --iso <iso> [--jobs n]`, then run `output/p3p3ds.3dsx` in Azahar. Never ship a `.3dsx`, `work/` or `output/`: they contain code made from the game.
- Release: bump `FileVersion`/`FILEVERSION` in `platform/pc/builder/builder.rc` in a pull request (AGENTS.md section 16); after the merge, on an updated `master`, `git tag vX` and `git push origin vX` (only when the user asks). `.github/workflows/release.yml` builds and publishes, and fails if the tag does not match `builder.rc`. Watch with `gh run watch`; dry run: `gh workflow run release.yml -f ref=master`. The release text is the version's section of `docs/RELEASE_NOTES.md`; write it in the same pull request as the version. The dry run leaves the exact release files and text in its `release` artifact.
- By hand (fallback): `python platform/pc/builder/make_release.py --version X --devkitpro <dir>` -> `out/P3P3DS-Builder-X/` + archive (it deletes and recreates that folder, `work/` cache included).
- Facts in `fun_facts.hpp` must be well-known public facts or P3P3DS measurements.

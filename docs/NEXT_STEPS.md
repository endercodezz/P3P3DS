# P3P3DS — Next Steps

Updated 2026-12-25. What is done and measured lives in [`CURRENT_STATE.md`](CURRENT_STATE.md); this file only lists what comes next, in the maintainer's priority order. Every step names how it will be verified (AGENTS.md section 3: measure first). Each step is tracked as a [GitHub issue](https://github.com/endercodezz/P3P3DS/issues) and lands through a pull request that closes it (AGENTS.md section 16).

## Where the project stands (0.5.0)

- Whole `.text` statically recompiled, HLE kernel, VFS with the mod chain, GE executor, deterministic PC runner with scripted input; the PC route plays through the first battle (maintainer's save, local route).
- New 3DS (0.3.0/0.3.1, New 2DS XL): PICA200 renderer with a vertex shader (transform, skinning, lighting), GE back end on core 2, real-time pacing, save/load menu on the bottom screen. Dorm 28-30 fps, dialogue mostly 30, battle 16-25 fps; a user's 0.3.1 run at 97-99 % speed; no sound, no opening movie.
- 0.3.2 includes the startup logo fix (4d198db, verified in Azahar and reported working by the maintainer on console in [#5](https://github.com/endercodezz/P3P3DS/issues/5)).
- 0.3.3: texture packs made for PPSSPP convert with `tools/texpack` and replace textures on the PC ([#62](https://github.com/endercodezz/P3P3DS/pull/62)); the New 3DS path (`sdmc:/p3p3ds/textures`) is in the build ([#23](https://github.com/endercodezz/P3P3DS/issues/23)). The Builder shows when a newer release exists ([#67](https://github.com/endercodezz/P3P3DS/issues/67)).
- 0.3.4: `report.txt` is no longer written during play ([#71](https://github.com/endercodezz/P3P3DS/issues/71)), a failed or interrupted save keeps the old one ([#101](https://github.com/endercodezz/P3P3DS/issues/101)), the Builder imports PSP and PPSSPP saves ([#111](https://github.com/endercodezz/P3P3DS/issues/111)), 11.2 MiB more heap on the 3DS in Azahar ([#107](https://github.com/endercodezz/P3P3DS/issues/107)), and fixes in memory and thread services. The maintainer reports that it works on a console; slow SD cards and an imported save are not confirmed there yet ([#66](https://github.com/endercodezz/P3P3DS/issues/66)).
- 0.4.0: sound through NDSP ([#162](https://github.com/endercodezz/P3P3DS/pull/162), closes [#14](https://github.com/endercodezz/P3P3DS/issues/14)), the PICA200 and pacing work of [#163](https://github.com/endercodezz/P3P3DS/pull/163), GE display lists on core 2 by default ([#161](https://github.com/endercodezz/P3P3DS/pull/161)), the bottom-screen Settings / Debug / Credits menu ([#157](https://github.com/endercodezz/P3P3DS/pull/157), [#168](https://github.com/endercodezz/P3P3DS/pull/168)), the Builder's Mods tab ([#126](https://github.com/endercodezz/P3P3DS/pull/126)) and a Linux update notice ([#172](https://github.com/endercodezz/P3P3DS/pull/172)). On the maintainer's New 2DS XL (build beaf186): 30 fps with sound in the field, a Persona summon and the first battle, 99-100 % of real time.
- 0.4.1 ([#221](https://github.com/endercodezz/P3P3DS/issues/221)): the Builder generates the same code as the 3DS CMake build, with the native walk and attack routines ([#215](https://github.com/endercodezz/P3P3DS/pull/215)); the opening movie is always skipped on the 3DS and its setting is gone ([#219](https://github.com/endercodezz/P3P3DS/pull/219)); the Builder exports saves to a PSP or PPSSPP ([#193](https://github.com/endercodezz/P3P3DS/pull/193)) and has `--progress-json` ([#184](https://github.com/endercodezz/P3P3DS/pull/184)); texture evictions are batched ([#206](https://github.com/endercodezz/P3P3DS/pull/206)); an experimental macOS build script ([#204](https://github.com/endercodezz/P3P3DS/pull/204), [#216](https://github.com/endercodezz/P3P3DS/pull/216), [#217](https://github.com/endercodezz/P3P3DS/pull/217)). Not yet measured on hardware.
- 0.5.0 ([#293](https://github.com/endercodezz/P3P3DS/issues/293)): the P3P3DS Launcher for Windows, Linux and macOS replaces the Builder's window and updates itself; fan translations, several mods in order, sending over Wi-Fi; CPU and VFPU arithmetic closer to the PSP; the fixes of [#279](https://github.com/endercodezz/P3P3DS/issues/279)-[#287](https://github.com/endercodezz/P3P3DS/issues/287). There is no 0.4.2.
- 0.5.1 ([#326](https://github.com/endercodezz/P3P3DS/issues/326)): builds from the Spanish translation's ISO, the launcher in Spanish.
- P3P3DS Launcher with the console Builder inside; releases built by GitHub Actions.

## PSPRecomp function-level generation ([#148](https://github.com/endercodezz/P3P3DS/issues/148))

[VERIFIED] S0, direct GPR destinations (#207) and Builder profile alignment (#208) are complete. See the #148, #207 and #208 entries in [CURRENT_STATE.md](CURRENT_STATE.md). The 11.6% S0 sample share combines unit entry and dispatch. It cannot be attributed to sequential exits alone.

1. **#209 complete** [VERIFIED] The [guarded prototype](VERIFICATION.md#sequential-chaining-experiment-209-2026-12-13) reduced outer dispatch iterations by 13.91% without a repeatable first-battle speedup on PC. Keep the existing sequential exits.
2. **#210 complete** [VERIFIED] [Opt-in integer leaves](VERIFICATION.md#integer-leaf-registers-210) passed 30,976 direct differential cases. Leave defaults unchanged pending investigation of the larger `-Os` frame and hardware measurements.
3. **#211** [VERIFIED] A [local memory view](VERIFICATION.md#local-memory-view-in-direct-functions-211-2026-12-20) makes the ARM code of leaves smaller. Register and FPR locals make it larger and were dropped. First battle in Azahar: 0.5 % less CPU time, the same full speed. Do not start S2 (#212) unless a New 3DS shows a clear gain.
4. **#212** If S1 pays off, measure host stack peaks and thread lifetimes. Test checked returns and resumption across HLE calls, yields and callbacks with thread tests, title and first-day routes. Decide on fibers from those measurements.
5. **#213** Record coverage, fallback counts, reproducibility, generated size, compiler memory and comparable New 3DS runs in #148. Keep the fallback and require a documented decision before switching defaults.

## Other performance work

- **#179** is the priority for later gameplay. [VERIFIED] The player reports the largest drop during exploration near floor 25 ([issue and follow-up](https://github.com/endercodezz/P3P3DS/issues/179)). Compare the same save, camera and settings at session start and after extended play. Record frame rate, GE worker time, draws, vertices, uploads and free linear memory. [UNVERIFIED] Whether time in session explains the slowdown. Recheck field and first battle after any fix.
- **#198 / #19** Measure movie decoding on hardware against reference frames before selecting a decoder. **#178** (60 fps) is closed: the load measured so far leaves no room for it.
- **Host and tools** Preserve differential coverage and deliberately detect a changed RAM byte (#48), the replay itself is 29 % faster since #49. Gate the ISPC experiment (#54) on identical frames and events; rasterising takes 60 % of the replay (29.1 and 34.7 s with it, 11.6 and 11.9 s without). Compare three runs per variant for each task.

## 1. Battle speed (#16, closed)

[VERIFIED] The first battle reached 30 fps at the command menu on the maintainer's New 2DS XL (build `beaf186`), with one reported dip to 29 during battle. See [CURRENT_STATE.md](CURRENT_STATE.md), #175. Treat this scene as a regression check alongside #179. The opt-in GE experiment (#150) preceded the switch to core 2 by default (#160).

## 2. Field speed (#17, closed)

[VERIFIED] The same #175 report records 30 fps in the field at vblank 12,601. [UNVERIFIED] Sustained speed on later floors under the same settings. Use the #179 route above for that question.

## 3. Sound — [#14](https://github.com/endercodezz/P3P3DS/issues/14)

Implemented in [#162](https://github.com/endercodezz/P3P3DS/pull/162): NDSP output fed from the virtual-clock mixer, on core 2 when available; the virtual-time policy it relies on is in [`3DS_PLATFORM.md`](3DS_PLATFORM.md) section 3.1 ([#15](https://github.com/endercodezz/P3P3DS/issues/15)). Checked on hardware on 2026-12-11 (build beaf186, maintainer's New 2DS XL): no crackle or desync heard in the field, a Persona summon and the first battle; #14 closed.

## Correctness defects (code review of 2026-10-08)

Reproduced in unit tests or confirmed in code, not yet seen to change P3P's behaviour; fix one per pull request, each with a regression test and an unchanged replay:

- GE: callback and signal timing ([#11](https://github.com/endercodezz/P3P3DS/issues/11)) is closed: P3P uses none of the missing cases. The portrait fringe ([#4](https://github.com/endercodezz/P3P3DS/issues/4)) was not seen on hardware with build beaf186 and is closed.
- Recompiler: FPU/VFPU edge cases ([#12](https://github.com/endercodezz/P3P3DS/issues/12)).

## Code and memory audit (2026-12-09)

Read through `core/`, `platform/3ds`, `platform/pc` and the Builder for resource lifetimes, untrusted input and structure; cppcheck 2.20 (`--enable=warning,performance,portability`) found nothing that touches memory. AddressSanitizer and LeakSanitizer are not available with the MinGW toolchain on Windows; UBSan runs locally in trap mode (`-fsanitize=undefined -fsanitize-undefined-trap-on-error -D_GLIBCXX_ASSERTIONS`, no runtime library needed). One item per pull request, each with a test:

- **P0** PARAM.SFO reader reads past the file (`core/src/hle/savedata.cpp`, key without a NUL; 32-bit wrap of `values + offset` on the 3DS); the Builder had a second copy (`game_prep.cpp`). One checked reader in `core/src/sfo.cpp` ([#130](https://github.com/endercodezz/P3P3DS/issues/130)).
- **P1** No sanitizer build: an ASan + LSan + UBSan job for the unit tests in the Linux CI (game-free tests only), and a `P3P_SANITIZE` CMake option for local Linux builds.
- **P1** Builder: `PostMessageW` with a `new`-allocated payload leaks it when the post fails (window closed, or the 10,000-message queue full during a long compile log): `platform/pc/builder/builder_main.cpp` (`WM_BUILD_PROGRESS`, `WM_BUILD_LOG`). `WM_UPDATE_FOUND` already handles it.
- **P1** 3DS renderer start: `linearAlloc`, `vramAlloc` and `C3D_TexInit` results unchecked in `GpuRenderer::GpuRenderer` (`platform/3ds/gpu_renderer.cpp`); a failure crashes later instead of being reported.
- **P1** 3DS memory over a session: the report shows heap in use and linear free at one moment (`platform/3ds/main.cpp`, `report_text`); add the session's peak heap and lowest linear free, so that growth over long play (battles, area changes, loads) shows in `report.txt`. Then a long autotest in Azahar compared at its start and end.
- **P2** `IsoFileSystem::load_directory` (`core/src/vfs.cpp`) sizes its buffer from the image and recurses into every directory record: a damaged image can ask for 4 GiB or loop through the same directories (depth limit 32, but no visited set).
- **P2** `GpuRenderer::set_trace` file is closed only after its frame budget; a renderer destroyed earlier leaks it and loses the buffered trace.
- **P2** Structure: `main()` of `platform/3ds/main.cpp` (about 300 lines), `core/src/hle/threadman.cpp` (1,262 lines); the "does `sdmc:/p3p3ds/<flag>.txt` exist" pattern is repeated about ten times in `platform/3ds`.
- **P3** `AsyncRenderer` `Call` records delete their `std::function` by hand after the call (`core/src/ge/async_renderer.cpp`); `unique_ptr` makes it exception-safe. Unchecked `freopen` in the Builder console mode.
- Not applicable yet: NDSP buffers (no 3DS audio output, [#14](https://github.com/endercodezz/P3P3DS/issues/14)).

## Later

- **Saves**: the Builder moves saves both ways between PSP/PPSSPP and P3P3DS ([#111](https://github.com/endercodezz/P3P3DS/issues/111), [#20](https://github.com/endercodezz/P3P3DS/issues/20)); a load of an exported save in PPSSPP and on a real PSP is still to be confirmed.
- **Opening movie**: H.264 + ATRAC3plus decoding ([#19](https://github.com/endercodezz/P3P3DS/issues/19), plan below); until then the movie is skipped.
- **`.cia` packaging** from the Builder ([#21](https://github.com/endercodezz/P3P3DS/issues/21)).
- **Mods**: mods from `p3p-cpk bind` run in Azahar; several can be installed together, also with a translation ([#274](https://github.com/endercodezz/P3P3DS/issues/274)). Still open is a hardware test ([#23](https://github.com/endercodezz/P3P3DS/issues/23)); a 60 fps patch only as a separate mod (the game paces itself with `WaitVblankStartMultiCB(2)` and its logic is per frame [INFERRED]).
- **More translations** ([#180](https://github.com/endercodezz/P3P3DS/issues/180)): the choice works with Russian 0.8.3, and the Spanish 1.4 images build as they are ([#321](https://github.com/endercodezz/P3P3DS/issues/321)); the Portuguese whole-ISO xdelta needs a step that patches the image first. Known translations: [`P3P_RESEARCH.md`](P3P_RESEARCH.md) section 6.4.
- Builder: detection of devkitPro installs in other places ([#22](https://github.com/endercodezz/P3P3DS/issues/22)).

## Not feasible with this design: Old 3DS / 2DS — [#24](https://github.com/endercodezz/P3P3DS/issues/24), closed

Requested by many players; it would need a different program, not tuning. [VERIFIED] 0.2.9 stops cleanly at start on an Old 3DS: it cannot allocate the 32 MiB PSP RAM (`CURRENT_STATE.md`, 2026-10-11). About 112 MB of application memory are needed (about 41 MB code, 32 MiB PSP RAM, 10-15 MB function tables), while the Old 3DS offers at most 96 MB and a 268 MHz CPU without L2 cache (New 3DS: 804 MHz with L2). Directions to measure first: much smaller code (compile only hot code ahead of time, interpret the rest), less host memory per PSP byte, and whether any frame rate is reachable at 268 MHz at all.

---

### Render correctness reference

The maintainer compared the first-day screens (logos, title, main menu, protagonist selection, Dark Hour lobby, name entry, Mitsuru introduction, own room, next morning, school lobby) and the first battle with the original game. New renderer work is checked against these screens, the PC renderer's frames of the same route and the deterministic frame hashes of the input scripts in `profiles/p3p/input/`. On the 3DS, frame dumps (`sdmc:/p3p3ds/dump_every.txt`) are compared with the PC frames.

### Movie and audio decoding plan (sceMpeg / ATRAC3plus)

Interface in place: `core/include/p3p3ds/hle/mpeg.hpp` `MpegDecoder` receives each demultiplexed AU (`decode_video` writes a picture into guest memory, `decode_audio` writes 2048 stereo S16 samples). The default is `MovieMpegDecoder`: black pictures (`BlankMpegDecoder`) and ATRAC3plus sound decoded by `third_party/atrac3plus` (#200). Container behaviour is verified against `pspautotests/tests/video/mpeg/basic.expected`. P3P's only movie is `USRDIR/sound/pmsf/P3OPMV_P3P.pmsf` (`_P3PB` variant): H.264 2,997 AUs at 29.97 fps, ATRAC3plus 2,156 frames of 752 bytes.

The streams ([#196](https://github.com/endercodezz/P3P3DS/issues/196), ffprobe `trace_headers` on the local ISO): both movies are H.264 **Main profile, CABAC, level 2.1**, 480x272 without cropping, progressive, I and P slices only (no B), one reference frame, weighted prediction in a few PPS; audio ATRAC3plus stereo 44.1 kHz, 744-byte frames after the 8-byte PSMF header. A decoder must handle CABAC (which rules out a Baseline-only one) but no B-frames, interlacing or 8x8 transforms.

Reference for any decoder: `python tools/movie_reference.py <movie.pmsf>` (needs the `p3p_mpeg_dump` target and an FFmpeg the developer installed, on PATH or in `P3P_FFMPEG`; never vendored). It writes to `.tmp/movie-reference/<movie>/`: `video.h264`, `audio.wav` (ATRAC3plus), `aus.csv`, `video.framemd5` (MD5 of each decoded picture, yuv420p), `luma.framecrc` (Y plane checksums), `decoded.wav` (our PCM), `reference.wav` (FFmpeg PCM) and `summary.json`. A decoder behind `MpegDecoder` is correct when its pictures (as yuv420p) give the same `framemd5` and its PCM passes `movie_reference.py` against FFmpeg 7.1.1 (same sample count, maximum difference 2 LSB, SNR at least 90 dB or identical) [UNVERIFIED for other FFmpeg versions].

1. Sound: done (#200). FFmpeg's ATRAC3plus decoder, ported to C++ (#202), as the LGPL module `third_party/atrac3plus`, within 1 LSB of FFmpeg 7.1.1 on both movies (`movie_reference.py` checks `decoded.wav`). Still to measure: its cost on the New 3DS.
2. [UNVERIFIED] Measure H.264 decoding through `mvd:STD` on a New 3DS before choosing the video path. An alternative is converting the user's movie to a 3DS-native format in the Builder.
   MVD measurement ([#198](https://github.com/endercodezz/P3P3DS/issues/198)): `p3p_mvd_probe.3dsx` (target of `platform/3ds`). It reads the opening movie from the ISO P3P3DS already uses (`sdmc:/p3p3ds/*.iso`), so only the `.3dsx` is copied. Run `python tools/movie_reference.py` on the movie first and reconfigure `platform/3ds`: the build then puts the FFmpeg luma checksums into the probe (`P3P_MVD_REFERENCE`), and the probe shows the verdict on the screen: decode time per picture against 33.4 ms and how many pictures have FFmpeg's luma. Without it (CI) the probe measures time only, or reads `sdmc:/p3p3ds/mvd_probe/luma.framecrc`. Details go to `sdmc:/p3p3ds/mvd_probe/`; `python tools/mvd_probe_check.py <that folder> .tmp/movie-reference/P3OPMV_P3P` reads them on the PC (also MVD's status per NAL unit type, PNGs of four pictures). Azahar has no MVD (all `mvd:std` handlers are unimplemented), so only hardware answers this.
3. Pictures, PC: an H.264 Main decoder behind `MpegDecoder`. Any decoder code must be compatible with GPL-3.0-or-later; one more separately licensed module needs a maintainer decision (AGENTS.md section 5). Verify: decoded frame hashes against `video.framemd5`.
4. The game's own `sceAtrac3plus` use for BGM (not yet reached) shares the ATRAC3plus decoder.

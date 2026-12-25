# P3P3DS — Nintendo 3DS Platform Architecture & Runtime Integration Guide

This document details the hardware architecture, OS services, constraints, and integration requirements for porting the **P3P3DS** runtime to the **New Nintendo 3DS / New 2DS XL** family of systems.

---

## 1. Target Hardware Specifications

| Specification | Old 3DS / 2DS (CTR) | New 3DS / New 3DS XL / New 2DS XL (SNAKE) | P3P3DS Target Note |
| :--- | :--- | :--- | :--- |
| **CPU** | Dual-core ARM11 MPCore @ 268 MHz | **Quad-core ARM11 MPCore @ 804 MHz** | **Mandatory.** 3x clock speed + extra user core. Old 3DS is intentionally unsupported. |
| **FPU** | VFPv2 (single precision hardware) | **VFPv2 (single precision hardware)** | VFPU vector ops lower to VFPv2 scalar/vector loops. libctru turns on flush-to-zero and default NaN, which the PSP's scalar FPU does not do; kept on purpose (#258, `CURRENT_STATE.md`). |
| **Total FCRAM** | 128 MB | **256 MB** | Double total system memory. |
| **App Usable RAM** | 64 MB (or ~80 MB extended) | **124 MB to 178 MB** (via New 3DS memory modes) | Ample room for 34 MB guest arena + recompiled binary. |
| **VRAM** | 6 MB embedded VRAM | **6 MB embedded VRAM** | Used for display framebuffers and depth/stencil buffers. |
| **GPU** | DMP PICA200 @ 268 MHz | **DMP PICA200 @ 268 MHz** | Programmable vertex pipeline + 6 Tev combiner stages. |
| **Top Screen** | 400x240 (or 800x240 3D) | **400x240 (or 800x240 3D)** | PSP is 480x272. Top screen scales to 400x227 (aspect ratio preserved). |
| **Bottom Screen** | 320x240 Resistive Touch | **320x240 Resistive Touch** | Ideal for status HUD, minimap, inventory, or touch shortcuts. |
| **Controls** | Circle Pad, D-Pad, ABXY, L/R, Select/Start | **+ C-Stick, ZL, ZR** | Extra inputs map to camera rotation and shortcuts. |

---

## 2. Core Horizon OS Services & `libctru` Integration

### 2.1. System Initialization & Clock Boost
To unlock the full 804 MHz CPU frequency and L2 cache on New 3DS, the runtime must initialize Horizon OS services with speedup enabled:

```c
#include <3ds.h>

void platform_init(void) {
    // 1. Initialize core OS services
    gfxInitDefault();
    romfsInit();
    archiveMountSdmc();
    
    // 2. Enable New 3DS CPU clock boost (804 MHz + L2 cache)
    osSetSpeedupEnable(true);
    
    // 3. (Optional) APT_SetAppCpuTimeLimit(n) unlocks one thread on Core 1
    //    (the system core), NOT Core 2 -- see section 3.
}
```

[VERIFIED] `osSetSpeedupEnable(true)` is called in `platform/3ds/main.cpp`. It does nothing, without an error, if `ptm:sysm` cannot be opened (`3ds/libctru/libctru/source/os.c`); the runtime does not yet check that the 804 MHz clock is really active. [UNVERIFIED] that it is active under the Homebrew Launcher.

### 2.2. Memory Layout & Allocation Strategy
New 3DS provides separate memory allocators in `libctru`:
1. **Application Heap (`malloc` / `new`):**
   - Managed by the system heap.
   - Used for the Recompiled Executable's `.data` / `.bss`, and the 32 MiB PSP Guest RAM arena (`uint8_t guest_ram[32 * 1024 * 1024]`).
2. **Linear Memory (`linearAlloc`):**
   - Physically contiguous memory required for GPU DMA transfers (textures, vertex buffers, and display transfer targets).
   - Used for the PICA200 command buffer, dynamic vertex buffers, and swizzled texture cache.
3. **VRAM (`vramAlloc`):**
   - High-speed 6 MB internal memory.
   - Used for PICA200 color render targets (`C3D_RenderTarget`) and depth buffers.

```text
┌────────────────────────────────────────────────────────┐
│               New 3DS Physical FCRAM (256 MB)          │
├───────────────────────────────┬────────────────────────┤
│ OS / System Reserved (78 MB)  │ Available App (178 MB) │
├───────────────────────────────┴────────────────────────┤
│ Application Memory Breakdown:                          │
│ ├── Statically Recompiled Code (.text): ~35 MB         │
│ ├── Guest RAM Arena (32 MB):             32 MB         │
│ ├── Guest VRAM Mirror (2 MB):             2 MB         │
│ ├── Linear Memory (Textures / Meshes):   30 MB         │
│ ├── Citro3D Command Buffers & Buffers:    8 MB         │
│ └── Free Heap for VFS & CPK Cache:      ~71 MB         │
└────────────────────────────────────────────────────────┘
```

---

## 3. Multithreading & Core Allocation

Core availability, from `3ds/libctru/libctru/include/3ds/thread.h` (`threadCreate` documentation) [VERIFIED]:
- **Core 0 (application core):** always available.
- **Core 1 (system core):** one application thread, only after `APT_SetAppCpuTimeLimit`.
- **Core 2 (New 3DS only):** needs exheader kernel flag `0x2000` or the BASE memory region. `APT_SetAppCpuTimeLimit` does **not** unlock it ([WRONG]: earlier versions of this document and `VERIFICATION.md` said it did).
- **Core 3:** not available to applications.

Current state [VERIFIED, `platform/3ds/main.cpp`]: the game's code, the HLE kernel and the bottom screen run on core 0. When the start-up check finds core 2 (`cores :` line of the report), it runs the GE renderer and the display lists (`gpu_thread`, `ge_async`, #150, #160), the NDSP feeder thread (#162) and the host worker for large file reads, saves and Layla decompression (#163). Without core 2 each falls back to core 0 or runs inline.

### 3.1. Time: virtual clock, pacing and the floor (#15)

The PSP kernel's clock (`ThreadManager::now()`, microseconds) is virtual. Every timed thing the game sees derives from it: `sceKernelGetSystemTime*`, thread delays and timeouts, the vblank count (`now / 16,683 us`, `threadman.hpp` `kVblankPeriodUs`) and the audio mixer, which releases sound only up to `now`.

- [VERIFIED] **Guest code costs nothing.** The clock moves only in HLE calls: waits and delays move it to the next deadline when no thread can run, and file reads add a modelled device time (`IoManager::transfer_us`, #17). So a run is a pure function of its inputs, and the PC runner is bit-for-bit repeatable (CURRENT_STATE, every replay). This is the policy on the PC and stays so: the PC runner sets no floor.
- [VERIFIED] **3DS pacing** (`platform/3ds/main.cpp`, once per presented vblank): when the virtual clock is more than 1 ms ahead of real time, the main thread sleeps the difference, so the game never runs faster than a PSP. When it falls more than 50 ms behind, the reference moves instead of catching up in a burst.
- [VERIFIED] **3DS floor** (#163, `ThreadManager::set_time_floor`, `guest_time_floor` in `main.cpp`): every 64 HLE returns the clock is raised to real time minus the pacing offset and a slack (33 ms; `time_floor.txt` holds another value in ms). While guest code runs long between vblanks, deadlines then still expire as time passes, so the game's audio thread is scheduled and the NDSP stays fed (section 5). It only moves the clock forward, and never ahead of the paced real time.
- [INFERRED] With the floor, a long frame lets more vblanks pass than the game waited for, as on a PSP that falls behind; whether P3P then shortens its animations or only drops frames is not measured.
- Open (#15): a thread that spins on memory without HLE calls still never sees the clock move, because the floor is polled only on HLE returns; on a PSP the timer interrupt would preempt it. No such loop has been seen in P3P so far.

---

## 4. GPU & Graphics Backend: Citro3D / PICA200

### 4.1. Rendering Architecture
The PSP Graphics Engine (GE) processes a command stream containing state changes and draw primitives:
- State commands: `CMD_TEXTURE`, `CMD_TEXFORMAT`, `CMD_BLEND`, `CMD_ALPHATEST`, `CMD_DEPTHFUNC`.
- Draw commands: `CMD_PRIM` (Points, Lines, Triangles, Triangle Strips, Sprites/Rectangles).

In P3P3DS, this maps to Citro3D:
```text
PSP GE Display List
       │
       ▼ [Parser in Core 2 Worker Thread]
┌───────────────────────────────────────────────────────┐
│ Citro3D Command Translation                           │
│ ├── 2D Sprites (Rectangles)                           │
│ │   └── Direct textured quad emission with ortho proj │
│ ├── 3D Geometry (Models/Dungeons)                     │
│ │   └── Citro3D vertex buffer + PICA vertex shader    │
│ └── Blend / Alpha States                              │
│     └── Citro3D Tev Combiner Stages                   │
└───────────────────────────────────────────────────────┘
       │
       ▼
PICA200 Hardware Rendering into 3DS Top Screen Render Target
```

### 4.2. Texture Swizzling (Morton Tiling)
- PSP textures are linear: pixel `(x, y)` is at `y * pitch + x`.
- 3DS PICA200 requires textures in **Morton (Z-order) 8x8 tiled format**.
- A texture upload routine converts linear PSP textures to tiled 3DS format upon texture bind, caching converted textures in a hash table keyed by PSP VRAM address.

### 4.3. Screen Scaling (PSP 480x272 -> 3DS 400x240)
- **Direct Fit:** 480x272 downscaled by factor 0.8333 yields **400x227**, centered on the 400x240 screen with a negligible 6-pixel letterbox top and bottom.
- **Display Transfer:** The PICA200 display transfer engine (`C3D_SyncDisplayTransfer`) performs hardware downscaling and color conversion automatically at zero CPU cost!

---

### 4.4. Implemented: PICA200 GE backend (2026-10-01)
`platform/3ds/gpu_renderer.cpp` (`GpuRenderer`, a `GeRenderer`). Vertex decoding/transform and texel decoding are shared with the software renderer in `core/src/ge/geometry.cpp`; the CPU produces screen-space vertices `(x*w, y*w, z*w, w)` and the vertex shader (`platform/3ds/shaders/ge.v.pica`) only maps pixels to clip space.

Design driven by the GE census of the first game day (2,018,478 draws, PC runner): exactly two render targets, `0x04000000` and `0x04088000`, both 8888; 35,446 textured draws sample a texture that starts exactly at one of them (render-to-texture); no block transfers; all 117,286 sprites are clear-mode draws; 1,498 CPU stores into a colour buffer (the movie).
- One 512x512 RGBA8 VRAM texture + render target per PSP framebuffer address (max 4), one shared D24S8 depth buffer; a texture at a target's address binds the target (render-to-texture).
- Texture cache keyed by parameters + palette, validated by a content hash once per GPU frame; decoded to RGB565/RGBA5551/RGBA4/RGBA8 matching the PSP format; [VERIFIED] `GpuRenderer::bind_texture` replaces changed textures and delays deletion while a frame can still reference them. The 6 MiB eviction target covers active entries. The report's `tex B` line shows active payload, deferred payload and its peak in bytes, then cumulative evictions and entry visits during eviction. These sizes exclude allocator overhead and render targets. Compare counter deltas between snapshots.
- Fragment state from GE registers: texture function (modulate/decal/blend/replace/add, colour doubling) on TEV stage 0, alpha test, blending (doubled-alpha factors and the second fixed colour approximated), depth test/mask, per-channel colour mask (alpha/stencil never written outside clear mode), clear mode, scissor, culling, texture filter/wrap.
- CPU-written framebuffers (`vram_write_observer`) are uploaded from guest memory, both for presentation and before the GE draws on top of them.
- Presentation: the displayed target is scaled to 400x240 by the GPU (linear filter).
- Not done: lights, fog, points/lines (31,086 line strips in the first day, not drawn by the software renderer either), stencil/logic ops, GPU pixels written back to guest EDRAM (CPU readback of a GPU-drawn frame sees stale data).

Orientation [VERIFIED] in Azahar with test bars drawn by the GPU and by CPU tiling: a PICA texture's memory rows run bottom-up (memory row k is sampled at t = (h-1-k)/h); with NDC y growing with PSP y, GPU-drawn PSP row y is read back at t = y/512. CPU uploads therefore store PSP row y in memory row h-1-y. Result: the ATLUS and CRIWARE logo bounding boxes on the 3DS frame dumps are identical to the PC software frames scaled to 400x240 ((93,91)-(306,150) and (150,67)-(249,172)).

Measured in Azahar (New 3DS mode, emulator speed, not hardware): logos/title/main menu at 92 % of real time and 45 presented fps (software renderer: 6 %, 2 fps); wall time split HLE 49 % (GE rendering 6 %, presentation 6 %), AOT + dispatch 45 %. Movies: no H.264 decoder, so while a CPU-written picture is shown and movie frames are decoded the runner presses START, which skips the opening movie (PC: title 0.6 s after START instead of at 133 s). Next blocker: `sceUtilitySavedataInitStart` (LOAD GAME).

## 5. Audio Subsystem: NDSP Integration

Since #162 (contributed by jaidynemma) the game's sound plays through NDSP. The game mixes its own sound (`sceSasCore`, `sceAudio`) as on the PSP; the 3DS only outputs the result, so one NDSP channel is enough.

- `core/include/p3p3ds/realtime_audio_mixer.hpp`: every `sceAudio` channel is mixed into one 44.1 kHz stereo S16 ring at its virtual time. Frames before `ThreadManager::now()` are final and released; a soft limiter instead of clipping, a backlog cap.
- `platform/3ds/ndsp_audio.hpp`: a feeder thread (core 2 when the start-up check finds it, else core 0) copies final 512-frame chunks into linear-RAM wave buffers on NDSP channel 0, with a short fade on an underrun and when sound resumes. It needs the console's or the emulator's `sdmc:/3ds/dspfirm.cdc`.
- The output lags the game clock by 80 ms (`audio_lag_ms.txt` overrides it), and `AudioState::output` lets a late buffer continue its stream up to 80 ms, so long frames leave no silence gaps. `[INFERRED]` from the contributor's hardware gaps of up to about 73 ms; not measured by the maintainer yet.
- On the 3DS the virtual clock also has a lower bound, real time minus the pacing offset and 33 ms (`ThreadManager::set_time_floor`, polled every 64 HLE returns; section 3.1), so the game's audio thread keeps running through long stretches of guest code. The PC runner does not set it and stays purely virtual.
- `audio = 0` in `config.ini` (or an empty `no_audio.txt`) turns it off; the Debug report shows `audio  :` with buffers, underruns and drops.
- [VERIFIED] `test_hle_audio`: virtual-clock release, soft limiting, late frames, ring wrap-around and the 80 ms catch-up.
- [VERIFIED] By the maintainer on a New 2DS XL (0.4.0, `docs/CURRENT_STATE.md` #175): sound without crackle or desync (#14 closed).
- The opening movie's ATRAC3plus sound is decoded by `third_party/atrac3plus` (#200, #202) on the PC runner; its picture is still black (H.264, #19). The 3DS always skips the movie (#218, section 10). [UNVERIFIED] Decode time and sound of the movie on the console.

---

## 6. Storage & SDMC Virtual File System

- Access to Nintendo 3DS SD card is handled by `libctru` via `archiveMountSdmc()`.
- Standard SD card directory structure for P3P3DS:
  ```text
  sdmc:/p3p3ds/
  ├── config.ini
  ├── data/
  │   └── data.cpk         # Base game archive extracted from legal UMD
  ├── mods/
  │   ├── bind/            # Loose file overrides
  │   ├── mod.cpk          # Primary mod archive (e.g. Russian translation)
  │   └── mod1.cpk         # Optional secondary mod archive
  └── saves/               # PSP format save games
  ```
- File reads from SDMC are buffered in 64 KiB chunks to maintain 10–15 MB/s transfer speeds on Class 10 SD cards.

---

## 7. Controls & Button Mapping

`HidSource` in `platform/3ds/main.cpp` turns the 3DS buttons into the PSP pad the game samples with `sceCtrl`.

| 3DS | PSP | Setting |
| :--- | :--- | :--- |
| A / B | Cross (confirm) / Circle (back) | `nintendo_buttons` (on). Off: by position, B = Cross, A = Circle |
| Y / X | Square / Triangle | |
| D-Pad, L / R, START, SELECT | the same | |
| Circle Pad | analog stick | |
| Circle Pad outside Tartarus | also the D-pad direction of its main axis (on at 50 % tilt, off below 30 %) | `stick_assist` (on) |
| C-stick left / right in Tartarus | L / R (camera) | `stick_assist` (on) |
| START + SELECT | quit P3P3DS | |

With `stick_assist` the Tartarus walk also gets a lighter dead zone: at start the game's movement thresholds at `0x08BAC5BC`/`0x08BAC5C0` (±48) and the run threshold at `0x08BAC5D4` (125) become ±12 and 100, only if all three still hold the original values (`p3p_field_walk.hpp` `tune_field_pad`), and a gentle tilt keeps its heading. The bottom-screen save list follows `nintendo_buttons` (confirm and back). Contributed in #163.

---

## 8. Binary Size & Compiler Considerations

### 8.1. Preventing Linker & Compiler Out-of-Memory
A full PSP executable like Persona 3 Portable contains ~12,000 to 18,000 functions. Emitting all functions into a single giant C++ file causes GCC to crash with an Out-of-Memory (OOM) error.
- **Solution:** As established in `PSPRecomp` and `Yakumo`, generated code is partitioned into discrete translation units (e.g., `unit_00.cpp`, `unit_01.cpp`, each covering 256 KiB of code).
- **Optimization Flags for devkitARM GCC:**
  `-O2 -mcpu=mpcore -mfloat-abi=hard -mfpu=vfpv2 -fno-exceptions -fno-rtti`
  `-ffunction-sections -fdata-sections -Wl,--gc-sections` (strips unused symbols).
- Link-Time Optimization (`-flto`) should be disabled initially to avoid compiler timeouts on large translation units.

### 8.2. Measured: transfer-record diagnostics (PC host proxy, 2026-10-01)
`-DP3P_AOT_TRANSFER_RECORDS=OFF` makes `psp_recomp --no-transfer-records` omit the `rt.record_transfer` call emitted at every branch/jump (860 in `generated_unit_0000.cpp` alone). Measured on the PC host (x86-64 GCC 16.1 `-O2`, i5-12400F, `-j10`, clean builds of the same tree), **not** on devkitARM:

| | with records (default) | without |
|---|---|---|
| generated C++ (237 units) | 127.9 MB | 115.8 MB |
| `p3p_aot` objects | 106.4 MB | 96.5 MB |
| `p3p_pc_bootstrap.exe` text | 81.54 MB | 73.68 MB (−9.6%) |
| clean build wall time | 642 s | 583 s (−9%) |
| 20M dispatches to the title screen (2 runs each) | 43.6 / 44.2 s | 36.2 / 36.4 s (−17%) |

Behaviour is unchanged: identical 3,863 frame hashes, byte-identical WAV, same stop PC. Without records the frontier tooling has no transfer trace (thread-entry provenance, blocker classification), so the default stays ON for PC development. [VERIFIED] on PC; the ARM11 effect is [UNVERIFIED].

### 8.4. Measured: where PC time goes (2026-10-01)
`p3p_pc_bootstrap --profile`, 20M dispatches (boot, logos, movie, title, main menu; 146 s virtual), i5-12400F, GCC 16.1 `-O2`: wall 46.4 s; HLE calls 32.7 s (70.4 %, 6,125,098 calls — includes GE list execution and software rasterization started from `sceGeListEnQueue`, and the post-call scheduler hook); software rendering 17.4 s (37.6 %, 15,411 draws/transfers, nested in the HLE figure); interpreter 0.000 s (13 entries, 12-16 distinct PCs over whole first-day runs, a few thousand instructions); AOT code plus dispatch ≈ 30 %. For the 3DS this points at GE work (PICA200 instead of software rasterization) and HLE/scheduler overhead before AOT code size. [VERIFIED] on PC only; not measured on ARM11.

### 8.3. First New 3DS build: boots in Azahar (2026-10-01)
`platform/3ds/` builds `p3p3ds.3dsx` with devkitARM (GCC 16.1, libctru) through devkitPro's CMake toolchain, which must run from devkitPro's msys2 shell (README, "Build for New 3DS"). The game runs on the top screen (PSP framebuffer scaled 480x272 -> 400x240, nearest, by the CPU) and the bottom screen shows authorship and live debug data (status, fps, speed, guest/wall time, vblank, input, memory, stop reason), also written to `sdmc:/p3p3ds/report.txt`. The ISO is read from `sdmc:/p3p3ds/*.iso`; the decrypted EBOOT the code was generated from is embedded in romfs, so the `.3dsx` contains game code and is for personal testing only. Software rendering, no audio.

Measured in Azahar 2126.1.2 (New 3DS mode) — an emulator, so the speed says nothing about hardware:
- [VERIFIED] A `.3dsx` gets an APPLICATION region of 98,304 KiB there; with a 4 MiB linear heap the normal heap is 79,456 KiB.
- [VERIFIED] Three allocation failures, fixed in this order: libctru's default heap split caps the normal heap at 24 MiB (`3ds/libctru/libctru/source/system/allocateHeaps.c`, `HEAP_SPLIT_SIZE_CAP`), too small for the 32 MiB guest RAM -> `__ctru_linear_heap_size` = 4 MiB; with 77.4 MB of code the 47 MiB heap could not hold the function registry -> code size cut (section 8.5); a function registered far from the EBOOT during the run grew both direct dispatch tables by 24,117,248 bytes (`Runtime::register_function`, found with a caller-recording `operator new` + `addr2line`) -> `PSPRECOMP_DIRECT_WINDOW_MAX` = 4 MiB (entries outside stay in the hash map).
- [VERIFIED] After that the game runs: 314 vblanks (5.2 s guest) in 111.9 s wall, about 5 % of real time, no stop. What the top screen showed was not checked.
- [VERIFIED] Where the time goes (report `time` lines; HLE includes GE rendering and presentation, which runs inside the vblank-wait HLE call), logos, ~145 s wall each: first `present` (CPU scale/convert through checked guest-memory reads) 20 %, software rendering 74 %, everything else including the game's own AOT code ~6 %. Presenting once per vblank instead of once per vblank wait (5,808 calls for 1,854 vblanks before) and reading the framebuffer straight from guest VRAM: `present` 2 %, rendering 91 %, speed 5 % -> 6 %. The next speedup has to come from rendering on the PICA200 (citro3d) instead of the CPU. The top screen of the last build was not looked at after the `present` change.
- [UNVERIFIED] Hardware: the memory a `.3dsx` gets under the Homebrew Launcher, and speed on a New 2DS XL. Azahar reported 126,976 KiB in use against the 98,304 KiB region, so it may not enforce the limit the console does. A `.cia` can request a larger memory mode in its exheader; no `makerom` is installed yet.

### 8.5. Measured: ARM code size levers (2026-10-01)
Largest generated unit (`generated_unit_0049.cpp`), devkitARM GCC 16.1, `-march=armv6k -mtune=mpcore`, ARM `.text` bytes (compile times measured with six compiles in parallel, so only roughly comparable):

| Flags / runtime variant | `.text` | compile |
|---|---|---|
| `-O2` (first build) | 693,253 | 58 s alone |
| `-O1` | 786,191 | 12 s alone |
| `-Os` | 636,086 | 26 s |
| `-Os` + `PSPRECOMP_AOT_PRODUCTION_FASTPATHS` | 552,391 | 24 s |
| + `PSPRECOMP_NO_FRONTIER_DIAGNOSTICS` (drops `if (rt.frontier_diagnostics) rt.diagnostic_pc = ...` before every memory access) | 530,381 | 24 s |
| + `PSPRECOMP_CHAIN_NOINLINE` (`invoke_chained_direct` out of line instead of force-inlined at each cross-unit call) | **309,801** | 12 s |
| same at `-O2` | 363,698 | 19 s |

The 3DS build uses the last `-Os` row. Whole program: ELF `.text` 77,420,288 -> 44,413,060 bytes, `.3dsx` 83.4 -> 50.4 MB, clean build including code generation 2,542 s -> 527 s (`-j10`, i5-12400F). The x86 host build is unchanged (none of these macros is defined there). [VERIFIED] sizes; the run-time cost of the out-of-line chain on ARM11 is [UNVERIFIED] (one extra call per cross-unit transfer).

Whole-program compile of the 237 units (devkitARM GCC 16.1, `-j10`, i5-12400F, objects only): `-Os` 327 s / 47.19 MB; `-Os -fno-gcse -fno-schedule-insns -fno-schedule-insns2` **239 s (-27 %)** / 47.57 MB (+0.8 %); the same with 8 KiB units (474 files) 288 s / 49.29 MB, so the 16 KiB layout stays. Peak compiler working set on the largest unit: 383 MiB. The faster flags are now the default for `P3P_AOT_OPT` and the P3P3DS Builder. [VERIFIED] sizes and times; run-time speed of the code built without GCSE/scheduling is [UNVERIFIED] on hardware.

Hot units with `-O2` (#16, 2026-12-09): the 40 units in `P3P_AOT_HOT_UNITS` (`profiles/p3p/config/aot_layout.cmake`) are built with `P3P_AOT_HOT_OPT` (`-O2`), the rest as above. `.3dsx` 35,437,744 -> 35,830,608 bytes; clean build with `-j6` 383 -> 414 s. PC production runner: first battle -21 %, a window not used to choose the units -20 % [VERIFIED]. Peak compiler working set in a Builder run: 521 MiB (`-O2`), 505 MiB (`-Os`) [VERIFIED]. Speed on hardware is [UNVERIFIED]. To choose the units again after a change of unit span or load base, rank them with `--sample` and `tools/profile_symbols.py` (`p3p-run-triage` skill, section 5a).

### 8.6. P3P3DS Builder (2026-10-02)
`platform/pc/builder/`: a Windows wizard (`P3P3DS-Builder.exe`, Win32, statically linked, system DLLs only) that turns the user's ULUS-10512 ISO into `p3p3ds.3dsx` without CMake, msys2 or Python: EBOOT decryption in C++ (`psp_eboot.cpp`, tested against the reference SHA-256 by `tests/test_psp_eboot.cpp`), the bundled `psp_recomp.exe`, the user's devkitARM for the 237 units (largest first, jobs = min(cores, (free RAM - 1.65 GiB) / 450 MiB), below-normal priority, a Windows job object so compilers die with the builder), and a link against prebuilt runtime objects (`main.o`, `gpu_renderer.o`, the shader, `libp3p3ds_core.a`, `libpsprecomp_runtime.a`, debug info stripped). Generated code and objects are cached in `work/`, so an interrupted build resumes. `platform/pc/builder/make_release.py` assembles the 9.6 MB package (2.3 MB zip). Measured clean builds from the package: 263 s with 12 jobs, 295 s with 7; the resulting `.3dsx` reaches the title screen in Azahar. The same pipeline also builds as a Linux console program (`posix_spawn` instead of `CreateProcessW`, `MemAvailable` from `/proc/meminfo` for the job count, no job object: children share the builder's process group); a full Linux build with the real devkitPro is `[UNVERIFIED]`.

## 9. Feasibility: higher resolution / better graphics as a 3DS mod (2026-10-01)

Measured inputs:
- **Screens** (`3ds/libctru/libctru/include/3ds/services/gspgpu.h`, `gfx.h`): top 400x240 (240x400 framebuffer), "wide" 800x240 with non-square pixels, mutually exclusive with stereo 3D and not on Old 2DS; bottom 320x240. The PSP's 480x272 is *larger* than the top screen: the base port must already scale down (x0.833 / x0.882, or 800x240 wide with vertical x0.882). `[VERIFIED]`
- **Memory**: VRAM 6 MiB (`os.h` `OS_VRAM_SIZE`), New 3DS QTM 4 MiB (`OS_QTMRAM_SIZE`). Application heap sizes per memory mode are not defined in libctru headers: `[UNVERIFIED]`.
- **Textures** (`gpu/enums.h`, citro3d `texture.c:35`): no paletted formats, sizes 8..1024. P3P's textured draws are CLUT4/CLUT8 (794,259 of 829,705 on the first day), so every 3DS renderer converts palettes at upload regardless of mods. `[VERIFIED]`
- **What P3P draws** (GE census, `ge_feature_summary`, first-day script, 858 s virtual): 2,018,478 draws; 2,005,794 (99.4 %) in through mode (pre-positioned 2D: pre-rendered backgrounds, portraits, sprites, UI); 12,684 transformed 3D draws, all lit; no skinning, morphing, fog, stencil or texgen; 794,766 textured draws request linear filtering, 695,668 mipmap filtering; 34,709 line draws. `[VERIFIED]` for this stretch; Tartarus/battles not yet measured.
- **Cost on PC**: software rendering is 73 % of wall time in that run (408.8 s of 559.8 s, `--profile`). On 3DS the PICA200 does rasterization; translation, palette conversion and upload remain CPU work. `[VERIFIED]` PC only.

Assessment:
1. **"Higher internal resolution" adds little.** Almost everything is 2D art authored at 480x272; rendering it at a higher resolution does not add detail, and the output screen is smaller than the PSP's. The only gain is sharper scaling/edges of the few 3D draws and text, possible as supersampling (render 2x, filter down) at the cost of VRAM (a 960x544 RGBA8 + D24S8 target is about 4 MiB of the 6 MiB) and fill rate. Low value, moderate cost. `[INFERRED]`
2. **Texture replacement is the real "better graphics" mod.** Replace textures by content hash with higher-resolution art (backgrounds, portraits, UI, fonts), loaded from the mod directory like other mod assets. Limits: 1024x1024 per texture, 6 MiB VRAM / FCRAM budget, ETC1/ETC1A4 compression for large art, non-paletted storage. Needs: a texture cache with hashing in the 3DS GE backend (needed anyway for palette conversion), a replacement lookup, and art at 2x scale of 400x240-relevant content. Engineering effort moderate; art effort large. `[INFERRED]`
3. **Better use of the 3DS screens** (layout mods: 800x240 wide UI, moving UI elements to the bottom screen) is possible only where the game's 2D layers can be separated per draw; the through-mode census makes per-draw routing technically feasible but each screen needs mapping work. `[UNVERIFIED]`
4. **Prerequisite for all of it:** the citro3d backend of the GE renderer interface (`core/include/p3p3ds/ge/renderer.hpp`) and devkitARM to measure real cost on hardware.

## 10. Settings and debug switches on the SD card

Since #156 the options are keys of `sdmc:/p3p3ds/config.ini` (`key = value`, `#` comments; `1/0`, `on/off`, `true/false`), set from the bottom screen's Settings tab or by hand. A key missing from the file falls back to the empty switch file used before (in brackets; present = on, or off for the `no_` files), so older setups and the Azahar autotest keep working. `play_movies`, `report_live`, `nintendo_buttons`, `fast_battle` and `fast_walk` apply at once; the others are read at start ("after restart" in the menu). More than 10 rows make the Settings tab two pages: tap the bar at the bottom for the next one.

- The opening movie is always skipped (#218); `play_movies` and `play_movies.txt` are ignored until the movie is verified and fast enough on the console.
- `report_live` (`report_live.txt`): rewrite `report.txt` every 5 s, for runs that crash before quitting.
- `audio` (default on; `no_audio.txt` turns it off): sound through NDSP (section 5).
- `nintendo_buttons` (default on; `no_nintendo_buttons.txt`): A confirms, B goes back; off: by position (section 7).
- `stick_assist` (default on; `no_stick_assist.txt`): Circle Pad as D-pad in menus, C-stick camera, lighter Tartarus dead zone (section 7).
- `fast_battle` (`fast_battle.txt`): faster than the PSP. During Attack, Skill, Summon, Pursuit and All-Out Attack animations the elapsed time handed to the keyframe evaluator is doubled (`p3p_attack_motion.hpp`) and 20 updates wait 9 vblanks instead of 40; the rest of the battle waits 9 vblanks per 5 updates instead of 10 (`p3p_battle_state.hpp`).
- `fast_walk` (`fast_walk.txt`): the Tartarus stride follows real frame time, 1.15x the 30 fps stride per real second, clamped to 0.65-1.75x per update (`p3p_field_walk.hpp`), so slow frames do not slow the walk.
- Developer: `native_code` (default on; `no_native.txt` turns it off): the runtime native overrides of hot game routines (`native_overrides.hpp`); `native_check` (`native_check.txt`): run the AOT code as well on every call and compare.
- `ge_async` (default on since #160; `no_ge_async.txt` turns it off): GE display lists run on core 2 as well (#150). Needs `gpu_thread`.
- `gpu_thread` (default on; `no_gpu_thread.txt` turns it off): the GE renderer on core 2 when the start-up check finds it (`cores :` line).
- `vertex_cache` (default on; `no_vertex_cache.txt`): model vertex cache, for speed comparisons (Debug line `vtx: fill ... cache hit ...%`).
- `cpu_vertices` (`cpu_vertices.txt`): every draw through the CPU transform.
- `profile_seconds` (`profile_seconds.txt`): the time split of every second to `sdmc:/p3p3ds/profile_seconds.csv`.
- `gpu_trace` (`gpu_trace.txt`): write the first 1,200 presented frames and their screen-space draws (target, texture, blend, vertices) to `sdmc:/p3p3ds/gpu_trace.log`.
- `dump_every` (`dump_every.txt` with a number N; not in the menu): save the top screen every N vblanks to `sdmc:/p3p3ds/frames/` (compare with the PC runner's `--frames-dir`).

The bottom screen is drawn by the CPU (`core/include/p3p3ds/ui/`), not citro3d, so it never waits for or disturbs the GE worker on core 2. Text uses the console's system font from shared memory (libctru `fontGetSystemFont`; A4 glyph sheets decoded and scaled in software), with libctru's 8x8 console font for the Debug report and as fallback. Labels are English for now; each has a key (`BottomUi::tr`), so a translation file can be added later without touching the drawing code. It is drawn only when its picture changes: a touch, a setting, a save list, or the Debug report every 5 s while that tab shows.

### Playing and recording an autotest route (#268)

`tools/live_play.py` plays the 3DS build in a portable Azahar (a `user` folder beside `azahar.exe`; `--azahar` or `P3P3DS_AZAHAR`) one step at a time. The game is paused between steps:

```text
python tools/live_play.py start --app build/3ds/p3p3ds.3dsx --ms0 <folder with saves> --savedata 1
python tools/live_play.py press - --wait 1200
python tools/live_play.py press CROSS --wait 60
python tools/live_play.py press CROSS --wait 60 --idle 120
python tools/live_play.py stop --save route.txt
```

Each step prints the vblank, the battle flag and the marks, and writes the paused screen to `.tmp/live/frame.png`. `--idle N` first waits until loading has been quiet for N vblanks: use it after every load, because a load that ends during a pause costs no guest time. The saved route is an `autotest/input.txt`. The emulator's own `autotest` folder is set aside and put back by `stop`.

The same tool is an MCP server (`start`, `press`, `play`, `state`, `stop`). It is off by default; `claude --mcp-config tools/live_play.mcp.json` turns it on for one session.

Protocol, in `autotest/live/`: the app writes `frame.bmp` and `state.txt` (last line `end`) and waits for `cmd_<n>.txt`, n = 1, 2, ..., which holds `@idle` segments or `@stop`.

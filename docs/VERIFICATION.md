# P3P3DS — Technical Claim Verification Registry

This registry tracks the verification status of all technical claims, hardware parameters, memory addresses, and architectural assumptions in the P3P3DS project, adhering to the `MEASURE FIRST` engineering principle.

[VERIFIED] #205, synthetic cache pressure (`tests/test_ge_geometry.cpp::texture_cache_checks`, trial 0). For 256 one-byte entries last used in one frame, evicting 128 used 383 entry visits in the host run. The previous loop in `e3c183a:platform/3ds/gpu_renderer.cpp::evict_textures` visited 256 + ... + 129 = 24,640 entries. [INFERRED] Distinct last-use frames can still require a full search per victim. This measures lookup work only.

Current execution and coverage measurements: [CURRENT_STATE.md](CURRENT_STATE.md). Earlier milestone/decoder rows below record historical observations and must not be read as the latest frontier or current lowering coverage.

---

## Native mod binding (#231, 2026-12-13)

- [VERIFIED] `docs/P3P_RESEARCH.md` section 5 records the original ELF call sites. `--extra-entry` seeds the directory function without changing the guest image. PC and 3DS generated registries have an empty `apply_generated_patches` body. The profile restores the original CPK entry after interception.
- [VERIFIED] Reserving four work areas from the game's own partition caused a fault at 0x08A9B8B4. The original fixed slots in 5ddecc1 occupied up to 3.75 MiB plus 576 bytes of existing guest RAM, overlapping the future volatile partition. No heap leak was observed. The profile now uses [0x08000000, 0x08400000) in GuestMemory, below volatile RAM, the image and user SysMem. This assumes HLE without a resident guest kernel. Revisit if that changes.
- [VERIFIED] `mod_cpk.hpp::work_bytes` checks the first sector and TOC in the prospective guest buffer. It bounds UTF schema, strings, rows, file ranges and sizes before the game sees them. No member data is decoded. A 320-byte TOC now uses 4416 work bytes. A 26,001-entry TOC (1,118,167 bytes) used 1,122,304 work bytes and delivered init.bin in a 5M-dispatch PC trial. [INFERRED] The 4096-byte margin covers the observed overhead for both original volumes. Additional CPK formats need separate testing.
- [VERIFIED] `p3p_mod_validation` exercises malformed tables, the 4 GiB rejection, capacity, cold restart, status errors and 20,000 pending polls. The timeout returns the saved context to the original binder and skips remaining layers. It does not cancel a guest operation already submitted. `p3p_iofilemgr` checks an empty bind directory. On Windows, 10,000 warm calls to discover with a fixed empty HostFileSystem averaged 3.17 µs before and 3.46 µs after. No work buffer or interception was installed. This measures one startup step only.
- [VERIFIED] A local Russian translation lacking TocSize was skipped directly. Using `p3p-cpk bind` produced 1369 files and 183 containers, leaving 70 unresolved resources. A 2M-dispatch PC trace read translated init.bin and init_free.bin from bind/. [UNVERIFIED] Rendering and full playthrough.
- [VERIFIED] `tests/test_mod_support.py` checks the read paths and byte counts with the user's original file. A CPK missing TocSize faulted in CRI at 0x08B47B60 before status polling. The profile now rejects that header and the test verifies base fallback. This check does not validate arbitrary archive contents.
- [VERIFIED] Builder stamps include the directory seed. Changing from the old SDK forces regeneration. `tests/test_license_notices.py` checks that the old inputs and packaging steps are absent.

## Relicensing to GPL-3.0-or-later (#231, 2026-12-13)

- [VERIFIED] `LICENSE` is the GNU GPL v3 text unchanged: sha256 `3972dc97…36986`, 674 lines, the hash of gnu.org's `gpl-3.0.txt` (CTest `p3p_license_notices`).
- [VERIFIED] MIT covered P3P3DS from 55c4f31 (2026-10-01, `git log -- LICENSE`) to 90b3235 (master, 2026-12-13), the last MIT revision; releases v0.1.0 to v0.4.1 (`gh release list`) keep it. Authors besides enderlit/endercodezz (`git log`, `gh pr list`): Dmitri Shimanski (PR 1), jaidynemma (PR 162, 163), CosmoKnot-Billy (PR 204), all after 55c4f31, so under MIT; credited with the notice in `LICENSES/MIT.txt`.
- [INFERRED] MIT allows sublicensing and LGPL-2.1-or-later can be used under GPL-3.0 (FSF licence list), so the combined project can be distributed under GPL-3.0-or-later with `recomp/PSPRecomp` (MIT upstream, GPL-3.0-or-later for new P3P3DS changes) and `third_party/atrac3plus` (LGPL) keeping their own licences. Not legal advice.
- [VERIFIED] `p3p/p3p-patches` (zarroboogs/p3p-patches) has no licence upstream (`gh api repos/zarroboogs/p3p-patches`: `license: null`). Its "Mod Support" code (`profiles/p3p/config/cwcheat_patches.txt`) reaches `sdk/patches.txt` in every release and each built `p3p3ds.3dsx`; it includes a hand-written MIPS hook routine (`_L 0x20006DF0…`). Historical finding at c237551. Resolved by the independent profile above.

## Local memory view in direct functions (#211, 2026-12-20)

[VERIFIED] ULUS-10512, base `fcb3153`. `recomp/PSPRecomp/tools/codegen_main.cpp::use_local_memory_view` gives each direct function with a guest memory access its own copy of `GuestMemory::AotFastView`. It changes 5,301 of 5,975 direct functions. Undoing the substitution in the new output restores all generated files byte for byte. Output with transfer records on is unchanged.

[VERIFIED] Isolated ARM comparison: the same 2,604 strict leaves in one file per variant, devkitARM with the 3DS CMake defines and CPU flags, plus the unit flags of `aot_layout.cmake` (default for `-Os`, hot for `-O2`). Memory instructions are all `ldr*`, `str*`, `ldm*`, `stm*`, `push` and `pop` forms in `objdump -d`. Frames are GCC `.su` values in bytes.

| Variant | Text `-Os` | Memory instr. | Mean / max frame | Text `-O2` | Memory instr. | Mean / max frame |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Before | 721,976 | 86,945 | 10.5 / 32 | 824,700 | 95,135 | 11.8 / 48 |
| Local view | 640,280 | 59,592 | 15.3 / 48 | 758,660 | 69,364 | 17.0 / 56 |
| View and GPR locals | 849,128 | 81,055 | 29.8 / 232 | 951,584 | 95,586 | 31.5 / 232 |
| View, GPR and FPR locals | 858,352 | 81,627 | 31.0 / 232 | 960,180 | 96,060 | 32.8 / 232 |

- [VERIFIED] GPR and FPR locals were a prototype, not kept. They need a handler that stores the registers when an access throws, because the error report in `Runtime::run` prints them. Without that handler the text is still larger than with the view alone (668,336 and 668,976 bytes at `-Os`).
- [VERIFIED] Temporary direct-call differential: 5,141 changed functions (160 that reach an import are left out), 24 seeds each, 120,326 cases with RAM, VRAM, mirror, end-of-RAM, unaligned and wild pointers; 53,195 of them end in a memory error. The units before and after the change give the same log and the same digest of registers, stack and error text. Against `Interpreter::step` both show the same 31 mismatches in four functions (0x08ADC5CC, 0x08ADC6C0, 0x08ADD020, 0x08B575B8). [INFERRED] From the printed cases: signs of NaN results on x86. Not investigated here.
- [VERIFIED] Share of the first battle on the PC (five sampled runs, 4,528 samples): direct functions 18.7 %, unit code 45.6 %.
- [VERIFIED] GCC Release build with the game: CTest passed 57, skipping `p3p_builder_update_notice`; `--verify-bootstrap` printed `Stable bootstrap: PASS`. Two 20M-dispatch runs match each other and master (stop 0x08B7FD44, events SHA-256 `0c5ecefef9e5c46c...`, WAV `ac9ddd172ca7a9f3...`). Direct functions are off in this build; the production runs below execute them.
- [VERIFIED] PC production build (`-O2 -g1`), first-battle route of #209. Before and after match at both endpoints: PC 0x08B7FE34, WAV SHA-256 `d7865f65242e0689...` at vblank 22,165 and `2f4217ce74469271...` at 32,165.
- [VERIFIED] No measurable speedup on the PC. Twelve alternating pairs, vblanks 22,165 to 32,165, with the sampler on in both: mean 1.732 s before and 1.740 s after, median 1.726 s and 1.734 s. Paired change: mean +0.55 %, median +0.49 %, range -4.91 % to +8.16 %; faster in 5 of 12 pairs.
- [VERIFIED] Whole New 3DS program: ELF text 32,538,920 bytes before and 32,288,592 after (-0.8 %), `.3dsx` 38,521,868 and 38,272,476 bytes.
- [UNVERIFIED] The stack high water in Azahar.

First battle in Azahar (New 3DS mode, 2026-12-20), serial runs in the order before, after, after, before. Same source and settings, only the generated code differs. The route was recorded with the live mode of #268; the report's `btl@` and `btlend@` marks give the battle, and every full second of `profile_seconds.csv` inside it is counted:

| Run | Battle (vblanks) | Counted | Speed | Game fps | `aot_pct` time, ms per vblank | Draws in the run |
|---|---|---:|---:|---:|---:|---:|
| Before 1 | 12576-16665 | 4028 | 99.8 % | 29.79 | 13.870 | 807,201 |
| After 1 | 12581-16671 | 4029 | 99.8 % | 29.75 | 13.788 | 807,809 |
| After 2 | 12581-16671 | 4028 | 99.8 % | 29.76 | 13.785 | 807,809 |
| Before 2 | 12581-16673 | 4029 | 100.0 % | 29.77 | 13.841 | 806,196 |

- [VERIFIED] Mean 13.856 ms before and 13.787 ms after (-0.5 %); two runs per build differ by at most 0.03 ms. The time may include waits for the GE worker. Draw counts differ by 0.2 %, so the runs are close but not identical.
- [WRONG] Four earlier runs with the route made before #218 were first read as this battle. They never reached it (no `btl@` mark; the party stayed in the dorm lounge).

## Integer leaf registers (#210)

[VERIFIED] ULUS-10512, base `91333ed`. Run `psp_recomp profiles/p3p/game/eboot.elf --auto <out> 0x08804000 16384 build/generated/patches.txt --native-leaves profiles/p3p/config/native_leaves.txt --no-transfer-records` twice in distinct directories, adding `--local-integer-leaves` on the second run. The experiment changed 484 direct leaf bodies in 80 units. Normal production and transfer-recording output each matched the pre-change generator across 237 units, registry and header. The flag has no effect with transfer records on.

- [VERIFIED] `recomp/PSPRecomp/tools/codegen_main.cpp::LeafRegisters` checks strict leaves up to 64 labels, including separately decoded slots. Only forward conditional branches, integer register operations and returns qualify. A written register keeps its entry value if a conditional write is skipped. `test_automatic_cfg_and_codegen` covers MOVZ, branch-before-slot order, a likely branch, return-slot flush, the default path, a loop and memory accesses in slots.
- [VERIFIED] Temporary direct-call differential, all 484 changed symbols × 64 inputs = 30,976 cases. Load and relocate the same patched ELF in two runtimes. Use `mt19937(210)`, zero, all ones, sign-bit, low-range and full-range GPR inputs, randomized HI/LO, FPR bits, FCR31, VFPU lanes and controls. Check that the leaf returns true and leaves PC at entry, then apply the caller's return to the sentinel in RA. Compare every context field against `Interpreter::step` through the return, including 645 conditional transfers (256 nonsequential, 389 sequential). Compare all RAM and VRAM after each leaf's batch. No mismatches. The normal diagnostic differential exercises the dispatch path separately.

[VERIFIED] Isolated ARM comparison. Compile the same 484 generated definitions together per variant with devkitARM, the 3DS CMake AOT defines and CPU flags, `-fstack-usage` and the indicated optimization. Count static `ldr*`/`str*` instructions addressed through r1 (context argument on entry) in `arm-none-eabi-objdump -drC`. This proxy excludes multiple-register transfers and other base registers. Text is from `arm-none-eabi-size`, stack is the largest individual GCC frame.

| Flags | r1 loads/stores | Text bytes | Max frame bytes |
| --- | ---: | ---: | ---: |
| -Os | 571 → 568 | 12,972 → 12,996 | 4 → 12 |
| -O2 | 583 → 572 | 13,076 → 13,024 | 4 → 4 |

[VERIFIED] PC production, same first-battle procedure as #209. Two runs per build at each endpoint matched the census WAV hashes, stop PC and outer counts. Eight additional alternating pairs without heartbeat or WAV capture, vblanks 22,165 to 32,165. Mean 2.084 → 2.052 s, six pairs faster, median paired change −0.94%, range −10.33% to +3.42%.

| Window time (ms) | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Baseline | 2117.858 | 2081.401 | 2066.821 | 2016.954 | 2013.578 | 2236.980 | 2116.639 | 2021.752 |
| Local GPRs | 2099.971 | 2020.844 | 2029.182 | 2085.935 | 1992.840 | 2005.842 | 2100.750 | 2079.841 |

Keep this opt-in. [UNVERIFIED] Whether the small PC difference is attributable to register traffic. The size and stack regression at `-Os` needs investigation before rollout.

## Sequential chaining experiment (#209, 2026-12-13)

**Decision: keep the dispatcher for sequential exits.** [VERIFIED] Eight paired PC runs on the first-battle route below, alternating baseline-first and prototype-first. Both stopped at vblank 32,165 at `0x08B7FE34`. The prototype won three pairs. Mean window time was 2.031 s baseline and 2.071 s chained, median 1.995 s and 2.049 s. Paired relative changes ranged from −8.66% to +13.21%. These runs establish no repeatable speedup. [UNVERIFIED] Peak stack usage. The prototype was discarded.

| Window time (ms) | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Baseline | 1926.894 | 2209.875 | 2003.777 | 1971.393 | 1974.607 | 2152.260 | 2019.652 | 1985.821 |
| Chained | 2056.366 | 2018.460 | 1998.543 | 2004.419 | 2120.623 | 2081.792 | 2040.686 | 2248.241 |

- [VERIFIED] Temporary prototype at `6c6d27b`. In `emit_function_source` at the sequential exit below, require a nonzero span, an aligned next unit base, an exact nonzero entry ID and a non-import target. Only with transfer recording off and both production macros (`PSPRECOMP_AOT_PRODUCTION_FASTPATHS`, `PSPRECOMP_NO_FRONTIER_DIAGNOSTICS`) emit a call via `direct_unit_chain_expression` followed by a return. Keep the old PC assignment and return when chain observers or the starvation interval are active. This reuses the override, depth and invalidation checks in `Runtime::invoke_chained_direct`.
- [VERIFIED] Compared both generators on ULUS-10512 with the same patches and native leaves. Only the 135 new guarded blocks differed in production. All 239 diagnostic sources matched. The PC comparison compiled both versions of the 135 units with the flags below and linked the same unchanged units and runner. Timing used a steady clock in the vblank callback at 22,165 and 32,165. Wall times exclude boot and shutdown. No sampler, heartbeat, WAV capture or rasterization during timing.
- [VERIFIED] Isolated production test at `0x08A93FFC` in unit 0163 with synthetic RAM. The load populated `a0`, entry 1 in 0164 ran the indirect call and delay slot (`ra=0x08A94014`, `a2=42`). With a host override at the target, starvation interval 1 or `PSPRECOMP_NO_CHAIN=1`, execution instead returned at `0x08A94000` with the load complete and target registers untouched.

[VERIFIED] devkitARM, cached 3DS CMake flags from `CMakeFiles/p3p_aot.dir/flags.make`, plus `-fstack-usage`. The three most frequent sources, measured with `arm-none-eabi-size` and GCC `.su` files. Text is per object before linking. Stack columns are individual static frame sizes in bytes, not a high-water measurement.

| Source → target | Source text before → after (bytes) | Source frame, both | Direct helper | Target frame |
| --- | ---: | ---: | ---: | ---: |
| 0163 → 0164 | 137683 → 138148 | 88 | 40 | 88 |
| 0034 → 0035 | 146774 → 147234 | 96 | 48 | 64 |
| 0154 → 0155 | 78908 → 79368 | 56 | 48 | 80 |

- [VERIFIED] PC production, two runs per endpoint per build with the heartbeat and WAV capture (same command as the census). The baseline reproduced the table below. Chaining changed the outer counts to 2,786,504 and 4,188,180. The difference between endpoints fell from 1,628,199 to 1,401,676 (−13.91%). This counts the entire dispatch loop, including changes to where nested calls unwind. It is not a count of individual edges bypassed.
- [VERIFIED] All eight stops matched the census PC and the respective WAV hashes. At 22,165, both builds also matched the PC and WAV with chaining disabled (100,237,610 iterations each) and depth limited to 1 (57,187,630 vs 57,194,563). Equal vblank endpoints matter because equal production dispatch budgets can reach different guest states.
- [VERIFIED] Unchanged diagnostic build, two 20M title replays with `--dump-events` and `--wav`: dispatch limit at `0x08A87150`, events SHA-256 `633053b2d3845a5c08627106b980ddb46eb92a4bf4b35366ac4a457b6349bdd8`, WAV `ac9ddd172ca7a9f34024bbe0ca62455430ee9dcda8bc5b51f1177fb6e4f9dc20`. Production has no event trace.

## Sequential AOT unit exits (#209, part of #148, 2026-12-13)

- [VERIFIED] ULUS-10512 at `3530a49`, PC Release, `P3P_PRODUCTION_RUNTIME=ON`, `P3P_AOT_OPT="-Os -fno-gcse -fno-schedule-insns -fno-schedule-insns2"`. In a temporary copy of `recomp/PSPRecomp/tools/codegen_main.cpp::emit_function_source`, instrument only the `!function.instructions.contains(next)` exit after regular or packet emission. Emit a function-local static counter at each site immediately before the PC assignment. Increment on execution and print the target and 64-bit count on process exit. A site never entered contributes zero. This excludes explicit jumps, calls, conditional branches and returns.
- [VERIFIED] All 135 sites target the next unit's base and have a matching label there (check the unit index and `L_<target>:` using `profiles/p3p/config/aot_layout.cmake`). Removing only the emitted counter lines and added `<cstdio>` includes for comparison leaves all 239 generated files byte-identical to the #208 CMake reference (237 units, registry and header).
- Reproduce with separate copies of the same 4/9 save. Run twice per endpoint and subtract per-target counts at 22,165 from those at 32,165 for the S0 window. Compare each pair's WAV and stop PC. Production disables event tracing, so this checks repeatability of those outputs only.

```text
p3p_pc_bootstrap --run-until-blocker --max-dispatches 200000000 --ms0 <copy> --savedata 1 --input profiles/p3p/input/local/first_battle.txt --render-from 9999999 --stop-vblank <endpoint> --wav <run.wav>
```

| Stop vblank | Sequential exits | Distinct targets | Last outer heartbeat | WAV SHA-256 |
| ---: | ---: | ---: | ---: | --- |
| 22,165 | 160,937 | 27 | 3,185,487 | `2a659b95908edabf4df7098d52f9154dd87ad90b656131cb13fa0ace9a651dcf` |
| 32,165 | 255,509 | 30 | 4,813,686 | `b083cb347e1a036ec050deb7ee52cd032b020f8ef8e1fde67b20f8b98aaa44ea` |

- [VERIFIED] Two further runs per endpoint set `set_runtime_heartbeat_hook` with interval 1 before `rt.run` and retained the last dispatch number (see `Runtime::run`, production loop). All four runs per endpoint agreed on the per-target counters, WAV and stop PC (`0x08B7FE34`). The heartbeat runs agreed on the dispatch numbers. The window contains 94,572 exits to 26 targets, or 9.4572 per vblank and 5.81 per 100 outer loop iterations. A nested return can resume within a caller. This ratio does not measure avoidable dispatches or CPU time.
- [VERIFIED] The three busiest targets are `0x08A94000` (52,152), `0x08890000` (15,000) and `0x08A70000` (10,004). The first follows the load at `0x08A93FFC` in generated unit 0163. [INFERRED] The concentration warrants a bounded prototype with a fallback. [UNVERIFIED] Net benefit after extra checks, code size and stack costs on ARM.

## Builder native profile (#208, 2026-12-13)

- [VERIFIED] Builder packaged by `make_release.py` from this tree, ULUS-10512, `--jobs 8`. Its `work/generated` equals `build/3ds/generated/auto` for all 237 units, the registry and the header; `auto_codegen_report.json` differs only in `rewritten_translation_units` and `registry_rewritten` (CMake rewrote an existing directory).
- [VERIFIED] Cache, same work folder: equal inputs printed `Generated code is up to date.` and `Compiling 0 of 238` (3 s), `.3dsx` unchanged. A comment added to `sdk/include/p3p_field_walk.hpp`: no generation, `Compiling 238 of 238`; cancelled after 20 s, 230 object stamps left. A line added to `sdk/native_leaves.txt`: generation started. Inputs restored: generation, `Compiling 20 of 238` (8 cancelled units and 12 compiled with the edited header), `.3dsx` byte-identical to the uncancelled build.
- [VERIFIED] devkitARM GCC, units 0035 and 0211 with the Builder's former hot flags `-O2` and with `-O2 -fgcse -fschedule-insns2`: byte-identical objects; `-Q --help=optimizers` shows both enabled at `-O2`.

## PSPRecomp GPR emission (#207, 2026-12-13)

- [VERIFIED] Compared Release `psp_recomp` before (f4313c1) and after changing `tools/codegen_main.cpp::gpr_write` in the fork. ULUS-10512, `--auto <out> 0x08804000 16384 build/3ds/generated/patches.txt`. Diagnostic used `--native-leaves profiles/p3p/config/native_leaves.txt`, Builder used `--no-transfer-records`, and 3DS CMake used both. Each pair matched byte for byte across all 237 unit sources, the registry and the header. The comparison is within each mode. Builder and 3DS CMake still differ (#208).
- [VERIFIED] Local Windows host, same populated output directory, 3DS CMake arguments above. Four runs per executable in ABBA BAAB order (A = f4313c1), with a PC replay running concurrently. Wall times in seconds, A 9.760, 10.163, 9.545, 9.676 and B 9.000, 8.735, 9.019, 9.106. Median 9.718 to 9.010 s. Median process CPU time 9.461 to 8.672 s. This covers generation and comparison against existing output only. [UNVERIFIED] Effect on a full clean build.

## ATRAC3plus source comparison (#310, 2026-12-29)

- [VERIFIED] Maxim Poliakovski [introduced the decoder in FFmpeg](https://github.com/FFmpeg/FFmpeg/commit/2e1fb96af36348479e14aa85f445915ea09e70fa). All seven files listed in `third_party/atrac3plus/README.md` matched the SHA-256 values from [FFmpeg n5.1.6](https://github.com/FFmpeg/FFmpeg/tree/6338d19eb349e23a2004eb6cdd863bdef454572d/libavcodec) and the bytes in `d2bac1b:third_party/atrac3plus/ffmpeg`.
- [VERIFIED] On Windows, GCC with `-O2`, the unchanged n5.1.6 codec with the compatibility layer from `d2bac1b` and the C++ port at `1298406b` produced identical interleaved S16 output on 1,624 synthetic 744-byte frames. Each of the seven supported channel layouts used a fresh decoder. For each of 1–28 and 32 quant units, eight consecutive frames varied window shape, gain, power compensation and stereo flags, with spectral data in the first and last units. This comparison shares the historical project's FFT approach. Separately, standalone FFmpeg 7.1.1 matched three mono and three stereo frames exactly (18,432 samples).
- [VERIFIED] #305. Both [n5.1.6](https://github.com/FFmpeg/FFmpeg/blob/6338d19eb349e23a2004eb6cdd863bdef454572d/libavcodec/atrac3plusdec.c#L293) and [5865e94](https://github.com/FFmpeg/FFmpeg/blob/5865e94367d70c697b04b1baa0b81dc768981824/libavcodec/atrac3plusdec.c#L305) share the scratch layout in `src/decoder.cpp::reconstruct_frame`. The final 256-float transform starts at 15 × 128 and ends 128 floats beyond the 2,048-float row. Matching PCM cannot establish correct sizing. #309 concerns the reverse pointer step in `src/imdct.cpp::half`, also present in [the old MDCT routine](https://github.com/FFmpeg/FFmpeg/blob/6338d19eb349e23a2004eb6cdd863bdef454572d/libavcodec/mdct_template.c#L122).
- [VERIFIED] #306. A mono signal followed by a terminator-only packet repeated the previous 1,864 nonzero samples in both project builds. The old wrapper reused planes (`d2bac1b:p3p_atrac3plus.c` and `p3p_compat.c::ff_get_buffer` under the module), as does `Decoder::State`. Standalone FFmpeg 7.1.1 returned silence in this test. #307. After a signal unit followed by an unsupported extension in the same packet, all three decoders produced 2,048 nonzero samples on the next silent packet. Both standalone tests used WAV input with `-max_size 64` to deliver one packet per frame.
- [VERIFIED] #308. The [FFmpeg frame loop](https://github.com/FFmpeg/FFmpeg/blob/6338d19eb349e23a2004eb6cdd863bdef454572d/libavcodec/atrac3plusdec.c#L356-L404) reads the supplied packet and caps the reported count. Both project builds returned 8 for two 64-byte packets with identical first eight bytes and different PCM at `block_align=8`. The game adapter `core/src/hle/mpeg.cpp::Atrac3plusAuDecoder::decode` already passes the exact frame size.
- [UNVERIFIED] Effects on hardware and other streams remain open. This synthetic comparison did not repeat the historical movie measurements below.

## ATRAC3plus decoder in C++ (#202, 2026-12-12)

- [VERIFIED] The C++ port decodes both P3P movies to the same bytes as the FFmpeg C files with P3P3DS glue it replaced: `decoded.wav` SHA-256 `39d8e7702bd1e275...` (`P3OPMV_P3P.pmsf`) and `a174bdcd70c7bba6...` (`P3OPMV_P3PB.pmsf`), full hashes in `third_party/atrac3plus/README.md`; also under trap-mode UBSan. The #200 claims against FFmpeg 7.1.1 below therefore hold for the port.
- [VERIFIED] PC runner events and WAV of a 20M-dispatch run are unchanged from #200 (`docs/CURRENT_STATE.md`).

## ATRAC3plus decoder (#200, 2026-12-12)

- [VERIFIED] `third_party/atrac3plus/ffmpeg/*` were byte-identical to FFmpeg n5.1.6 `libavcodec/` (SHA-256 list in `third_party/atrac3plus/README.md`). Replaced by the C++ port in #202 (entry above).
- [VERIFIED] Our decode of both P3P movies is within 1 LSB of FFmpeg 7.1.1, SNR 108.6 / 109.6 dB, every AU decoded (`tools/movie_reference.py`, `decoded_vs_reference`).
- [VERIFIED] The module's inverse MDCT equals FFmpeg's algorithm computed with a direct DFT (max error 4e-10 for N = 32 and 2e-6 for N = 256, against peaks 0.005 and 59) and, for N = 256 with scale -1, the closed form `sum_k X[k] cos(2 pi / N (n + 1/2 + N/4)(k + 1/2))` (`tests/test_atrac3plus.cpp`).
- [VERIFIED] PSMF ATRAC3plus AU header bytes 2-3 are the codec parameters FFmpeg's OMA demuxer reads (channel id in bits 10-12, frame size (bits 0-9) * 8 + 8): 0x285C gives stereo and 744 bytes on both movies, and the frames decode against FFmpeg. Replaces the earlier [INFERRED] reading of byte 2 alone.
- [VERIFIED] On the PC runner the game outputs our decoded PCM unchanged (byte-identical blocks in the run's WAV).

## mvd:STD probe (#198, 2026-12-12)

- [VERIFIED] `ffmpeg -vf extractplanes=y -f framecrc` writes adler32 seeded with 0 over the 130,560 bytes of each Y plane (three frames recomputed with `zlib.adler32(data, 0)`; FFmpeg `libavformat/framecrcenc.c`).
- [VERIFIED] libctru `services/mvd.h`: `MVD_OUTPUT_YUYV422`, `MVD_DEFAULT_WORKBUF_SIZE` 0x9006C8, status `MVD_STATUS_FRAMEREADY` 0x17003 and `MVD_STATUS_PARAMSET` 0x17001; the probe follows `3ds-examples/mvd/source/main.c` (NAL units with a 3-byte start code, render after each non-parameter-set unit).
- [VERIFIED] Azahar (`references/azahar/src/core/hle/service/mvd/mvd_std.cpp`) registers every `mvd:std` command with a null handler.
- [UNVERIFIED] Which byte lane of MVD's YUYV422 output is Y, whether MVD outputs a picture late, its speed, and `mvd:STD` access from the Homebrew Launcher: the probe's hardware run answers them.

## Movie streams and reference decode (#196, 2026-12-12)

- [VERIFIED] Stream parameters from FFmpeg 7.1.1 `-bsf:v trace_headers` over every SPS, PPS and slice header of both movies of the local ULUS-10512 ISO: `profile_idc` 77, `level_idc` 21, `entropy_coding_mode_flag` 1, `pic_width_in_mbs_minus1` 29, `pic_height_in_map_units_minus1` 16, `frame_mbs_only_flag` 1, `frame_cropping_flag` 0, `max_num_ref_frames` 1, `slice_type` only 5 (P) and 7 (I), `weighted_pred_flag` 1 in 1 and 5 PPS.
- [VERIFIED] `aus.csv` against `ffprobe -show_entries packet=size,pts` on the same PS stream: equal count and sizes, equal PTS wherever ours is set (`tools/movie_reference.py`, `video_split_vs_ffprobe`).
- [INFERRED] PSMF ATRAC3plus AU header byte 2 = 0x24 means mono (PPSSPP `MediaEngine::getAudioSamples`); both movies have 0x28 and decode as stereo. Superseded by the #200 entry above (codec parameters, channel id).
- [UNVERIFIED] Whether the New 3DS `mvd:STD` decodes Main/CABAC at this level fast enough (libctru defines `MVD_H264_LEVEL_2_1`).

## Save export (#20, 2026-12-12)

- [VERIFIED] Mode 5 encryption is the inverse of the decryption verified in #111: two real PPSSPP saves (ULUS10512DATA00 and 01, 88,516 bytes, `SAVEDATA_PARAMS` 0x41) re-encrypt byte for byte with their own header, checksum included; the committed PPSSPP test vector too (`tests/test_save_import.cpp`).
- [VERIFIED] Reference: PPSSPP `Core/Dialog/SavedataParam.cpp` `EncryptData` (header, zeroed tail, MAC over header + data), `UpdateHash` (order: +0x20, byte 0 |= 0x01 | 0x40, +0x70 mode 5, +0x10 mode 1) and `GetSaveCryptMode` (only byte 0 read); `Core/HLE/sceChnnlsv.cpp` `sceSdMacFinal` (modes 2, 4 and 6 use the fuse key).
- [INFERRED] PPSSPP loads exported saves; [UNVERIFIED] a real PSP does (fuse-key hash left zero).

## PSPRecomp fuzzing (#191, 2026-12-12)

WSL Ubuntu 24.04; libFuzzer targets built with clang 18 `-fsanitize=fuzzer,address,undefined`, drivers with GCC 14 `-fsanitize=address,undefined -fno-sanitize-recover=all`, `detect_leaks=1`:

- [VERIFIED] One finding: UBSan `null pointer passed as argument 1` at `recomp/PSPRecomp/src/elf32.cpp:219` (`apply_relocations`, a PSP relocation section of size 0), from the deterministic driver's mutations of a synthetic relocation PRX. Fixed by skipping empty sections; `relocation_sites` has the same shape but its loop never runs for 0 records.
- [VERIFIED] After the fix, 15 minutes of libFuzzer: ELF input path 354,997 inputs in 8 processes (2,718 edges, 1,126 corpus files, seeds: synthetic test PRX files and one game PRX), deflate 56,183 inputs in 3 (256 edges): no crash, sanitizer report, leak, timeout or out-of-memory, and no exception other than `psprecomp::Error`.
- [VERIFIED] Both corpora replayed through the GCC drivers, and the decrypted EBOOT before and after the Russian translation's patch: clean, about 3.5 s per EBOOT.
- [VERIFIED] 1,000 mutants of the decrypted EBOOT that change only its structures (ELF header, program and section headers, `.rodata.sceModuleInfo`, `.lib.stub`, `.rodata.sceNid`, `.lib.ent`, PSP relocation sections; 1-4 edits each) through the GCC driver: no failure. The mutants and the corpora (derived from game files) were deleted afterwards.
- [VERIFIED] Windows (MinGW, no sanitizers): `psprecomp_fuzz_elf` and `psprecomp_fuzz_deflate` pass in CTest, 7 s and 5 s.
- [INFERRED] Not covered: the code generator's output stage (`tools/codegen_main.cpp` writing C++) and inputs above 64 KiB in libFuzzer; the EBOOT mutants exercise the large-file path.

## `p3p-bindiff` in Rust (#189, 2026-12-12)

Windows; the Zig 0.17.1 build (`-Doptimize=safe`) and the Rust 1.98.0 release build run on the same inputs (`.tmp/bdeq/compare.py`, not tracked):

- [VERIFIED] 53 of 53 cases give byte-identical stdout, stderr and exit codes. Inputs: the decrypted EBOOT before and after the Russian translation's xdelta (applied by `p3p-cpk patch` and the translation's own `eboot_rus.elf`), four test PRX files, ARM ELF files and CSV files (refused in `--elf` mode), each pair in text, `--json`, `--elf` and `--elf --json`; usage errors, a missing file, the ISO (over 256 MiB), a folder and an encrypted `~PSP` header.
- [VERIFIED] `python tools/bindiff/check.py`: Clippy `-D warnings` clean, the 4 Zig unit tests ported, and the 15 CLI tests of `test_cli.py` pass on both builds; the only test change is the `--version` text (`p3p-bindiff 0.1.0 (Rust)`).

## `p3p-cpk` in Rust (#187, 2026-12-12)

Local ULUS-10512 ISO, Windows; the Zig 0.17.1 build (`-Doptimize=safe`, master `6b2b529`) and the Rust 1.98.0 release build run on the same inputs (`.tmp/cpkeq/compare.py`, not tracked):

- [VERIFIED] 38 of 39 cases give byte-identical stdout, stderr and exit codes, and identical written trees: `list` of `umd0.cpk`, `umd1.cpk`, a filter, the Russian translation's `rus.cpk` and a small `mod.cpk`; `extract` of all of `umd0.cpk` (5,860 files), `umd1.cpk` (338), a filter (960) and `rus.cpk` (1,705); `diff` and `bind` of the translation as a `.cpk` and as an Aemulus folder (1,552 and 1,678 files written), and of `mod.cpk`; `patch` of the translation's EBOOT xdelta; `check-trace` of a good and a damaged `--io-trace`; 20 usage and input errors.
- [VERIFIED] The remaining case is deliberate: a folder given as the archive was `ExpectedCpkPathOnImage` (Zig, Windows: the folder opens as a 0-byte file); it is now `IsDir` on every system.
- [VERIFIED] `python tools/cpk/check.py`: Clippy `-D warnings` clean, 12 unit tests (the Zig tests, ported), the unchanged 41 CLI tests of `test_cli.py`, including the asynchronous Windows pipe and the damaged archive, mod and patch fuzzing.
- [INFERRED] Speed: full `extract` of `umd0.cpk` 32 s (Rust) against 59 s (Zig) in one run, `diff` of the translation folder 0.12 s against 17 s; small extracts vary 1-7 s with the run order on this disk, so they are not a measured difference.

## Contributed scheduler and native-code changes (#163, reviewed in #166, 2026-12-11)

- [INFERRED] (#163) The PSP does not switch threads while the running thread has interrupts suspended (`sceKernelCpuSuspendIntr`), so `ThreadManager` defers a pending preemption until they are resumed. No uOFW or hardware-test citation yet.
- [VERIFIED] (#166) Over the `new_game.txt` route and the first battle the PC runner's frames and audio are unchanged by #163 (frame hashes and WAV); thread preemptions between background threads 28-32 moved by about 1 us of virtual time.
- [VERIFIED] (#167) The direct functions and native leaves of #163 record no control transfers, so `p3p_interpreter_differential` could not match them transfer by transfer (431 failures of 1,200). Builds that record transfers now keep them off: 0 failures, and a deliberately broken ADDU is still caught (19 mismatches).
- [INFERRED] (#162) An 80 ms output lag covers the 3DS audio gaps (contributor's hardware gaps up to about 73 ms).

## `p3p-cpk patch` (#83, 2026-11-06)

- [VERIFIED] The Russian translation's EBOOT patch applies to the local decrypted EBOOT with a matching Adler-32 (one window). 47,707 bytes differ: `.rodata` 29,798, `.data` 17,907, `.text` 2.
- [VERIFIED] `python tools/cpk/check.py`: 31/31 CLI tests, with synthetic ADD, COPY, RUN, overlapping copy, bad checksum, secondary compression, truncated input and 150 damaged patches (exit 0 or 2, never a panic). Unit test of the RFC 3284 code table landmarks.

## `p3p-cpk diff` (#76, 2026-11-06)

Local ULUS-10512 ISO, Windows, Zig 0.17.1 `-Doptimize=safe`:

- [VERIFIED] All of `umd0.cpk` as the mod, against the image's `umd0.cpk` and `umd1.cpk`: `mod files=5860 added=0 changed=0 same=5860 case_differs=0 base files=6198`, exit 0, 6 s. Each file is extracted from both sides.
- [VERIFIED] A mod built from real game files, compared with both archives: `AICALC.TBL` stored uncompressed is `same` (compressed in the game); `battle_pack2.bin` with one byte flipped, same size, is `changed`; `v100001.afs` from `umd1.cpk` is `same`; a lower-case name is `same ... case-differs`; a new file is `added`. Exit 1. Against `umd0.cpk` alone the `umd1.cpk` file is `added`.
- [VERIFIED] The CriFsV2Lib sample CPK, written by another tool: 3 files `added`, exit 1.
- [VERIFIED] `python tools/cpk/check.py`: 24/24 CLI tests, including 150 damaged mods through `diff` (exit 0, 1 or 2, never a panic).

## CPK host CLI (#65, 2026-11-06)

Local ULUS-10512 ISO, Windows, Zig 0.17.1 `-Doptimize=safe`, oracle `experiments/cpk-check` (CriFsV2Lib):

- [VERIFIED] `list`: `umd0.cpk` (5,860 files) and `umd1.cpk` (338) match the oracle's listing line for line in name, offset, stored and extracted size.
- [VERIFIED] `extract`: all 6,198 files are byte-identical to the oracle's extraction, one oracle process per file and `cmp`; 5,018 of them are CRILAYLA-compressed.
- [VERIFIED] `check-trace` on an `--io-trace` from the 20M replay: both print `cpk reads=40 header/toc=4 file_matched=36 mismatched=0 unclassified=0 non_cpk=2493`, exit 0. With the hash of one file read changed, both print the same `MISMATCH` line and `mismatched=1`, exit 1.
- [VERIFIED] `list` flags a file as compressed from the TOC (`ExtractSize` differs from `FileSize`), the same 5,018 files as reading each file's `CRILAYLA` magic. `extract` still decides by the magic.
- [INFERRED] Reading the magic of every file made a first `list` take 33.2 s, against 0.13-0.14 s when repeated: 5,860 reads across the image on a cold disk. Only that one cold run was seen.
- [VERIFIED] Warm file cache, final build: `list umd0.cpk` 46-67 ms against the oracle's 89-142 ms (5 runs each); `check-trace` 47-56 ms against 217-865 ms (3 runs each). Both are mostly process startup. What matters here is that the tool needs no .NET SDK or NuGet restore.
- [VERIFIED] `python tools/cpk/check.py`: format check, Debug and safe unit tests, 18/18 CLI tests on synthetic fixtures: stored and CRILAYLA files, masked tables, an ISO, path traversal, truncated tables, 250 randomly damaged archives through `list` and `extract` (exit 0 or 2, never a panic).
- [VERIFIED] The build before the stdout fix exits with code 3 (panic) in `test_output_to_a_full_asynchronous_pipe`, so the test detects the bug. The pipes of Python's `subprocess` are synchronous and never showed it.
- [VERIFIED] CI job `CPK tool` passes on `ubuntu-24.04` and `windows-2022`, including the CLI tests. On Linux the asynchronous pipe test is skipped.

## BinDiff host CLI (#59, 2026-11-05)

- [VERIFIED] `tools/bindiff/src/diff.zig::parseElf` checks ELF32/LE/MIPS, table and payload bounds, load sizes, address overflow and section-name termination. It accepts PSP PRX type `0xFFA0` as in `recomp/PSPRecomp/include/psprecomp/elf32.hpp::kElfTypePspPrx`. It deliberately reads metadata only; PSP loading, relocations, imports and Allegrex analysis remain in PSPRecomp. `compareElf` pairs entries by index and compares file payloads; NOBITS has no file payload.
- [VERIFIED] Windows, Zig 0.17.1: `python tools/bindiff/check.py --zig <compiler>` passes format checking, 4/4 Debug and 4/4 safe unit tests, safe build and 14/14 Python CLI tests. `tools/bindiff/test_cli.py::pair` compares actual repeated JSON output bytes; `test_randomized_positional_oracle` checks 40 seeded file pairs against an independent Python oracle. Other cases cover structural additions/removals, content and header changes, absent section tables, non-UTF8 names, malformed inputs, read/write errors and input/report limits. No speed comparison with other languages was measured.
- [VERIFIED] The official Windows 0.17.1 archive matches SHA-256 `b03f477a1943673e02aca0f570e8030dffd536ce1f45cbc4d3326ec31159562e` from `https://ziglang.org/download/index.json`. The installed compiler reports 0.17.1 in the installation process and a fresh PowerShell process using the persisted user PATH. Installation file lengths sum to 378,964,486 bytes (19,520 files), excluding archives/build caches.
- [VERIFIED] Windows `GetFileInformationByHandleEx(FileStandardInfo).AllocationSize` summed across those files reports 407,097,752 allocated bytes; local measurement: `.tmp/zig-install/disk-usage.json`. The first Windows CI formatter failure was CRLF checkout conversion; `.gitattributes` pins LF for the tool. A clean `core.autocrlf=true` index checkout passed the unchanged formatter gate, followed by all BinDiff checks (`.tmp/bindiff-worktree/.tmp/bindiff-check-eol.log`).
- [VERIFIED] After merging `origin/master` (`0b4845e`), a separate no-game Windows Release CMake build and full CTest completed (19 passed, 6 skipped, no failures); local evidence: `.tmp/bindiff-worktree/.tmp/ctest-bindiff-merged.log`. BinDiff checks also passed again (`bindiff-check-merged.log` in the same directory). Local P3P ELF self-comparison emitted no structural/byte changes and code 0 (`.tmp/bindiff-worktree/.tmp/bindiff-evidence/real-elf.json`). No proprietary fixtures are committed.
- [VERIFIED] `python tools/bindiff/check.py --download` verified/extracted the official Windows archive and passed all checks (`.tmp/bindiff-worktree/.tmp/bindiff-check.log`). A safe `x86_64-linux` cross-build passed (`.tmp/bindiff-worktree/.tmp/bindiff-linux-build.log`). [UNVERIFIED] Linux execution before CI. `.github/workflows/ci.yml::bindiff` installs Python 3.13 and downloads official SHA-256-pinned Zig 0.17.1 for each Windows/Linux runner, then runs the shared checks without game data.

## Host time audit and Rust candidates (#50, 2026-11-05)

- [VERIFIED] Commit `f876554`, Windows 11, i5-12400F (12 threads), host GCC 16.1 (WinLibs), devkitARM GCC 16.1. Each process was measured on its own, single runs unless noted. Logs and the summary are under `.tmp/rust-audit/` (`REPORT.md`, `builder_run1.log`, `ninja_stats.txt`, `ctest.log`, `interp_diff*.txt`/`.log`, `run/`, `python_tools.txt`).
- [VERIFIED] Builder CLI, clean ISO -> `.3dsx` with a package built by `make_release.py` (`--cli --iso <ISO> --devkitpro <dir> --work <fresh dir>`, automatic job count chose 7): 282 s total. ISO read and EBOOT decryption 0.36 s, `psp_recomp` generation 8.1 s (2.9 %), devkitARM GCC on 238 units 252.1 s (89.4 %), link 19.6 s (6.9 %), `3dsxtool`/`smdhtool` 2.0 s. Stage boundaries are taken from the timestamped CLI progress lines.
- [VERIFIED] Host development build, last run of each target in `build/.ninja_log`, commands that produce several outputs counted once: host GCC on the 237 AOT units 5,676 CPU-s (95.9 %), the single `psp_recomp` command 9.1 s (0.2 %), all runtime, test and tool sources and links about 4 %. No-op build 1.5 s.
- [VERIFIED] `ctest --test-dir build -j6 --output-on-failure`: 27/27 in 57 s, of which `p3p_interpreter_differential` 50 s. Alone it takes 28.0 s; with 1 function 0.74 s, with 100 functions 7.35 s (default 400 functions, 1,200 cases, 27,640 guest transfers). [INFERRED] Most of the about 22 ms per case goes into restoring and copying the 32 MiB guest RAM and the VRAM for each of the two executions (`tests/test_interpreter_diff.cpp`, `restore()` and `execute`), not into guest code. Tracked in [#48](https://github.com/endercodezz/P3P3DS/issues/48).
- [VERIFIED] PC runner, diagnostic build, `--run-until-blocker --max-dispatches 20000000 --ms0 .tmp/ms0`: 52.3 s and 52.6 s, 29.5 s with `--render-from 9999999`. Both event dumps have SHA-256 `1a5f566002148933522c869ed3febb9eae3d652764501d20e8437b3b1898e605`, the same as the earlier replays. Sampling profile (`--sample`, `tools/profile_symbols.py`, 26,410 samples): GE software renderer 38 %, system DLLs 30 % (ntdll 22.9 %, [UNVERIFIED] cause), psprecomp runtime 21 % (event maps with `std::map<std::string>` about 8 %, guest memory accessors about 12 %), AOT units 2.9 %. Tracked in [#49](https://github.com/endercodezz/P3P3DS/issues/49).
- [VERIFIED] Python tools: `prepare_game.py --check-only` 0.24 s, full extraction of 1.2 GB 38.8 s against 29.3 s for a plain `cp` of the 1.32 GB ISO on the same disk; `run_autotests.py` 2.7 s, `verify_aot_layout.py` 0.23 s, `summarize_events.py` on a 10 MB dump 0.22 s, `sync_agent_skills.py --check` 0.12 s.
- [INFERRED] No measured stage contains P3P3DS CPU-bound code that is at least 10 % of the stage and limited by the language. Our hot spots come from algorithms and data structures (whole-RAM copies, per-pixel software rendering, string-keyed event maps), which C++ changes address without a second toolchain. The dominant costs are external: GCC on generated code and the devkitARM linker ([#47](https://github.com/endercodezz/P3P3DS/issues/47)). Decision: no Rust migration of host tooling; revisit only for a new CPU-bound host tool. This agrees with #34 and #36. The 3DS runtime was not re-measured; its hardware split is in `CURRENT_STATE.md` (2026-10-11).

## PSPRecomp AUTO lowering benchmark (#34, 2026-11-04)

- [VERIFIED] The AUTO emitter calls four text passes after `emit_function_source` (`recomp/PSPRecomp/tools/codegen_main.cpp:1739-1742`). The experiment timed `analyze_program`, initial emission, each pass, and unit writes separately in a scratch copy of `generate_auto` from `db836c1`. The prototypes replaced the aligned-memory regex at its 20 emission sites with an enum for six load/store operations. One used a C++ switch, the other a Rust match behind one C ABI call per emitted access. The Rust variant included DLL loading and calls in the measured emission time. Both retained the old prefixes on the manual emission path.
- [VERIFIED] Windows x64, GCC 16.1.0 (`-O3 -DNDEBUG -std=c++20`) and Rust 1.98.0 (`x86_64-pc-windows-msvc`, `-O --crate-type cdylib`). Three rotating rounds with a fresh directory per variant. Command shape from the repository root: `<variant.exe> profiles/p3p/game/eboot.elf --auto <fresh-dir> 0x08804000 16384 build/generated/patches.txt --no-transfer-records`. ELF SHA-256 `be2abbd43a4ae7ce5aa2f1f146083ffe0d924fc2eb1874e6fcdc21cba40d49db`; patch list SHA-256 `0c8682ea7e1e5c54aab1158d26c8543aea644b354dd1ad158a3e4762f6db49df`.
- [VERIFIED] Median baseline stages in seconds: analysis 0.50, emission 0.58, GPR 0.21, FPR 2.39, aligned memory 2.31, VFPU 28.41, unit writes 1.03. Other work is included in wall time. Median wall time was 37.26 s baseline (37.23–38.57), 38.53 s C++ (36.46–43.28), and 35.88 s Rust (35.72–37.44). Median emission was 0.59 s for C++ and 0.87 s for Rust. Median process peak working sets were 219.8, 220.1, and 220.4 MiB respectively, including the Rust DLL in the same process.
- [VERIFIED] The nine comparison runs and initial instrumented run matched the unmodified generator by filename and SHA-256 for all 240 outputs, including 237 units, the header, the registry and `auto_codegen_report.json`. Local artifacts: `.tmp/psprecomp-34/{build.ps1,benchmark.ps1,instrument.py,memory_lower.rs,timings.txt,output-sha256.txt}`. The SHA-256 of the manifest is `6ee69504bda0cb7f4ba46326564092ac108b0db0e9ebb91248e205344ee40861`.
- [INFERRED] Both prototypes remove the aligned-memory text scan. Unit-write time varied from 0.72 to 5.64 s across the runs, and the timed Rust emission did not consistently beat C++ across the three rounds. This experiment does not isolate a Rust speed advantage or demonstrate a correctness improvement over typed C++. Adoption would add Rust build tooling and a DLL in the measured configuration. Decision for #34: retain the production C++ path. The largest measured opportunity is the separate VFPU pass.

---

## Production VFPU prefilter (#38, 2026-11-05)

- [VERIFIED] `recomp/PSPRecomp/tools/codegen_main.cpp::replace_vfpu_calls` uses a literal search before matching the existing regex at each candidate. `lower_constant_vfpu_accesses` retains the order, regex patterns and replacement formats from `b35d2cc`.
- [VERIFIED] Windows Release build (`cmake --build build --config Release --parallel 6`) generated 237 units and rewrote zero in its existing output directory. Independently, `psp_recomp profiles/p3p/game/eboot.elf --auto <fresh-dir> 0x08804000 16384 build/generated/patches.txt` took 9.26 s with the filter and 40.31 s before it. A fresh run with `--no-transfer-records` took 7.50 s. Each of the two modes matched its own original 240-file manifest by filename and SHA-256. `tools/verify_aot_layout.py <fresh-dir> 237 16384` passed for both modes. Timings, original diagnostic output, fresh outputs, manifests and build log are in `.tmp/vfpu-production/`. The earlier unmodified release output used for comparison is `.tmp/host-language-research/a`.
- [VERIFIED] SHA-256 of the diagnostic manifest (`diagnostic-sha256.txt`) is `0f3b7406d056ad0e6e268f46bacca6f12c064c62a08a6acaadc4956a499b6ff1`. SHA-256 of the release manifest (`release-sha256.txt`) is `6ee69504bda0cb7f4ba46326564092ac108b0db0e9ebb91248e205344ee40861`.

---

## Thread-entry frontier provenance micro-sprint

- [VERIFIED] The `SceWaveMain` UID 5 initial context switch installs its stored entry `0x08B64FE0` without a guest JAL to that address. Evidence: `core/src/hle/threadman.cpp::start_thread`, `platform/pc/telemetry.hpp::blocker_type`, `.tmp/thread-entry-before.json` and `.tmp/thread-entry-check/report.json`. The new `thread_entry_transfer` record is one-shot and is invalidated by guest execution/transfer or another switch.
- [VERIFIED] The relocated ELF analyzer (`.tmp/thread-entry-analysis_functions_auto.csv`, `sub_08B64FE0`) and `p3p_frontier_check --thread-entry` report a closed supported CFG of 454 instructions and 107 blocks with an independent predecessor return/delay slot. The 21-seed AOT executes that entry and reaches missing `sceAudioOutputBlocking`, NID `0x136CAF51` (`references/uofw/src/kd/audio/exports.exp:51`). Full CTest 12/12 and two identical final replays (SHA-256 `9999960D59DC3166FE03051390EAD0DA4139321DD3A79081AF1EDBC6034A629B`) confirm this PC-host result; no hardware execution or audio output is claimed.

---

## VFPU text lowering comparison (#36, 2026-11-04)

- [VERIFIED] `recomp/PSPRecomp/tools/codegen_main.cpp::lower_constant_vfpu_accesses` applies 12 ordered regex replacements to each generated unit. A Windows scratch harness based on `ddd57e1` timed each replacement. It compared the original implementation with a C++ literal-name prefilter that invokes the existing regex only at candidate offsets, and with a Rust parser that validates arguments at those offsets. All variants kept the order of the 12 rules. The Rust pass timer includes one DLL call, UTF-8 validation and the output copy per unit.
- [VERIFIED] Three rotating rounds used fresh output directories and the same Windows executable and ULUS-10512 inputs. GCC 16.1.0 with `-O3 -DNDEBUG -std=c++20`, Rust 1.98.0 with `-O -C panic=abort --crate-type cdylib` on `x86_64-pc-windows-msvc`. Command shape from the repo root with `P3P_VFPU_EXPERIMENT` set to `baseline`, `cpp` or `rust`: `profile.exe profiles/p3p/game/eboot.elf --auto <fresh-dir> 0x08804000 16384 build/generated/patches.txt --no-transfer-records`. ELF SHA-256 `be2abbd43a4ae7ce5aa2f1f146083ffe0d924fc2eb1874e6fcdc21cba40d49db`; patch list SHA-256 `0c8682ea7e1e5c54aab1158d26c8543aea644b354dd1ad158a3e4762f6db49df`.
- [VERIFIED] Median VFPU stage time was 29.747 s baseline (29.344–30.904), 0.835 s C++ (0.796–1.024), and 0.362 s Rust (0.351–0.368). Baseline medians for the individual replacements ranged from 2.406 s for scalar reads to 2.530 s for `vcmp`. Median generator wall times were 43.98 s (40.11–67.55), 21.11 s (13.24–23.45), and 15.05 s (9.54–18.87). File writing and other work outside the VFPU timer varied across runs. Median peak working sets were 219.9, 219.6, and 219.7 MiB respectively.
- [VERIFIED] All nine runs matched the unmodified generator by filename and SHA-256 for all 240 outputs. The C++ filter matched each rule on the game corpus. A separate fixture exercised all 12 Rust rules, nested scalar reads/writes and unsupported argument forms against the original regex patterns. Artifacts are under `.tmp/vfpu-lowering/` (`vfpu.rs`, `instrument.py`, `build.ps1`, `benchmark.ps1`, `verify_fixture.py`, `timings.txt`, per-run stderr, `output-sha256.txt`). The manifest SHA-256 is `6ee69504bda0cb7f4ba46326564092ac108b0db0e9ebb91248e205344ee40861`.
- [INFERRED] The literal filter accounts for about 98% of the measured reduction in VFPU stage time. The Rust parser saves another 0.47 s per complete generation compared with this C++ prototype. The prototype also replaces the 12 regex rules with a separate parser and uses a Rust-built DLL. The comparison supports evaluating the small C++ filter for production first. These are Windows generator measurements with the original C++ output.

---

## Audio reservation micro-sprint

- [VERIFIED] ULUS-10512 first calls `sceAudioChReserve(-1,448,0)` at `0x08B64264`; after return it tests the sign of `V0` and stores the channel number. Evidence: `build/generated/p3p_generated.cpp:L_08B64254/L_08B6426C`, `.tmp/audio-before.json`, `.tmp/audio-reserve-1.json`. A temporary register probe established `A3=0x08E10000` and `V0_before=0x08E10CA0` and was removed.
- [VERIFIED] uOFW `references/uofw/src/kd/audio/audio.c:440-500`, PSPSDK `psp/pspsdk/src/audio/pspaudio.h:31-56,69-97` and inspected pspautotests `references/pspautotests/tests/audio/sceaudio/reserve.expected:1-70` support descending free-channel selection and the implemented channel, size and format errors. The PC runtime reserves channels 7, 6, 5, 4 and resumes guest execution; focused test `tests/test_hle_audio.cpp` and two deterministic replays establish the limited host behavior. No hardware autotest was run, and no audio samples were played.

---

## Observed UMD wait micro-sprint

- [VERIFIED] The executed P3P call at `0x08AA1608` passes `A0=0x20` to `sceUmdWaitDriveStat` and resumes at `0x08AA1610` without testing `V0`; evidence: `build/generated/p3p_generated.cpp:L_08AA1608/L_08AA1610`, `.tmp/umd-wait-before.json`, `.tmp/umd-wait-final-1.json`. uOFW calls this bit `SCE_UMD_READABLE` (`references/uofw/include/mediaman.h:55-67`); PSPSDK labels the same numeric bit `PSP_UMD_READY` (`psp/pspsdk/src/umd/pspumd.h:46-53`).
- [VERIFIED] The limited host handler succeeds only for mask `0x20` with medium present and activation requested; otherwise it stops explicitly. Full CTest is 11/11; two final event files are identical at SHA-256 `E9CBBB420D3549174813B41B762171D4C78E5F0392C6EBA5135386A758044368`, reaching missing guest function `0x08A9B934` from `0x08AB29BC`. [INFERRED] The existing flags approximate readable status for this PC launch; no physical drive or filesystem mount was verified. See `docs/CURRENT_STATE.md` for full evidence and limits.

---

## New reference snapshot and oracle research (2026-09-28)

- [VERIFIED] Seven source snapshots were imported with exact SHAs (registry `docs/UPSTREAMS.md`, removed on 2026-10-06 when the research sources stopped being tracked; see its git history). The imported directories have no nested `.git`; upstream license files remain present where supplied. GLASS has an MPL-2.0 notice in `references/GLASS/Include/GLASS.h:4-8` but no root license file. The comparative evidence and limits are in `docs/REPOSITORIES.md` section 2.
- [VERIFIED] PPSSPP's WebSocket debugger event protocol is implemented in `references/ppsspp/Core/Debugger/WebSocket.cpp:30-50`; CPU state, breakpoint and memory handlers are under `Core/Debugger/WebSocket/`. This confirms an API surface, not a successful P3P capture.
- [UNVERIFIED] The proposed differential oracle has not yet observed original ULUS-10512 execution in PPSSPP. No HLE or runtime conclusion follows from the static API survey alone.
- [VERIFIED] Research-sprint regression on this HEAD: `cmake --build build --config Release --parallel 2`, full `ctest --test-dir build --output-on-failure` (11/11 on rerun), `build/p3p_pc_bootstrap.exe --verify-bootstrap` (PASS), and two `--run-until-blocker --dump-events .tmp/reference-replay-{1,2}.json` runs. Both JSON files have SHA-256 `33505F22B89F16D42B3EBCA31A2C808A550BA56DC68F0D33E55202BAD9861566`; both final blockers are missing `sceUmdActivate` at `0x08B80124` from `0x08AA15F8` on thread UID 2. An initial sandboxed CTest run could not create a temporary CSV inside workspace `.tmp`; the full rerun with workspace file access passed. No runtime frontier changed.

---

## UMD callback registration micro-sprint

- [VERIFIED] Medium presence is explicit per-kernel state, absent by default and present by PC bootstrap configuration. `sceUmdCheckMedium` returns 0/1 from that state; tests exercise both states and removal. Contract: `references/uofw/include/mediaman_user.h:74-79`, `psp/pspsdk/src/umd/pspumd.h:69-73`. Native replay returns 1 to `0x08AA15EC`, then stops at missing `sceUmdActivate` (`0x08B80124`). Two event traces match SHA-256 `33505F22B89F16D42B3EBCA31A2C808A550BA56DC68F0D33E55202BAD9861566`; see CURRENT_STATE. Presence does not imply implemented activation/readiness/mounting.

- [VERIFIED] Registration requires a Callback-type UID; zero/invalid/non-callback return `0x80010016`, valid/repeat return zero and retain one registered UID. Primary sources: `references/uofw/src/kd/mediaman/mediaman.c:590-607`, `references/uofw/include/mediaman_user.h:54-62`, `references/pspautotests/tests/umd/register.expected:1-6`. Implementation: `core/include/p3p3ds/hle/umd.hpp::UmdState::register_callback`; deterministic regression: `tests/test_hle_umd.cpp`.
- [VERIFIED] P3P registers owned callback UID 4 at stub `0x08B80114`, returns zero and enters guest `0x08AA15DC`; next missing service is `sceUmdCheckMedium` at `0x08B800EC`. Two native replays match SHA-256 `26DD4607202D819D5516386AD7F4D5E7D73FDB266ED4C469A103A3F40DDEADFB`. See CURRENT_STATE for reproduction and limitations; callback delivery and visual output remain unimplemented/unproven.

## Status Classification
- `[VERIFIED]`: Confirmed against primary source code, executable disassembly, or empirical hardware/runtime test.
- `[INFERRED]`: Supported by architectural evidence, but not yet directly measured on target hardware.
- `[UNVERIFIED]`: Hypothesis requiring experimental testing.
- `[WRONG]`: Refuted claim (kept for historical record to prevent regressions).

---

## 1. Game & Executable (Persona 3 Portable `ULUS-10512`)

[VERIFIED] Automated frontier checkpoint: 17 execution-proven managed seeds, native user execution, stable bootstrap and 10/10 tests. First committed CPU VRAM store: `0x08AB2B38` (`0xAE220004`) -> `0x04154004`, 4 bytes, UID 2. Sources: `profiles/p3p/config/frontier_checkpoint.json`, `platform/pc/main.cpp` VRAM observer, `GuestMemory::store32`; reproduction and hashes in `CURRENT_STATE.md`. [INFERRED] Allocator/resource metadata; not a verified pixel/frame.

| Claim | Status | Primary Source / Citation | Notes |
| :--- | :--- | :--- | :--- |
| P3P US Product Code is `ULUS-10512` | `[VERIFIED]` | `p3p/p3p-patches/ULUS10512.ini:1` | Confirmed as primary target. |
| PSP User PRX Virtual Base is `0x08804000` | `[VERIFIED]` | `psp/pspsdk/include/pspkerneltypes.h`, `recomp/PSP-recompilation-project/README.md:55` | Standard base for decrypted game ELFs. |
| Runtime Entry Point is `0x08804108` (`module_start`) | `[VERIFIED]` | `profiles/p3p/game/eboot.elf` (header `e_entry` + base `0x08804000`), `experiments/p3p-analysis/independent_analysis.json` | Exact initial execution address. |
| Total relocations in executable: 178,513 | `[VERIFIED]` | `recomp/PSPRecomp/src/elf32.cpp:206-296`, `experiments/p3p-analysis/analyze_elf.py` | 81,398 R_26, 45,148 R_LO16, 37,395 R_HI16, 14,572 R_32 (0 invalid, 0 unsupported). |
| Total library import stubs: 221 across 22 libraries | `[VERIFIED]` | `experiments/p3p-analysis/compare_analysis.py` | Exact multiset match (Counter / canonical sorted tuples) between independent parser and PSPRecomp for all 221 import tuples. |
| Recompiled P3P `module_start` executes on PC | `[VERIFIED]` | `platform/pc/main.cpp`, runtime execution test `build/p3p_pc_bootstrap.exe` | Recompiled C++ code executes guest blocks and branches natively. |
| Deterministic execution milestone reached | `[VERIFIED]` | `build/p3p_pc_bootstrap.exe --verify-milestone` | Starts at `0x08804108`, executes `SysMemUserForUser::0x35669D4C` (`sceKernelSetCompiledSdkVersion600_602`, SDK `0x06020010`), returns to `0x0880413C`, executes `SysMemUserForUser::0xF77D77CB` (`sceKernelSetCompilerVersion`, version `0x00030306`), returns to `0x08804148`, branches to out-of-line block `0x08804210`, jumps back to `0x08804188`, creates thread via `ThreadManForUser::0x446D8DE6` (`sceKernelCreateThread`), starts thread via `ThreadManForUser::0xF475845D` (`sceKernelStartThread`), context switches to `user_main` [UID 2] at `0x0880421C`, executes its prologue and initial blocks, and halts on call to uncompiled `sub_08B4E6A0` at PC `0x08B4E6A0`, $ra=`0x08804268`. |
| Control-flow target breakdown: J vs JAL | `[VERIFIED]` | `experiments/p3p-analysis/analyze_elf.py` | 21,845 `j` sites (14,362 targets), 59,553 `jal` sites (7,698 targets), combined 81,398 sites (21,470 targets). |
| All .text instructions recognized by baseline decoder | `[WRONG]` | Empirical decoder test (`psprecomp::decode_allegrex`) | 912,337 instructions (99.9209%) recognized; 722 instructions (0.0791%) currently unsupported in baseline (`madd`, `break`, `msub`). |
| Baseline decoder recognizes 99.92% of .text (912,337 / 913,059) | `[VERIFIED]` historical (superseded: now 912,808 lowerable, 251 unsupported, all `break`; `CURRENT_STATE.md`) | Empirical decoder pass over `.text` using `verify_p3p_decoder` | Exactly 722 instructions unsupported: 468 `madd` (fn=0x1C), 251 `break` (fn=0x0D), 3 `msub` (fn=0x2E). Sum: 468 + 251 + 3 = 722. |
| Codegen lowering covers 99.91% of .text (912,275 / 913,059) | `[VERIFIED]` | Audit of `codegen_main.cpp` lowering rules in `verify_p3p_decoder` | 912,275 instructions directly lowerable; 62 decoded instructions (10 `vfpu1`, 52 `vfpu4`) hit unlowered generic VFPU stub. |
| Intro Skip Hook address is `0x002594A4` (`li $v0, 6`) | `[VERIFIED]` | `p3p/p3p-patches/ULUS10512.ini:4` | Forces title screen state. |
| Mod Loader path prefix is `ms0:/PSP/GAME/P3P/%s` at `0x00395EE4` | `[WRONG]` | `p3p/p3p-patches/ULUS10512.ini:6-9` | The four words `0x3A30736D 0x5053502F 0x5033502F 0x0073252F` (little-endian) spell `ms0:/PSP/P3P/%s`, as used by the runners and `CURRENT_STATE.md`. |
| Mod Loader path prefix is `ms0:/PSP/P3P/%s` at `0x00395EE4` | `[VERIFIED]` | `p3p/p3p-patches/ULUS10512.ini:6-9`; `profiles/p3p/config/mod_paths.hpp` | Memory string replacement for loose file redirection. Both runners mount the alias at the profile's prefix. |
| Mod Loader search sequence is `bind/` -> `mod.cpk` -> `mod1.cpk` -> `mod2.cpk` -> `mod3.cpk` | `[VERIFIED]` | `p3p/p3p-patches/ULUS10512.ini:10-24` | Verified from community CWCheat table. |
| P3P event scripts are compiled `.bf` bytecode, not native MIPS | `[VERIFIED]` | `tools/Atlus-Script-Tools/Source/AtlusScriptCompiler/`, `p3p/Persona-3-Portable-Mod-Menu/ModMenu.flow` | Game engine uses an internal bytecode interpreter. |
| P3P uses CriWare CPK archives (`data.cpk`) | `[WRONG]` for the name: ULUS-10512 uses `USRDIR/umd0.cpk`, `umd1.cpk`, `MEMST.CPK` (ISO9660 listing); CPK format itself `[VERIFIED]` | `tools/CriFsV2Lib`, `tools/CriPakTools`, UMD file structure | Main asset container. |
| P3P has exactly 21,965 individual functions | `[INFERRED]` | `experiments/p3p-analysis/p3p_report.json` | 21,965 are heuristic analyzer *seeds* (prologue signatures / call targets); actual verified function boundaries require execution-driven discovery. |
| P3P has no self-modifying code | `[UNVERIFIED]` | Static inspection of `.text` | No evidence observed so far; runtime proof across all gameplay states requires live execution tracking. |
| `jal 0` at `0x0880433C` is the executed source of the former PC-zero stop | `[WRONG]` | Generated-code probes in `.tmp/p3p_generated_jal0_probe.cpp`; fixed-run trace `.tmp/sparse_dispatch_fixed_trace.txt` | The current path never enters `0x0880432C`, `0x08804334`, or `0x0880433C`. |
| Runtime `0x0880433C` contains an unrelocated literal `jal 0` | `[VERIFIED]` | `profiles/p3p/game/eboot.elf` file offset `0x3DC`; all 178,513 `SHT_PRX_RELOC` entries scanned; `recomp/PSPRecomp/src/elf32.cpp:206-295` | Raw and relocated words are both `0x0C000000`; no relocation exists at PRX-relative offset `0x33C`. |
| Sparse generated JR dispatch must select on `local_pc` | `[VERIFIED]` | `recomp/PSPRecomp/tools/codegen_main.cpp`; `.tmp/jal0_probe_trace2.txt`; `.tmp/sparse_dispatch_fixed_trace.txt` | Stale `ctx.pc` repeated the `0x08B1D0B0` epilogue 2,048 times and manufactured PC zero. Selecting `local_pc` returns once to `0x08AB306C` and advances to `0x08B17054`. |
| Execution frontier advances through ten proven guest functions to `0x08B1C594` | `[VERIFIED]` | `profiles/p3p/config/p3p_functions.csv`; `build/generated/p3p_generated.cpp`; `logs/p3p_bootstrap_latest.log`; executable disassembly at `0x08AB315C` and `0x08B1C594` | The final run reaches executable word `0x0E2C7165` (`jal 0x08B1C594`) at `0x08AB315C` with `$ra = 0x08AB3164`. The target is a distinct, currently unregistered function boundary. Runtime, HLE, and codegen semantics are unchanged; graphics counters remain zero. |
| P3P is 100% viable for static recompilation | `[INFERRED]` | Clean relocation handling + entry point execution milestone | Bootstrap and entry point succeed; viability of remaining complex subsystems (VFPU, overlays, indirect jumps) requires incremental verification. |
| A new PSP thread starts with VFPU source/target prefixes `0xE4` and destination prefix 0 | `[VERIFIED]` | pspautotests `cpu/vfpu/{callout,convert_scaled,minmax}.expected` match exactly only with this initial state (`tests/autotest_baseline.txt`, 2026-10-08) | Before: all-zero `vfpu_ctrl`, every lane read X on a thread's first prefixed VFPU op. |
| Russian fan translation is 100% asset-only with no EBOOT patches | `[WRONG]`: v0.8.3 ships an EBOOT xdelta patch for the menu text (#80) | Community packaging analysis | While scripts (`.bmd`) and fonts are asset-level, potential EBOOT localization patches (character spacing, glyph width) need empirical testing. |
| The PSP game exists only in Japanese and English | `[WRONG]`: an official Korean release exists, UCKS-45140 (2010) | Korean press and a Korean-version mod (`docs/P3P_RESEARCH.md` section 1) | Out of scope (AGENTS.md §8); fan translations of ULUS-10512 are listed in `P3P_RESEARCH.md` section 6.4. |
| The Russian translation is by The Miracle / DniweTamp | `[WRONG]` | GameBanana 449730 and RGdb RUS-06235 name Kotone Team; DniweTamp made the mod menu (`docs/REPOSITORIES.md`) | Corrected in `P3P_RESEARCH.md` section 1 (2026-12-12). |

---

## 2. PSP Architecture & Emulation

| Claim | Status | Primary Source / Citation | Notes |
| :--- | :--- | :--- | :--- |
| Standard PSP has 32 MiB User RAM + 2 MiB VRAM + 16 KiB Scratchpad | `[VERIFIED]` | `recomp/PSPRecomp/src/guest_memory.cpp:74-76`, `references/ppsspp/Core/MemMap.h:20` | Fixed physical layout; no TLB page walking. |
| PSP CPU Allegrex is MIPS32r2 with VFPU coprocessor | `[VERIFIED]` | `psp/vfpu-docs/README.md`, `references/ppsspp/Core/MIPS/` | VFPU instructions use custom opcodes and prefix registers. |
| Yakumo successfully statically recompiled all 355 MHP3rd HD overlays | `[VERIFIED]` | `recomp/Yakumo/README.ru.md:49`, `recomp/Yakumo/AGENTS.md:7` | Proves viability of large-scale PSP static recompilation. |
| sal063 static recompiler utilizes pure C runtime (`src/rt/`) | `[VERIFIED]` | `recomp/PSP-recompilation-project/src/rt/recomp.c` | Lightweight runtime reference without heavy C++ dependencies. |

---

## 3. Nintendo 3DS Hardware & Platform

| Claim | Status | Primary Source / Citation | Notes |
| :--- | :--- | :--- | :--- |
| New 3DS CPU clock boost to 804 MHz enabled via `osSetSpeedupEnable(true)` | `[VERIFIED]` | `3ds/libctru/include/3ds/os.h:58` | Triples CPU frequency and enables L2 cache. |
| New 3DS exposes Core 2 to user applications via `APT_SetAppCpuTimeLimit` | `[WRONG]` | `3ds/libctru/libctru/include/3ds/thread.h` (`threadCreate` notes) | `APT_SetAppCpuTimeLimit` allows one thread on Core 1 (system core). Core 2 needs exheader kernel flag `0x2000` or the BASE memory region. The runtime uses no second core yet. |
| Core 2 is usable by the `.3dsx` under the Homebrew Launcher | `[VERIFIED]` | New 2DS XL, build 7eabbb8 (2026-10-11): start probe `core2 ok, parallel x1.98`; DaedalusX64-3DS also creates a Core 2 thread (`Source/SysCTR/HLEAudio/AudioPluginCTR.cpp`) | `platform/3ds/main.cpp` `probe_cores`; `docs/CURRENT_STATE.md`, "Hardware: GE on core 2". |
| Multi-threaded worker thread affinity (Core 0 vs Core 2) yields performance gain | `[VERIFIED]` | New 2DS XL, 0.3.0 build 7eabbb8: battle 16-25 fps (0.2.7: 5-7.5 fps), the game's thread waits for the worker 0.0-4.3 % of the time | GE back end (not list parsing) on Core 2. Audio on Core 2 not tested yet. |
| New 3DS has 256 MB FCRAM with 124 MB application mode | `[VERIFIED]` | `3ds/libctru/include/3ds/os.h:40` | Ample headroom for 34 MB guest arena and recompiled code. |
| PICA200 texture sampling requires Morton 8x8 tiled layout | `[VERIFIED]` | `3ds/citro3d/source/texture.c:12`, `references/DaedalusX64-3DS/Source/SysCTR/Graphics/NativeTextureCTR.cpp:115` | Native GPU sampler layout requirement. |
| Optimal texture conversion pipeline (CPU swizzle vs C3D display transfer) | `[UNVERIFIED]` | Needs citro3d benchmark | Must profile texture cache overhead vs GPU display transfer on real hardware. |
| 3DS DSP (`ndsp`) supports 24 hardware-mixed audio channels | `[VERIFIED]` | `3ds/libctru/include/3ds/ndsp/ndsp.h:18` | Hardware mixing for music and sound effects. |
| Recompiled P3P code will fit in New 3DS memory | `[VERIFIED]` | Hardware run, `CURRENT_STATE.md` (2026-10-02) | `.3dsx` on a New 3DS: APPLICATION region 126,976 KiB, heap 71,220 KiB with 60,284 KiB in use (about 10.7 MiB free). |
| Recompiled P3P will run at 90-100% native speed on New 3DS | `[WRONG]` | Hardware and Azahar reports, `CURRENT_STATE.md` | Measured: about 90 % of real time in the field, 18-25 % (hardware, 0.2.7) and 33 % (Azahar, 0.2.8) in the first battle. |
| P3P keeps its 30 fps with sound in the field and the first battle on a New 3DS | `[VERIFIED]` | New 2DS XL, build beaf186 (2026-12-11): 30.0 game frames/s, 99-100 % of real time, main CPU busy 53-73 %; `CURRENT_STATE.md` | One drop to 29 fps in battle; later dungeons and large battles not measured. |
| PICA200 can maintain 30 FPS for Tartarus 3D dungeons | `[UNVERIFIED]` | Needs citro3d benchmark | Working hypothesis based on geometry complexity vs DaedalusX64-3DS. |

Run logs (`logs/`, written by `tools/run_p3p_trace.sh`) and generated AOT code (`build/generated/`) are not tracked: the logs and evidence cited above are local artifacts of those runs, and generated code is rebuilt from the user's EBOOT.

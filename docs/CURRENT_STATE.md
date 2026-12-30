# P3P3DS current execution state

## Release 0.5.1 prepared (#326, 2026-12-30)

- `platform/pc/builder/builder.rc` goes to 0.5.1. Contents: the Spanish images and texture pack fixes (#321), the launcher in Spanish (#324) with an About tab (#327), packages without debug data (#295), a safer transfer over Wi-Fi (#299). The runtime and the generated code are those of 0.5.0.
- Next: the tag `v0.5.1` on `master`, set when the maintainer says so.

## Launcher in Spanish (#324, 2026-12-30)

- `Texts.es.resx` has all 175 texts, in neutral Spanish. The launcher finds the language by itself and starts in it on a Spanish system.
- [VERIFIED] `tests/launcher` checks the Spanish keys and placeholders, and that every action of every tab is in sight at 1200x720, 900x590 and 1600x900. The pages at 900x590 were also looked at.
- [UNVERIFIED] The wording: no Spanish speaker has read it yet.

## Launcher: a refused rename over Wi-Fi keeps the old file (#299, 2026-12-30)

- A sent file replaced the old one by deleting it first, so a refused rename or a lost connection left the console without either. The old file is now renamed to `<name>.replaced` and deleted only after the new one is in place. A refusal puts it back at once; after a lost connection the next transfer does, before it looks at the images. The runtime does not take such a file for an image or a mod.
- [VERIFIED] `tests/launcher` with the ftpd stand-in: each rename refused, the way back refused too, the connection cut between the steps, only the reply lost, the old file not deletable. The old content survives each failure and the next try leaves only the new file.
- [UNVERIFIED] On a console: no failure was provoked there.

## Launcher: author and licence (#327, 2026-12-30)

- Settings has a third tab, *About*: version, copyright, GPL without warranty, credit for PSPRecomp, and buttons for the source code and the `licenses/` folder. The copyright line comes from `P3P3DS.Launcher.csproj`, so the year is changed there.
- [VERIFIED] `tests/launcher` finds the author, the licence and the version on that tab in all three languages and three window sizes.

## Input files of the Spanish translation (#321, 2026-12-30)

- `p3p-texpack` reads a line of `textures.ini` that is not UTF-8 as Latin-1, and skips a line without a key or `=`, naming it. Both used to refuse the whole pack. [VERIFIED] PPSSPP skips such lines too (`ParseLine`, `Common/Data/Format/IniFile.cpp`). NUL bytes, broken section headers and mip lists are still errors.
- The Builder and `tools/prepare_game.py` accept an `EBOOT.BIN` that is already a plain ELF. The SHA-256 check stays, so an image with a changed executable is still refused. [VERIFIED] A synthetic image with the decrypted `ULUS-10512` executable as `EBOOT.BIN` passes in both, one with another ELF fails with its hash, and the retail image gives the same ELF as before.
- `translations.hpp` also lists complete translated images, known by the SHA-256 of their executable: Spanish 1.4 DUB and UNDUB. The Builder names the image in its log, builds it without a package and refuses a second translation on top of it.
- [VERIFIED] Both images have a plain ELF as `EBOOT.BIN` that differs from the original only in `.rodata` and `.data`. DUB and UNDUB executables differ in 26 bytes of text. After the DUB build the UNDUB one compiled 1 of 238 units.
- [VERIFIED] PC runner, both images: a new game to vblank 14,000 (menus, intro, first dialogue) and a save of 4/9 to vblank 32,000 are in Spanish, without late or clipped audio.
- [VERIFIED] Azahar, DUB build, played with `tools/live_play.py` from the 4/9 save: dormitory, Dark Hour, the Evoker scene (`btl@19030`, `btlend@23121`), the battle with commands (`btl@25167`, `btlend@28074`), level up and the Velvet Room at vblank 29,593. Text is in Spanish, the game ran at 30 fps without a fault. Sound was off there (no DSP firmware, 0xd880a7fa).
- [UNVERIFIED] The UNDUB build in Azahar, either build on a console, and the Spanish HD texture pack, which was not available.
- In this save quick travel (`SQUARE`) only answers that the heroine is too tired: a route has to move the cursor to the stairs, the room and the bed.

## 0.5.0 on the New 2DS XL (#316, 2026-12-30)

- The maintainer reports that 0.5.0 runs stably with sound on the New 2DS XL; only the opening movie does not play (#19, #218). No log or new frame-rate measurement came with the report: the numbers in the README are from 0.4.0.

## Release 0.5.0 prepared (#293, 2026-12-25)

- The next release is 0.5.0; 0.4.2 in the entries below was never published. `platform/pc/builder/builder.rc` is the only place with the number: the Builder, the launcher and `release.yml` read it there.
- [VERIFIED] `tests/test_release_files.py` finds the release text of 0.5.0; the launcher and the Builder built from this commit name 0.5.0.
- Next: the dry run of `release.yml` on `master`, then the tag.

## Launcher: second review (#291, 2026-12-25)

- **SD card.** *Copy to SD card* compared only an `.iso` of the same name, so an image under another name got a second one beside it, and the console starts whichever it finds first (`platform/3ds/main.cpp`, `find_iso`). The card is now treated like the console over Wi-Fi: the same image under any name stays, another one is replaced where it is, with permission.
- **Wi-Fi.** Cancel between the deletion of the old file and the rename of the new one left the console with neither. These steps now finish before the task stops.
- **Window.** Escape in an open list left the page; a tab opened from the keyboard lost the focus; a language change emptied the source fields of Mods and Saves.
- [VERIFIED] `tests/launcher` covers each of the five and fails when that fix alone is taken out.

## Launcher: choose a finished build (#291, 2026-12-25)

- *Copy to SD card* and *Send over Wi-Fi* take a finished `.3dsx` and the ISO on their own tabs. Empty means the last build made here, and a new build goes back to that. A chosen file is only read, never the output of a build.
- Sending keeps the image that is on the console: always with the new checkbox or without an ISO here, otherwise when an `.iso` of the same size is there under any name. The console starts the first `.iso` it finds, so another image replaces the one there (with permission) instead of lying beside it.
- [VERIFIED] `tests/launcher`: the chosen file reaches the card and the FTP stand-in, the build output stays as it was, a missing file is refused, both tabs fit 900x590 in both languages.

## Launcher redesign and icon (#289, 2026-12-25)

- The Build page was taller than its window: at 1200x720 none of its action buttons was in sight. Build, Mods, Saves and Settings are now split into tabs, and the actions of a page sit in a dock below the scrolled area. While a task runs the dock shows its progress and Cancel instead.
- A page that is still longer (installed mods, release notes) has a permanent scroll bar and a "More below" button that leaves at the end.
- The language can be changed from a button on the title screen and under the navigation, not only in Settings; the open page and tab stay.
- The selection bar of the title menu stood aside by its distance from the top (49 px on the first row, 116 px on the last): one animated transform held both the slide and the lean. They are two elements now, and the test follows the bar through its animation.
- New palette in `Look.cs` and in the title scene. `platform/pc/launcher/icon.svg` is an original drawing; `make_icon.py` makes the `.ico`, `.png` and `.icns` that the window, the executable and `package.py` use.
- [VERIFIED] `tests/launcher`: in both languages at 1200x720, 900x590 and 1600x900 every visible button of every tab lies inside the window and no form needs scrolling; the "More below" button reaches the end of long release notes.
- The unpacked Windows portable zip shows `P3P3DS.Launcher.exe`, `licenses/` and `current/`. Velopack's `Update.exe`, `.portable` and `packages/` are hidden; the Builder with `sdk/` and `tools/` is in `current/builder/`.
- [VERIFIED] Unpacked by Explorer the two files stay hidden. A hidden `Update.exe` is silently not replaced by an update, so the launcher shows it for the time of the download: `tests/launcher/update_e2e.py` updates 0.4.2 to 0.4.3 and checks that it was replaced and is hidden again.
- [UNVERIFIED] The icon in the Linux and macOS packages: only the Windows package was built.

## Defects found in a code review (#279-#287, 2026-12-25)

- **ThreadMan (#279).** Deleting a callback before its owner ran left the owner ready without a callback: a CB wait returned early, the thread stayed queued on the semaphore or event flag, and the next signal could loop forever. The owner now goes back into its wait.
- **IoFileMgr (#280).** `sceIoCloseAsync` returns ASYNC_BUSY while another thread's `sceIoRead` is on the host worker, as `sceIoClose` did. Seeks stay allowed: uOFW `do_lseek` reports ASYNC_BUSY only for an async operation, and the running read keeps the position it was issued with.
- **sceMpeg (#281, #282).** The data of an unregistered stream is dropped with the ring buffer packets that carried it; registered later, the stream starts at its next access unit. `sceMpegRegistStream` takes the first free handle and changes only the channel of its own stream type.
- **GE callbacks (#283).** Each nested handler saves the guest stack window for itself, and a list whose callback was unregistered completes without a call.
- **Saves (#284).** A delete that the host refuses returns 0x80110345, a load into an invalid buffer 0x80110308, and Sizes counts only regular files.
- **ISO reader (#285).** Directories outside the image are an error, names outside their record end the directory, and a directory is read once, so a cycle ends.
- **New 3DS renderer (#286).** Texture lifetime counts submitted GPU frames instead of presents, which also count when they submit nothing. The framebuffer texture for CPU pictures follows the same rule. The wrong picture was never seen; the change is checked by a host test of the rule and by the devkitARM build.
- **Texture packs (#287).** All palettes of a texture address share one maxSeenV entry, so the table no longer grows and slows down with each new palette.
- [VERIFIED] CTest 62/62 (5 skipped: files not present). The new tests of #279, #280, #283, #284 and #285 fail against the old core library.
- [VERIFIED] 20M replay, two runs: events `0c5ecefef9e5c46c...` and WAV `ac9ddd172ca7a9f3...`, both equal to the build before the changes. `--verify-bootstrap` passes.
- [VERIFIED] `test_mpeg` equals all 2,905 lines of pspautotests `basic.expected` at dd206dc24a. Upstream recorded that file again on 2026-10-10 (d66aeaeec6): 180 lines differ from it, before and after this change. Each is the output pointer of a `sceMpegGetAtracAu` without data (0x00040800 there, 0 here).

## VFPU reciprocals, roots and arcsine as on the PSP (#264, 2026-12-25)

- Both engines computed `vrcp`, `vrsq`, `vsqrt`, `vasin` and `vnrcp` with host floats. The PSP keeps 22 significand bits, treats subnormals as zero and returns 7F800001 / FF800001 for invalid operands. `psprecomp/vfpu_arith.hpp` follows rules fitted to a PSP's own results; it contains no PPSSPP code or table.
- [VERIFIED] Bit-equal rows of the 368 in pspautotests `cpu/vfpu/exact.expected`:

| | `vrcp` | `vnrcp` | `vrsq` | `vsqrt` | `vasin` |
|---|---|---|---|---|---|
| before | 64 | | 69 | 45 | 9 |
| after | 361 | 361 | 335 | 366 | 283 |

- [VERIFIED] The remaining rows are one step (2^-21 relative at most) off; `vasin` near 1 is up to 2.2e-4 off. CTest `p3p_vfpu_arith` keeps these floors. All rows would need PPSSPP's correction tables, which is a separate maintainer decision (AGENTS.md section 5).
- [VERIFIED] 20M replay: events and WAV unchanged. First-battle route, 95M dispatches, two runs: identical events, WAV and 385 frames. Against the old arithmetic the WAV and the stop PC are the same and 64 of the 385 frames differ, in at most 0.12 % of a frame's colour bytes by more than 8.
- [VERIFIED] pspautotests on the interpreter: 67 programs, none worse; `exact` differs in 347 lines instead of 366 and `prefix_sat` in 137 instead of 159. `vector` found one mistake of the first version: 1/0.1 is exactly 10 on the PSP, although the exact quotient of the floats is just below it. That value is now a case of its own.
- [VERIFIED] First battle in Azahar, last 36 s of the route: 14.03 ms of game code per vblank, core 2 busy 66.7 %, `btl@12635`, `btlend@16725`; the same route gave 14.05 ms and 66.6 % before this branch.

## Builder: compile jobs by measured memory (#47, 2026-12-25)

- [VERIFIED] Clean Builder runs from a release package (Windows 11, i5-12400F, 12 threads, idle, 238 units, devkitARM GCC 16.1):

| jobs | total | largest compiler | all compilers together |
|---|---|---|---|
| 6 | 291 s | 559 MiB | 2,567 MiB |
| 8 | 250 s | 562 MiB | 3,316 MiB |
| 12 (automatic, with the Russian translation) | 235 s | 574 MiB | 5,022 MiB |

- The `.3dsx` files of the 6 and 8 job runs are identical. The working sets are sampled every 1.5 s or more, so short peaks can be missed.
- The Builder allowed 550 MiB for each compiler, although together they take about 420 MiB each. It now allows 450 MiB each and 150 MiB for the largest: 7 jobs instead of 6 with 5 GiB free. A PC with 8 GiB free or more was limited by its 12 threads before too.
- #47 is closed with this: a changed language or launcher version takes 4 to 24 s since #270, a precompiled header does not help, and what is left of a first build is compiling the game's code once.

## Mods, translations and the launcher (#271, #272, #274, #275, #23, #180, 2026-12-25)

- **Several mods at once (#274).** Each installed mod or translation keeps its own files in `mods/packages/<id>/`; `mods/bind/` is built from all of them in order, the last one on top, and `bind/packages.txt` records the order. The launcher's Mods page and `--list-mods` / `--arrange-mods <ids|none>` show, reorder and remove them.
- [VERIFIED] Real game, Russian 0.8.3 and a test mod that changes one more file of `data/battle/battle_pack.bin`: the container holds the translation's files and the mod's, and nothing else in it differs from the translation alone. [UNVERIFIED] A published third-party mod; none was available here.
- **Textures inside `.spr` (#23, #180).** `p3p-cpk bind` replaces a `.tmx` inside a sprite file when it has the size of the game's texture. [VERIFIED] Russian 0.8.3: 0 files unresolved, 70 before. All 70 textures in the 17 rebuilt containers equal the package's and every other byte range equals the earlier result. A texture of another size is still listed as unresolved.
- **Russian 0.8.3 end to end (#180, #23).** [VERIFIED] PC runner generated from the patched EBOOT, with the installed `mods` folder: two runs to vblank 12,500 of the first-battle route give identical events, WAV and 103 frames; the title, menus, places and dialogue are Russian. [VERIFIED] Azahar, `.3dsx` and `mods` from the release Builder: the route goes from the title through the Dark Hour dialogue into the first battle (`btl@12782`), 30 fps, 99 % of real time. The run ends at vblank 16,900, before the battle does.
- **Send to the console (#272)** also sends `mods/bind`, `mod*.cpk` and `textures` of the chosen card folder. A folder goes under a temporary name, continues after a lost connection and is renamed at the end; one that P3P3DS did not send is replaced only after a question and kept as `.old`. [VERIFIED] Headless launcher tests with an FTP server.
- **Language card (#271).** The choice survives a Builder that does not start, the reason is shown, and a translation that left the catalog is named.
- **Reuse of compiled objects (#275).** CTest `p3p_pipeline_compile` runs the real compile step with a stand-in compiler: what must rebuild an object does, and nothing else does. Removing any of the eight parts of the stamp makes it fail.

## GE calls that P3P never makes (#11, 2026-12-25)

- [VERIFIED] Disassembly of `ULUS-10512`: the libgu wrappers of `sceGeBreak`, `sceGeContinue` and the SIGNAL commands have no caller and no pointer to them. The only caller of `sceGuSendList` (0x08B14420) passes 0, the tail of the queue, so `sceGeListEnQueueHead` is not reached.
- [VERIFIED] The FINISH handler (0x08B63B50, which calls 0x08B14300) stores a time and increments a counter; it does not depend on running at the exact PSP time.
- `sceGeListEnQueueHead` and SIGNAL behaviour 3 (pause) used to continue with a wrong order. They now stop the run and name the call, like Break and Continue did. #11 is closed on this evidence; a mod that uses them would report it.

## Changing the game language takes 23 s instead of 380 s (#47, 2026-12-24)

- The Builder stamped every object with the hash of the whole executable, the generator and the package version, so another language or launcher version compiled all 238 files again. An object now depends on its own source, the headers and the flags.
- [VERIFIED] Russian 0.8.3 changes 15 of the 237 generated units. `--jobs 5`: first build 380 s; to the original language 23 s (15 files compiled) and back 24 s; the same build again 4 s. The `.3dsx` files equal those of a full build in both directions (SHA-256 a41bb3c3... and a6603cec...).
- [VERIFIED] The first battle in Azahar with this branch: 30 fps, core 2 busy 71.46 % in the last 36 s (71.54 % before), `btl@12638`, `btlend@16726`.
- Not covered by CTest: the check needs devkitPro and the game.

## GE SIGNAL handlers (#11, 2026-12-24)

- P3P registers a SIGNAL handler (0x08B63AD0, next to its FINISH handler 0x08B63B50) that the runtime never called. SIGNAL behaviours 1 (suspend) and 2 (continue) now call it with the signal's value, the cookie and the list address after END, as uOFW `src/kd/ge/ge.c` `_sceGeListInterrupt` does for SDK versions above 0x02000010. With the lists on core 2 it runs on the game's thread in list order, like the FINISH handler.
- [VERIFIED] `test_hle_graphics` checks values, addresses and order with and without the worker. The 20M-dispatch replay is unchanged: the game sends no SIGNAL there (0 `ge_signal` events), so the effect on P3P is [UNVERIFIED].
- Still open in #11: behaviour 3 (pause) with `sceGeContinue`; callbacks run later than on the PSP when the lists are on core 2. pspautotests `gpu/signals` cannot check this yet: `p3p_autotest` interprets the program, and GE callbacks need recompiled code.

## PC replay 29 % faster (#49, 2026-12-24)

- [VERIFIED] 20M-dispatch run with event dump and WAV, idle Windows host: 42.4, 42.5 and 43.6 s before; 32.5, 32.7 and 31.7 s after the renderer and event changes; 30.5 and 29.6 s with the loads as well. Events (0c5ecefe...) and WAV (ac9ddd17...) are unchanged.
- [VERIFIED] The ntdll share the issue asked about was the heap: every event built its strings and map before the limit of its type was checked. Of 3,995,529 `hle_hit` events 20,000 are kept; the rest are now only counted. ntdll fell from 7.7 to 0.4 % of the samples.
- Software renderer: registers decoded once per draw, one address translation per draw instead of two per pixel, the depth test before texturing. `GuestMemory::load16/load32` translate the address once instead of once per byte.
- [VERIFIED] Frames byte-identical to the build before: 20M run (71 frames), and the 4/9 route: the rooms before the battle (609), the battle with its models (vblanks 25,500-27,500) and the Velvet Room scene after it.
- [WRONG] A precompiled header shortens the game build (#47). It saves 0.4-1.3 s on a unit compiled alone and gives identical objects, but with 7 compilers in parallel 48 units took 44.3 and 46.4 s without it and 43.6 and 47.8 s with it.

## Game language in the launcher and Builder (#180, 2026-12-23)

- The Build page has a game language: the original or a fan translation from the Builder's catalog (`profiles/p3p/config/translations.hpp`, one entry per examined package; all are equal, none is shipped or downloaded). The user picks the unpacked package. The Builder checks the patch's SHA-256, patches the decrypted EBOOT before the code is generated, checks the result's SHA-256, builds, and installs the files into `mods/bind` through `p3p-cpk bind`.
- A bad package or an occupied destination is reported before the long part. `bind/translation.txt` names the installed translation: a rebuild replaces its own files, never another mod's without permission. After a return to the original the page says that translated files are still on the card.
- The launcher also translates the Builder's steps and the errors a user can fix, shows long times in minutes, and opens file dialogs where the field points.
- [VERIFIED] Russian 0.8.3 with the real game, release layout, `--jobs 5` beside other work: 472 s; EBOOT SHA-256 4b93309f..., the value of #80; 1,369 files from 183 containers, 70 unresolved as with `--install-mod`.
- [VERIFIED] Azahar, 4/9 evening save, two runs of that build to about vblank 4,200: menus, place names, the date and dialogue are in Russian. The runs were stopped there by a time limit and only 2 of 22 frames are byte-identical, so this shows the text, not determinism.
- [VERIFIED] CTest `p3p_translation` (package search, hashes, marker), `p3p_builder_progress_json` (list, half of the options) and the headless launcher tests (choice, arguments, older Builder, leftover files).
- [UNVERIFIED] Spanish and the whole-ISO xdelta of the Portuguese package, which were not available to examine. **Send to the console** copies the game but not the translated files.

## Vertex cache size is not the limit of heavy scenes (#179, 2026-12-23)

- Question: floor 25 draws about 2.3 times as much as the first battle, whose sources nearly fill the 2 MiB vertex cache. Would a larger cache help?
- [WRONG] A fuller cache slows core 2 noticeably. Azahar, first-battle route, builds that differ only in the budget: 1, 2 and 8 MiB give core 2 busy 71.69, 71.54 and 71.59 % in the last 36 s of the battle, although 1 MiB refuses 18k sources and its hit rate in the last 10 s of the run falls from 97 to 75 %. The budget stays at 2 MiB.
- Azahar does not model the memory delays of repeated unpacking.
- #179 still needs the player's save or another route to a deep floor, measured with profiling on.

## Local memory view in direct functions (#211, part of #148, 2026-12-20)

- Direct functions of `--no-transfer-records` builds (New 3DS, Builder, PC production) read guest memory through a local copy of the memory view. Through the reference, GCC loaded the RAM pointer and limits again after each guest store. Guest registers stay in the context, so error reports do not change.
- [VERIFIED] 2,604 strict leaves compiled alone for ARM: text 11 % smaller and 31 % fewer memory instructions at `-Os`, 8 % and 27 % at `-O2`. The mean stack frame grows from 10.5 to 15.3 bytes at `-Os`, the largest from 32 to 48.
- [VERIFIED] 120,326 direct calls give identical results before and after. Guest register and FPR locals (S1 of #148) made the same code 16-19 % larger and were dropped. [Method and results](VERIFICATION.md#local-memory-view-in-direct-functions-211-2026-12-20).
- [VERIFIED] First battle on the PC: same WAV and stop PC, no measurable speedup (12 pairs, mean +0.55 %, range -4.91 % to +8.16 %). New 3DS ELF text: 250,328 bytes less (-0.8 %).
- [VERIFIED] First battle in Azahar, two runs per build: CPU time 13.86 ms per vblank before, 13.79 ms after (-0.5 %). Both builds hold full speed at 30 fps, so the player sees no difference there.
- Recommendation: keep the change for its smaller code and stop #148 before S2 (#212). Neither the PC nor Azahar shows a speedup worth the larger rewrite. A New 3DS has caches and memory delays that these runs may not reproduce; a clear gain there would reopen the question.

## Live step mode for 3DS autotest routes (#268, 2026-12-20)

- [VERIFIED] The first-battle route made before #218 does not reach the battle on the 3DS any more. The opening movie is always skipped, the title screen comes about 7,000 vblanks earlier, and the taps pick "Save" at the sign-in sheet. Frame dumps in Azahar show the dorm lounge to the end, and the report has no `btl@` mark.
- `sdmc:/p3p3ds/autotest/live/` turns on the live mode (`platform/3ds/main.cpp`): the app plays one piece of a route, pauses, writes the top screen and its state, and waits for the next piece. `tools/live_play.py` starts a portable Azahar, sends the pieces and saves the route; it works on the command line and as an MCP server that is off by default (`docs/3DS_PLATFORM.md` section 10).
- [VERIFIED] Azahar, 4/9 evening save: played from the title screen to the end of the first battle (`btl@12565`, `btlend@16634`). The saved route replayed on two builds without the live mode, two runs each: all four reached and finished the battle (`btl@` 12576 to 12581, `btlend@` 16665 to 16673).
- The replays are close, not identical: the battle starts up to 5 vblanks apart and the runs draw 806,196 to 807,809 times.
- CTest `p3p_live_play` runs the tool against a simulated app.

## Subnormals and NaN operands on the New 3DS (#258, part of #12, 2026-12-19)

- [VERIFIED] Azahar, `experiments/fpscr-probe`: with libctru's FPSCR (flush-to-zero, default NaN) `mul.s` 00800000 * 0.5 gives 0, and `sqrt.s` ffc00000 and `add.s` 7f800001 + 1 give 7fc00000. The PSP gives 00400000, ffc00000 and 7fc00001 (pspautotests `cpu/fpu/roundmode.expected`). With both modes off Azahar gives the PSP's bits. The PC runner already does.
- [VERIFIED] The generated code never writes FCR31, so on these paths the game does not ask for flush-to-zero itself.
- [VERIFIED] PC, traps on invalid, subnormal, divide-by-zero and underflow, first-battle route to vblank 32,000 (4/9 save): two places in the guest code raise them, and nothing in the runtime does on the game's thread.
  - Quaternion interpolation, before 0x08B57494: 1/0 and then 0 * inf, 36,696 times. The branch at 0x08B57494 is taken for such a small angle and the result is not used.
  - `mul.s` at 0x08ACFB1C: 34 times, operand 00000208 * 0.5. The PC stores 00000104, the New 3DS stores 0. [INFERRED] An integer in a field the loop scales as a float.
- [VERIFIED] The same route with the PC in flush-to-zero and subnormals-are-zero mode gives the same events (SHA-256 e493b6ae...), WAV and 54 frames; so does the 20M-dispatch run without input (0c5ecefe...). The new-game route to vblank 34,000 and the 20M-dispatch run set none of these flags (checked on the game's thread; a subnormal and a 0/0 made at startup stay visible to the end).
- Decision: the FPSCR stays as libctru sets it. The measured routes gain nothing from a change. [UNVERIFIED] On hardware the VFP11 may need support code for subnormals and NaN operands without these modes, and it is not known whether the 3DS kernel has any; Azahar cannot show this. Reopen the question if a scene depends on such a value.
- [UNVERIFIED] Scenes after the first battle.

## VFPU sine and cosine with PSP bits (#257, part of #12, 2026-12-19)

- `vsin`, `vcos`, `vnsin` and `vrot` used the host `sinf`/`cosf`. The interpreter, the generated code and the native leaves of the game's own sine and cosine (`profiles/p3p/config/p3p_native_trig.hpp`) now share `recomp/PSPRecomp/include/psprecomp/vfpu_trig.hpp`. It is integer code from PPSSPP f92340c (GPL-2.0-or-later; maintainer decision in `AGENTS.md` section 5).
- [VERIFIED] All 368 inputs of pspautotests `cpu/vfpu/exact.expected` give the PSP's bits for `vsin`, `vcos` and `vnsin`. Before, 12, 104 and 12 did. `tests/test_vfpu_trig.cpp` keeps 92 of these rows and three `vrot` results in the repository, and reads the whole transcript where `references/pspautotests` is present.
- [VERIFIED] PC microbenchmark, best of 15: `vfpu_sin` 4.47 ns against 5.52 ns for `sinf`, `vfpu_cos` 3.98 ns against 6.00 ns.
- [VERIFIED] With the game, GCC Release build: CTest passed 57, skipping `p3p_builder_update_notice`; all 1200 differential cases passed; `--verify-bootstrap` printed `Stable bootstrap: PASS`.
- [VERIFIED] pspautotests: `vrot` matches exactly (356 differing lines before) and `prefix_sat` differs in 159 lines instead of 174, with no regressions in 67 programs. `exact` stays at 366 differing lines: its sine and cosine columns all match, but every line also prints functions that are still approximate (`vrcp`, `vrsq`, `vsqrt`, `vasin`, `vexp2`, `vrexp2`, `vlog2`, `vnrcp`).
- [VERIFIED] Three 20M-dispatch runs were identical and stopped at 0x08B7FD44, as before. The events SHA-256 is now 0c5ecefef9e5c46cd5441d2222d85d1bc7f2c5a2fc4ea2feea72bab20690335e (af75b73a... before); the WAV is unchanged (ac9ddd17...). Frame 3600 shows the title screen. [INFERRED] The events differ because guest sine and cosine results do; the old and new dumps were not compared event by event.
- Next: #258.

## NaN results of the scalar FPU (#256, #259, part of #12, 2026-12-19)

- [VERIFIED] At d0c80e9 the PC gave `ffc00000` for 0/0, inf/inf, inf - inf and the square root of a negative number. The PSP gives `7fc00000` (pspautotests `cpu/fpu/fpu_nan.expected`, `roundmode.expected`). The interpreter and the generated code now share `AllegrexContext::fpu_add`, `fpu_sub`, `fpu_mul`, `fpu_div` and `fpu_sqrt`. A NaN operand keeps its sign and payload, the first one if both are NaN. This also removes the dependence of `mul.s` on the operand order the compiler picks.
- [VERIFIED] `fpu_nan` matches exactly (4 differing lines before) and `roundmode` differs in 42 lines instead of 51, with no regressions in 67 programs. The rest of `roundmode` is the rounding mode of FCR31, which the arithmetic ignores.
- [VERIFIED] PSPRecomp tests cover these values and nonzero VDOT.P and VDOT.T results. They fail with the host's NaN and with a VDOT that drops the last lane. Release CTest passed 56, skipping `p3p_builder_update_notice`; all 1200 differential cases passed.
- [VERIFIED] Of 237 regenerated units 195 changed, only in the 20,840 ADD.S, SUB.S, DIV.S and SQRT.S expansions. Three 20M-dispatch runs matched d0c80e9 at 0x08B7FD44 (events SHA-256 af75b73ac9a8c50840ae1e0dd5f755d970b0495053ebdcd2ad77c695e15fd5ed, WAV ac9ddd172ca7a9f34024bbe0ca62455430ee9dcda8bc5b51f1177fb6e4f9dc20).
- [VERIFIED] Cost: the ARM build compiles each helper to the single VFP instruction, without a check. On the PC three alternating pairs of these runs took 42.9-45.8 s before and 45.8-47.5 s after (medians 45.2 and 46.5 s); the difference is within the spread of one binary.
- Next: #257 (`vsin`, `vcos`, `vrot`) and #258 remain of #12.

## Texture pack INI values (#56, 2026-12-19)

- [VERIFIED] At ee1e96c, `inspect` refused `hash = xxh64  # comment` as an unsupported hash type, read `ignoreAddress = true  # comment` as false, and reported `ui.png # comment` as a missing file. The textures.ini that PPSSPP creates has such comments after its options (`references/ppsspp/GPU/Common/TextureReplacer.cpp`, the generated defaults). `tools/texpack/src/pack.rs::ini_value` now reads comments, `\#` and quotes as `Common/Data/Format/IniFile.cpp` describes.
- [VERIFIED] `reads_values_like_ppsspp` in `tools/texpack/tests/inspect.rs` failed on ee1e96c and passes now. Windows, Rust 1.98.0, `cargo test --locked`: 17 unit and 6 CLI tests; Clippy passed with warnings denied.
- [VERIFIED] Windows, GCC 16.1.0 Release build with the game: CTest passed 56, skipping `p3p_builder_update_notice`, with all three texpack tests and `p3p_builder_mod_tools`. `p3p_mpeg` and `p3p_autotest_baseline`, which failed for #249 and #250 in an MSVC build, pass here with the C++ code of ee1e96c.
- [UNVERIFIED] A published community pack: none is available locally, the packs tested are synthetic.

## Release: only the launcher, checked before publishing (#253, 2026-12-19)

- [VERIFIED] The publishing job took `dist/*`, but the package artifacts keep `<rid>/<version>/` (dry run 50519696194), so it would have handed folders to `gh`. It only ran for a tag, so no dry run showed it.
- `platform/pc/launcher/release_files.py` now checks the downloads of the three systems and the files named by each update feed (size, SHA-256), and collects them flat. The dry run does this too and leaves the result in its `release` artifact; only the last step, `gh release create`, needs a tag. CTest `p3p_release_files` covers the layout, missing and damaged files.
- `RELEASES-*` and `assets.*.json` are not published: Velopack 1.2.161 reads `releases.<channel>.json` (`src/lib-csharp/Sources/GitBase.cs`).
- The release text is the version's section of `docs/RELEASE_NOTES.md` with a table of downloads. README describes the launcher instead of the Builder.
- [UNVERIFIED] Publishing itself and self-update from GitHub: they need a real tag. 0.4.2 is not tagged.

## Texture pack prototype audit (#56, 2026-12-19)

- [VERIFIED] PR #250 review at 066f69ce. Two CLI cases in `tools/texpack/tests/inspect.rs` failed before the fix. Mappings after commented headers now appear in the report and NUL bytes in comments fail inspection. On Windows, `cargo test --locked --offline` passed 17 unit and 5 CLI tests, Clippy passed with warnings denied and all three texpack CTests passed. The existing Release build still failed `p3p_mpeg` and `p3p_autotest_baseline` with five other tests skipped.
- [VERIFIED] At b6758db1, `inspect` read only PNG headers and treated a pipe-separated mip list as one path. The CLI regressions in `tools/texpack/tests/inspect.rs` now cover mip lists, malformed INI, missing images and PNGs without IEND. The shared loader checks resolved paths against the pack root. A Windows junction to fixtures outside a synthetic pack returned exit code 1.
- [VERIFIED] Windows host, Rust 1.98.0, `cargo test --locked` passed 17 unit and 4 CLI tests. All 40 CLI encodes matched the checked-in raw tex3ds payloads (8 images × 5 formats). The two CTest pack builds and the C++ round trip passed. [UNVERIFIED] The Unix symlink test and fresh tex3ds generation await Linux CI for these changes.

## Launcher: light, student and headphones of the title scene (#251, 2026-12-19)

- One moon lights the scene: lit patches, shadows of the furniture, the student and the props, and the shading of the props come from the same rays (`platform/pc/launcher/Classroom.Props.cs`). The invented reflections and the dashes on the clouds are gone; frame faces turned away from the moon are dark.
- The headphones and the player are small shaded solids; the student is slimmer and drawn with curves.
- [VERIFIED] Windows headless tests; the screens were looked at. The scene layers take longer to build than before (76-82 ms in three runs against 16-50 ms), once per window size. [UNVERIFIED] The maintainer's opinion of the look.
- Headings were cut at the right end: an italic letter leans past its advance and the drawing stops at the reported bounds. They now report that room (`Look.Heading`), and a headless test compares the last lit column with a heading that has room to spare; it fails on the old code. The hint under the menu wraps instead of ending in dots in a small window.
- [VERIFIED] Cost of the title screen, JIT Release build on the maintainer's PC, one run each: 4.5 % of one core (0.38 % of the machine), 0.5 % GPU, 134 MB private with motion; 0.4 % of one core and no GPU with motion off. The motion now stops while the window is minimized: 0.0 % against 1.0 % of one core before. [UNVERIFIED] A weak or integrated GPU.

## Launcher: send the game to the console over FTP (#245, 2026-12-19)

- *Send to the console* (Build page) uploads `p3p3ds.3dsx` to `/3ds/`, and the ISO to `/p3p3ds/` when the console has none of that size, to ftpd on port 5000 (`platform/pc/launcher/Ftp.cs`). Files go to `<name>.partial`, the size is checked, then they are renamed. ftpd with a password is refused with a hint: the launcher stores no passwords.
- FBI's URL receiver takes a `.3dsx` but neither the ISO nor mods, so it waits for a `.cia` (#21).
- [VERIFIED] Windows headless tests against a stand-in server modelled on ftpd's source: first and repeated send, another image, cancel, short file, password, no answer.

## Launcher: release dry run (#243, 2026-12-19)

- [VERIFIED] `release.yml` by hand on `master` b2f600f (run 50519696194): the Windows, Linux (AppImage) and macOS (pkg, unsigned) launcher packages were built, with the Native AOT link on each; nothing was published.
- [UNVERIFIED] The packages on Linux and macOS machines, and the GitHub update feed: it needs a real tag.

## Launcher: installed mods (#242, 2026-12-19)

- The Mods page lists what the game loads from the card (`mods/bind`, `mods/mod*.cpk`, `textures`) with file count and size, and removes a part on the second click. Only these fixed names are deleted; `.old` backups stay (`platform/pc/launcher/Installed.cs`).
- A mod installed by the launcher keeps its name in `<part>.name` next to it. The name is not shown once the folder is newer than the file.
- [VERIFIED] Windows headless tests list and remove parts and refuse other names.

## Launcher: tasks can be cancelled and followed (#241, 2026-12-19)

- Every task has *Cancel* (it kills the Builder), and the pages stay open to read while it runs; the log page follows it. Only the title screen waits for the end.
- The Builder copies a mod or texture pack to `<target>.new` and renames it, so a killed install leaves the installed one untouched (`put_in_place`, `platform/pc/builder/mod_tools.cpp`).
- [VERIFIED] Windows headless tests run, follow and cancel a task; `tests/test_builder_mod_tools.py` covers the leftover of a killed install.

## Launcher: SD card copy (#240, 2026-12-19)

- The card is checked before the build, so a conflict no longer appears after it. An identical ISO is kept (same size and time, or equal bytes); a different one under the same name needs *Replace*; `p3p3ds.3dsx` is always replaced. The copy shows its progress (`Builder.NeedsImage`, `Builder.Install`).
- [VERIFIED] Windows headless tests (`tests/launcher/Program.cs`), Release JIT: kept, compared, conflicting, replaced and cancelled copies.

## mvd:STD probe merged, opening movie still skipped (#198, 2026-12-19)

- The probe `p3p_mvd_probe.3dsx` is a separate developer program; the game runtime does not use MVD. The opening movie stays skipped on the 3DS and no setting was added (#218, maintainer decision).
- [UNVERIFIED] The hardware run is still pending, so #198 stays open: `mvd:STD` access, picture accuracy and timing.

## VDOT signed zero and ROUND.W.S (#12, 2026-12-13)

- [VERIFIED] At dd30926, four negative-zero products yielded 0x00000000 in the interpreter and 0x80000000 in specialized AOT. The initial codegen call is rewritten to execute_vfpu_vdot_ct in codegen_main.cpp. Both paths now use vdot_sum in allegrex_context.hpp and return +0. [INFERRED] The sign agrees with the behaviour reference (PPSSPP vfpu_dot_reference). The local PSP transcripts lack this specific case.
- [VERIFIED] All 120 ROUND.W.S results in cpu/fpu/roundmode.expected match across four FCR31 modes after using round_ties_to_even in both helpers. Overall roundmode mismatches fell from 63 to 51. No regressions in 67 programs (tools/run_autotests.py). PSPRecomp tests cover signed zero, cancellation, ties, adjacent floats and saturation.
- [VERIFIED] The vector PRX stops before VDOT at unsupported opcode 0xD0438480. An isolated PC comparison using the first five vector.c inputs for both operands and lengths 2/3/4 matched 73 of 75 VDOT rows in vector.expected before and after. The two operand orders of (-4,-5) and (-0.1,1000) give -4999.600098 versus PSP -4999.599609. This nonzero precision difference remains separate from the signed-zero fix.
- [VERIFIED] Release CTest passed 53, skipping p3p_builder_update_notice. All 1200 differential cases passed. Bootstrap passed. Both 20M-dispatch runs stopped at 0x08B7FD44 and matched dd30926 (event SHA-256 af75b73ac9a8c50840ae1e0dd5f755d970b0495053ebdcd2ad77c695e15fd5ed, WAV ac9ddd172ca7a9f34024bbe0ca62455430ee9dcda8bc5b51f1177fb6e4f9dc20).

## Allegrex integer arithmetic (#12, 2026-12-13)

- [VERIFIED] At a518fbf, DIVU by zero disagreed with four lines in pspautotests cpu/cpu_alu/cpu_div.expected. The interpreter and both AOT divisor paths now use the short quotient for 16-bit dividends and leave the dividend in HI. The exact 0xFFFF/0x10000 boundary follows the behaviour reference (PPSSPP Core/MIPS/Interpreter.cpp, DIVU). The hardware transcript samples small and large values but omits that boundary.
- [VERIFIED] core/src/interpreter.cpp and PSPRecomp tools/codegen_main.cpp now use signed 32x32 products and unsigned 64-bit MADD/MSUB accumulation to avoid signed overflow. 17 cases passed in test_allegrex_integer and in a local four-function generated ELF fixture. Of 237 regenerated units, 66 changed. Normalizing only the three instruction expansions reproduced all original unit hashes.
- [VERIFIED] tools/run_autotests.py --update improved cpu_div to 56/56, cpu_alu stayed 83/83, no regressions across 67 programs. Release CTest passed 53 with p3p_builder_update_notice skipped. All 1200 differential cases passed. Bootstrap and two 20M-dispatch runs matched a518fbf at 0x08B7FD44 (events SHA-256 af75b73ac9a8c50840ae1e0dd5f755d970b0495053ebdcd2ad77c695e15fd5ed, WAV ac9ddd172ca7a9f34024bbe0ca62455430ee9dcda8bc5b51f1177fb6e4f9dc20).
- [UNVERIFIED] Remaining floating-point issues need separate hardware comparisons. Both VDOT paths now call execute_vfpu_vdot. ROUND.W.S currently uses floor(x + 0.5) in both conversion helpers. The earlier code review below predates these observations.

## Duplicate PRX libraries (#99, 2026-12-13)

- [VERIFIED] tests/test_guest_memory.cpp::duplicate_library_keeps_first_export failed five checks on 145bb89. The second load redirected the resident export before start. The local ISO test also found early binding. Both passed after moving binding to StartModule and checking library names before dispatch. See uOFW modulemgr.c (_PrologueModule, _StartModule) and loadcore.c (SCE_ERROR_KERNEL_LIBRARY_ALREADY_EXISTS). Weak export version replacement remains outside the observed profile.
- [VERIFIED] Thread 2 loaded libsuppreacc.prx at stub 0x08B7FBD4 (UID 256), started it at 0x08B7FBCC and entered 0x09ED0B00 via 0x08B8019C. The module_load bound field counts matching imports. Release CTest passed 52, skipping p3p_builder_update_notice. Bootstrap passed. Both 20M-dispatch runs stopped at 0x08B7FD44 and matched 145bb89 (event SHA-256 af75b73ac9a8c50840ae1e0dd5f755d970b0495053ebdcd2ad77c695e15fd5ed, WAV ac9ddd172ca7a9f34024bbe0ca62455430ee9dcda8bc5b51f1177fb6e4f9dc20).

## Mod Support audit (#235, 2026-12-13)

- [VERIFIED] `profiles/p3p/config/mod_support.hpp` sizes work areas by TOC below volatile RAM. `mod_cpk.hpp` rejects a first-sector-only archive accepted by 5ddecc1. See VERIFICATION.md for memory, timing, timeout and translation evidence.
- [VERIFIED] Release CTest passed 52 tests, with p3p_builder_update_notice skipped. Ten local ISO cases include masked and large indexes, four simultaneous CPKs, loose priority and original fallback. `p3p_mod_validation` also runs without a game. The devkitARM 3DSX built. Bootstrap passed and both 20M-dispatch runs reproduced the event and WAV hashes from 5ddecc1 (see below).
- [UNVERIFIED] Hardware performance, arbitrary compressed payload contents and complete translation coverage.

## Differential memory checks (#48, 2026-12-13)

- [VERIFIED] At 145bb89, Windows Release test_interpreter_diff took 31.43 s standalone. Scanning all RAM/VRAM and saving only changed 4 KiB pages took 8.33, 7.83 and 7.46 s. Under three full ctest -j6 runs the test took 10.58, 12.63 and 11.83 s. Suite totals were 52.68, 15.45 and 14.02 s. Each passed 52 with p3p_builder_update_notice skipped.
- [VERIFIED] All standalone summaries matched 145bb89 exactly (400 functions, 1200 cases, 0 failures, 22672 transfers, 400 interior starts, 400 fallback entries, 3108 fallback instructions, budget 21, import 75, left_code 314, memory_error 790). The issue's older counts refer to f876554. tests/test_interpreter_diff.cpp injects distinct RAM changes and checks detection and restoration. No runtime changes.

## Native Mod Support (#231, 2026-12-13)

- [VERIFIED] Based on ca1fa59, the new `profiles/p3p/config/mod_support.hpp` registers layers through the original guest binder. The old INI, xdelta files, selection, converter and SDK patch list are gone. No third-party patch is required. This supersedes the release blocker below.
- [VERIFIED] `p3p_mod_support` used the local ISO's init.bin in eight PC trials. Loose files, each CPK in order, base fallback and two invalid archive cases passed. The extra directory entry produced 237 AOT units on both targets. Bootstrap passed. Two 20M-dispatch runs without mods stopped at 0x08B7FD44 with identical events (SHA-256 af75b73ac9a8c50840ae1e0dd5f755d970b0495053ebdcd2ad77c695e15fd5ed) and identical PCM WAVs.
- [VERIFIED] Release CTest passed 51 tests with the Windows update notice skipped. Built devkitARM runtime objects. Windows Builder ZIP, Portable and full nupkg contained no legacy patch files. Release now checks the source and packaging paths before building.
- [UNVERIFIED] A full fan translation still needs testing (#23). Instruction-changing mods require separate profile work.

## Licence audit (#231, 2026-12-13)

- [VERIFIED] Windows Builder zip, Portable and full nupkg contain the four Builder notices. Launcher packages also carry THIRD-PARTY-NOTICES.txt (platform/pc/launcher/notices.py, resolved NuGet assets and LICENSES/launcher).
- [VERIFIED] At c237551 the Release workflow blocked uploads while the profile selected unlicensed community patches. Superseded by the native implementation above. See VERIFICATION.md.

This is the current source of truth, newest entries first. Evidence concerns ULUS-10512; each section says whether it was measured on the PC runner, in Azahar or on a real New 3DS.

## Launcher: hardening and cleanup (#230, 2026-12-13)

- [VERIFIED] Based on GPL-3.0-or-later revision c237551 (#232). The window cancels its own notes and animations on close. Updates survive language changes until the final window closes. Picker results are disposed (LauncherWindow*.cs, Updates.cs).
- [VERIFIED] Windows headless tests (tests/launcher/Program.cs) passed in Release JIT and Native AOT. After 60 navigation cycles the measured managed heap changed by +18 and +27 KiB respectively. CTest passed 50 with the update notice test skipped. Local update_e2e.py passed from 0.4.6 to 0.4.7 using test feeds.
- [UNVERIFIED] Full pixel parity during transitions and device-specific file picker behaviour on macOS and Linux.
- Security:
  - links and folders reach the system only through `Shell`: http(s) links only; folders only as an existing full path, opened by the file manager (never ShellExecute of an arbitrary path);
  - release notes are read with a size limit and an escaped tag;
  - Markdown nesting is capped (`Markdown.MaxDepth`);
  - Builder stderr is kept as a bounded tail, and `launcher.log` rotates to `launcher.log.1` past 2 MiB;
  - malformed Builder events become a protocol error;
  - argument ranges are checked;
  - a relative Builder folder or update feed is refused.
- Cleanup:
  - product names, SD layout, limits and URLs are in `Product.cs`; colours and the monospace font in `Look`'s palette;
  - the window is split into `LauncherWindow{,.Home,.Pages,.Updates}.cs`, and `Updates`/`ReleaseNotes` moved to `Updates.cs`;
  - the dead Builder update check and 13 unused strings are gone.
  - `launcher.json` keeps its format.
- [VERIFIED] Headless launcher tests pass with the JIT and with Native AOT, with new checks for each guard above. The notes screens render pixel-identical to #228. The AOT self-update check `tests/launcher/update_e2e.py` passed (0.4.3 → 0.4.4).

## Launcher: Native AOT and delta updates (#228, 2026-12-13)

- [VERIFIED] Windows, the same Builder, `sdk/` and `tools/`. With Native AOT (`OptimizationPreference=Size`):
  - `Setup.exe` goes from 62.7 to 32.2 MB, the update package from 55.2 to 24.7 MB, the installed size from 118 to 52 MB;
  - the launcher is 5 files instead of 223;
  - settings JSON now comes from the source generator;
  - no trim or AOT warnings.
- [VERIFIED] Headless launcher tests pass with the JIT and with the tests themselves compiled by Native AOT. The AOT build needs the launcher's `ru/` satellite next to the executable.
- [VERIFIED] Local feed, AOT builds, `tests/launcher/update_e2e.py`:
  - an installed portable 0.4.3 downloaded 0.4.4 in the background, applied it when its window closed, and 0.4.4 then started and recorded itself as updated;
  - the portable zip has no base package, so the first update downloads the full package;
  - 0.4.4 → 0.4.5 then used the 16 KB delta (only the version differed, so real deltas are larger).
- `package.py --previous github` downloads the last release for the delta. With no launcher release yet, `vpk` finds none and the package is full only. The output keeps only this version's files.
- [UNVERIFIED] AOT link on the Linux and macOS runners; a delta after a `Setup.exe` install.

## P3P3DS Launcher beta 0.4.2 (#174, 2026-12-13)

- Planned for the next release, 0.4.2 (not tagged yet; 0.4.1 still ships the Builder): `platform/pc/launcher/` (C#, Avalonia 12, Velopack) replaces the Builder's wizard as the download. One Velopack package per system carries the launcher, the console Builder, `sdk/` and `tools/`, so they update together; `release.yml` publishes only these packages. `builder.rc` goes to 0.4.2.
- [VERIFIED] Windows, local feed (`P3P3DS_UPDATE_FEED`): an installed portable 0.4.1 found 0.4.2, downloaded it in the background, and *Update and restart* replaced itself (`current/sq.version` = 0.4.2). The Updates page shows the release notes (GitHub Markdown) of the newer version, or of the installed one after updating; the first start after an update offers *What's new*. Settings has a language choice (system, English, Russian), built from the translations shipped with the launcher; switching rebuilds the window and keeps a running update download.
- [VERIFIED] `tests/launcher`, headless: en/ru key and placeholder parity, 7 screens at 1200x720, 900x590 and 1600x900, the Markdown renderer (blocks, links, `#n` references, dropped HTML, `javascript:` links not clickable), 60 navigation cycles under 4 MiB, Builder protocol, cancellation and SD staging. Scene layers build in about 22 ms.
- [UNVERIFIED] `vpk pack` on the Linux and macOS runners, and the GitHub feed with a real tag: needs a `workflow_dispatch` release run. The launcher tests are not yet in `ci.yml`.

## Opt-in local integer registers (#210, part of #148, 2026-12-13)

- [VERIFIED] `psp_recomp --auto` with `--no-transfer-records --local-integer-leaves` changed 484 leaf functions. The direct differential passed 30,976 cases. Eight paired PC first-battle windows averaged 2.084 s baseline and 2.052 s with locals. The largest isolated ARM frame at `-Os` grew from 4 to 12 bytes. Keep the option off by default. See [method and results](VERIFICATION.md#integer-leaf-registers-210).
- [VERIFIED] Release CTest passed 49 tests, skipped `p3p_builder_update_notice`. Bootstrap passed. Two diagnostic 20M title runs stopped at the dispatch limit at `0x08A87150` with identical SHA-256 hashes for events (`633053b2d3845a5c08627106b980ddb46eb92a4bf4b35366ac4a457b6349bdd8`) and WAV (`ac9ddd172ca7a9f34024bbe0ca62455430ee9dcda8bc5b51f1177fb6e4f9dc20`).
- Next: #211 measures RAM checks and FPR traffic. Memory operations and floating-point instructions still exclude a function from local integer lowering.

## Sequential AOT chaining evaluated (#209, part of #148, 2026-12-13)

- [VERIFIED] PC production first battle, eight paired runs. The prototype reduced outer dispatch iterations by 13.91% but won only three pairs (mean 2.031 s baseline vs 2.071 s chained). The three busiest source units added 1,385 bytes of ARM object text in total. Keep the existing path. [UNVERIFIED] Console speed and stack high water. See [measurements and reproduction](VERIFICATION.md#sequential-chaining-experiment-209-2026-12-13).
- [VERIFIED] Production WAV and PC matched at both vblank endpoints. The diagnostic generator output was identical and two 20M title replays matched (events `633053b2d3845a5c...`, WAV `ac9ddd172ca7a9f3...`). Next for #148 is the integer-leaf differential in #210.

## Sequential AOT exit census (#209, part of #148, 2026-12-13)

- [VERIFIED] PC production, first battle, vblanks 22,165 to 32,165. Of 135 static sequential exits, 26 ran in the window, 94,572 crossings in total. The busiest target accounted for 52,152. Temporary counters only. See [VERIFICATION.md](VERIFICATION.md#sequential-aot-unit-exits-209-part-of-148-2026-12-13) for the procedure and hashes.
- [VERIFIED] The uninstrumented diagnostic runner also reached vblank 32,165 at `0x08B7FE34` with WAV `b083cb347e1a036e...` and `late=0 clipped=2946`, matching the instrumented runs. The older #144 WAV `20e559297e275076...` differs. [UNVERIFIED] Cause of that historical difference. Host CTest passed 49 tests, skipped `p3p_builder_update_notice`. Bootstrap passed.
- Next for #209: measure whether guarded chaining saves outer dispatches and battle time without changing replay results or exceeding stack limits. No runtime change or speed claim.

## Release 0.4.1 prepared (#221, 2026-12-13)

- `platform/pc/builder/builder.rc` goes to 0.4.1; the tag `v0.4.1` is set by the maintainer after the merge. 0.5.0 waits for #198 and #179 (maintainer decision).
- Contents since `v0.4.0`: Builder output equal to the 3DS CMake build (#215), the opening movie always skipped and "& contributors" on the boot screen and in Credits (#219, #220), save export (#193), `--progress-json` (#184), batched texture evictions (#206), thread start fixes (#182, #183), the experimental macOS build script (#204, #216, #217), the Rust CPK and BinDiff tools (#188, #190) and the ATRAC3plus module for the movie sound (#201, #203; on the 3DS the movie is skipped). The release ships `COPYING.LGPLv2.1.txt` and `sdk/native_leaves.txt`.

## 3DS: the opening movie is always skipped (#218, 2026-12-13)

- Maintainer decision: the movie is neither verified nor optimized on the console (black picture, #19; #200). *Play the opening movie* is gone from the bottom-screen Settings; `play_movies` in `config.ini` and `play_movies.txt` are ignored, so the runner always presses START through it. Credits read "by enderlit aka endercodezz & contributors" (`credits.contributors`, translatable).
- [VERIFIED] devkitARM build of `platform/3ds`: the `.3dsx` contains neither "Play the opening movie" nor `play_movies`, and contains "& contributors". Host Release CTest 49 passed, `p3p_builder_update_notice` skipped.
- The Credits page with the console's system font (15 px): the longer line may wrap; the page clips at the bottom, so the last legal line is the first to go.

## Builder on macOS: free memory and its own path (refs #53, 2026-12-13)

- `Pipeline::automatic_jobs` reads free memory on macOS from `host_statistics64` (free, speculative, inactive and purgeable pages; close to Linux `MemAvailable` [INFERRED]) instead of falling back to the core count; `tools/build_mac.sh` no longer passes `--jobs` and leaves the count to the Builder. The Builder finds itself with `_NSGetExecutablePath` and `fs::canonical`, so `sdk/` and `tools/` are found when it is started through a symlink or a relative path.
- [VERIFIED] `zig c++` 0.17.1 (clang, libc++, darwin headers) compiles all eight Builder sources for `aarch64-macos` and `x86_64-macos`, before and after this change; the whole Builder with the core links to a `Mach-O 64-bit arm64 executable` without undefined symbols. Host Release CTest unchanged on Windows.
- [UNVERIFIED] Running on macOS: Apple clang, the memory figures and the path lookup were not executed on a Mac.

## macOS build script follows the Builder package (#204, refs #53, 2026-12-13)

- [VERIFIED] `tools/build_mac.sh` (contributed in #204) now fills every `@NAME@` of `aot_layout.hpp.in` from `aot_layout.cmake` (output equal to CMake's `configure_file`), ships `native_leaves.txt` and the profile headers through `make_release.py::package_native_profile`, and limits the Builder's jobs by memory. `--sdk-only` builds `psp_recomp` and `sdk/` without an ISO.
- [VERIFIED] On the Windows host with mingw `c++` in place of clang (`CXX`), `--sdk-only` finished in 53 s. A Builder using that `sdk/` (its `psp_recomp` relinked `-static`, as mingw needs) built ULUS-10512 in 298 s; the generated code equals `build/3ds/generated/auto`. Its runtime objects disassemble and dump `.rodata` identically to the release package's (only local `.LC` symbols left by CMake's `-g` differ); `main.o` differs only in `find_iso`, the `._*.iso` skip of #204.
- [VERIFIED] CTest `p3p_build_mac_script` compares the script's 3DS defines, code flags and Builder sources, and the Builder's `kCompileFlags`, with CMake; it failed on a removed define in either copy and on a removed Builder source. Host Release CTest: 49 passed, `p3p_builder_update_notice` skipped.
- [UNVERIFIED] On macOS: Apple clang, `sysctl`, `/Volumes` and the SD copy were not run here; the contributor built and booted `640f84e` on a New 3DS.

## Builder generates the same code as 3DS CMake (#208, part of #148, 2026-12-13)

- [VERIFIED] The P3P3DS Builder ran `psp_recomp` without `--native-leaves`, so release builds lacked the native walk and attack leaves of the CMake build (20 of 237 units differed on f4313c1). `platform/pc/builder/pipeline.cpp::generate` now passes `sdk/native_leaves.txt`; `make_release.py::package_native_profile` ships it with the ten `profiles/p3p/config/p3p_*.hpp` headers the generated code includes (CTest `p3p_builder_profile`). A Builder packaged from this tree generated all 239 `generated_*` files byte for byte equal to `build/3ds/generated/auto`.
- [VERIFIED] Cache: the generation stamp hashes `psp_recomp`, `patches.txt`, `native_leaves.txt` and `VERSION`; object stamps add a hash of `sdk/include`. Equal inputs: 3 s, `Compiling 0 of 238`. An edited header recompiles without regenerating; an edited `native_leaves.txt` regenerates; after a cancel the rebuilt `.3dsx` matched the uncancelled one byte for byte (VERIFICATION.md #208).
- [VERIFIED] AOT optimization flags come from `profiles/p3p/config/aot_layout.cmake` on both paths. Host Release CTest passed 48 tests and skipped `p3p_builder_update_notice`. Bootstrap passed. Two 20M PC replays matched the #207 hashes (events `633053b2d3845a5c...`, WAV `ac9ddd172ca7a9f3...`, dispatch limit at `0x08A87150`).

## PSPRecomp emits GPR destinations directly (#207, part of #148, 2026-12-13)

- [VERIFIED] `recomp/PSPRecomp/tools/codegen_main.cpp::gpr_write` selects the destination from the decoded register. The generator no longer parses whole units to find register writes. Manual output keeps checked writes. `test_automatic_cfg_and_codegen` covers a discarded load, conditional MOVZ and JAL link visibility in the delay slot. All 239 generated files matched the baseline in each of three configurations (VERIFICATION.md #207).
- [VERIFIED] Host Release CTest passed 47 tests and skipped `p3p_builder_update_notice`. Bootstrap passed. Two 20M PC replays stopped at the dispatch limit at `0x08A87150` with identical events (`633053b2d3845a5c...`) and WAV (`ac9ddd172ca7a9f3...`).
- Next, #208 tracks the different native profiles used by Builder and 3DS CMake.

## 3DS texture cache under pressure (#205, part of #179, 2026-12-12)

- [VERIFIED] `ge::evict_textures` batches victims with the same last-use frame. `tests/test_ge_geometry.cpp::texture_cache_checks` checks 512 cases against stable oldest-first order and 4,096 deferred releases across two slots. The devkitARM Release build produced the 3DSX. Host Release CTest passed 47 tests and skipped `p3p_builder_update_notice`. Bootstrap passed. Two 20M PC replays matched (events `633053b2d3845a5c...`, WAV `ac9ddd172ca7a9f3...`, dispatch limit at `0x08A87150`). PC replay does not exercise citro3d.
- [UNVERIFIED] Floor 25 still needs a hardware replay. Compare the same view at load and after exploration, recording FPS, GE wait, heap and linear memory, and the new `tex B` counters. No leak or FPS gain has been established there.

## Probe build with C++ ATRAC3plus (#198, 2026-12-12)

- [VERIFIED] devkitARM Release built `p3p_mvd_probe_3dsx` with `p3p_atrac3plus`. The RomFS copy matches all 173,946 bytes of `P3OPMV_P3P/luma.framecrc`. On PC, `tools/movie_reference.py` produced luma checksums for both movies (2,997 and 2,800 pictures) and measured a maximum PCM difference of 1 LSB for each against FFmpeg 7.1.1. CTest passed 49 tests and skipped `p3p_builder_update_notice`.
- [UNVERIFIED] The next step for #19 is to run the probe on hardware to measure `mvd:STD` access, picture accuracy and timing.

## ATRAC3plus module ported to C++ (#202, 2026-12-12, PC runner)

- `third_party/atrac3plus/` has no C left: FFmpeg's decoder files and the C glue (`ffmpeg/`, `compat/`, `p3p_compat.c`, `p3p_atrac3plus.c`, `include/p3p_atrac3plus.h`) are replaced by a C++20 port in `src/` behind `p3p3ds::atrac3plus::Decoder` (`include/p3p3ds/atrac3plus.hpp`). Same algorithm, tables and float arithmetic; FFmpeg's codec framework is gone. Still LGPL-2.1-or-later as a derivative work (module README, AGENTS.md section 5). The root project is `LANGUAGES CXX` again. `Atrac3plusAuDecoder` holds a `std::unique_ptr<Decoder>`; the tables are function-local statics, so the open lock is gone.
- [VERIFIED] `decoded.wav` of both movies (`tools/movie_reference.py`, `p3p_mpeg_dump`) has the same SHA-256 as with the C files: `P3OPMV_P3P` `39d8e7702bd1e275...`, `P3OPMV_P3PB` `a174bdcd70c7bba6...`; so the FFmpeg 7.1.1 comparison of #200 holds unchanged. The same under trap-mode UBSan (MinGW), and `test_atrac3plus` passes there.
- [VERIFIED] PC runner, 20M dispatches, two runs: events `633053b2d3845a5c...`, WAV `ac9ddd172ca7a9f3...`, identical to each other and to #200; `[AUDIO] buffers=51837 frames=6354114 nonzero=5478117 peak=31762 late=0 clipped=0`; stop: dispatch limit at `0x08A87150`. `--verify-bootstrap`: PASS. CTest 47/48 pass, `p3p_builder_update_notice` skipped.
- [VERIFIED] The 3DS build (devkitARM) compiles the module as C++ and the Builder-style link of the ELF with `libp3p_atrac3plus.a` succeeds.
- Next: unchanged, the H.264 path for #19 (`mvd:STD` probe, #198, waiting for a hardware run).

## Movie sound: ATRAC3plus decoder (#200, 2026-12-12, PC runner)

- `third_party/atrac3plus/`: FFmpeg n5.1.6's ATRAC3plus decoder (Maxim Poliakovski), byte-identical (ported to C++ in #202, above), under the LGPL-2.1-or-later, the one module not under MIT (maintainer decision; AGENTS.md section 5, README "License"). Our glue replaces the rest of FFmpeg: bit reader, single-level VLC tables, plain C float DSP, sine windows, and an inverse MDCT with FFmpeg's rotations around an own radix-2 FFT. `Atrac3plusAuDecoder` (`core/src/hle/mpeg.cpp`) reads the PSMF AU header (channel id and frame size as in FFmpeg's OMA demuxer) and feeds `MovieMpegDecoder`, now the default `MpegDecoder`: black pictures still, decoded sound. Releases ship `COPYING.LGPLv2.1.txt` and `sdk/lib/libp3p_atrac3plus.a`, which the Builder links.
- [VERIFIED] Against FFmpeg 7.1.1 (`tools/movie_reference.py`, `decoded.wav` from `p3p_mpeg_dump` vs `reference.wav`): `P3OPMV_P3P.pmsf` 2,156/2,156 AUs decode, 8,830,976 samples, 3,730 differ by 1 and none by more, SNR 108.6 dB; `P3OPMV_P3PB.pmsf` 2,014/2,014, 8,249,344 samples, 3,747 differ by 1, 109.6 dB. FFmpeg 7.1.1 computes the IMDCT with `av_tx`, we with a radix-2 FFT, hence the last bit. The same decode under trap-mode UBSan (MinGW) runs to the end; contexts are 64-byte aligned, as FFmpeg's `av_malloc` makes them.
- [VERIFIED] PC runner, 20M dispatches, the usual inputs: the game's audio output contains our decoded movie PCM byte for byte and in order (blocks 100, 500, 1000, 1500, 2000 of `decoded.wav` found in `run.wav`; between blocks 1000 and 1500 every 2048-sample block follows the previous one). RMS per 10 s from 10 to 100 s is 3,500-7,700 (silent before). Two runs: events `633053b2d3845a5c...`, WAV `ac9ddd172ca7a9f3...`, identical; `[AUDIO] buffers=51837 frames=6354114 nonzero=5478117 peak=31762 late=0 clipped=0`; stop: dispatch limit at `0x08A87150`. `--verify-bootstrap`: PASS.
- [VERIFIED] Observation, cause [UNVERIFIED]: the runner's WAV carries one extra sample after about every 250 movie AUs (blocks 1124 and 1374 start 2,049 samples after the previous block). Every block itself is verbatim, so it comes from the output path, not the decoder.
- [VERIFIED] A link of the 3DS ELF as the Builder does it (`pipeline.cpp` response file, devkitARM) succeeds with `libp3p_atrac3plus.a` and fails with 9 undefined references without it. The 3DS build (`platform/3ds`) compiles the module.
- The 3DS decodes the movie sound only when *Play the opening movie* is on.
- Next: the H.264 path for #19 (`mvd:STD` probe, #198, waiting for a hardware run).

## Movie: a probe for the New 3DS hardware H.264 decoder (#198, 2026-12-12)

- `p3p_mvd_probe.3dsx` (`platform/3ds/mvd_probe.cpp`) reads the opening movie (`profiles/p3p/config/movie.hpp`) from the user's ISO on the SD card through `vfs::IsoFileSystem` and `PsDemuxer`, feeds every NAL unit to `mvd:STD` with YUYV422 output, as `3ds-examples/mvd` does, and shows the verdict on the screen: time per picture against 33.4 ms and the luma match against FFmpeg's `luma.framecrc` (which `tools/movie_reference.py` now writes), built in by a local build that has it. Per-picture details and four raw pictures go to `sdmc:/p3p3ds/mvd_probe/`; `tools/mvd_probe_check.py` reads them on the PC. CI builds it without the checksums. Procedure: `docs/NEXT_STEPS.md`.
- [VERIFIED] The probe's input path on the PC (ISO -> `IsoFileSystem` -> `PsDemuxer` pack by pack -> `annexb::for_each_nal`, a scratch build of the same code) gives the same 22,992,745 bytes of NAL units as splitting `video.h264`.
- [VERIFIED] FFmpeg's `framecrc` is adler32 seeded with 0 (frames 0, 1000 and 1199 of the movie: `zlib.adler32(y, 0)` equals the file, seed 1 does not); the probe computes the same.
- [VERIFIED] The probe's NAL splitter (`platform/3ds/annexb.hpp`) on the PC splits the movie's `video.h264` into 2,997 slices (2,946 P, 51 IDR), 2,997 access unit delimiters, 3,099 SEI, 51 SPS and 53 PPS; the largest NAL unit is 54,307 bytes (the probe's input buffer holds 1 MiB). `test_annexb` and `test_mvd_probe_check.py` are new CTests.
- [VERIFIED] Builds with devkitARM (`-Wall -Wextra` clean). [UNVERIFIED] Everything on hardware: whether a Homebrew Launcher `.3dsx` may open `mvd:STD`, whether MVD decodes this Main/CABAC stream bit-exactly, and how fast. Azahar cannot answer it: its `mvd:std` has no handlers.

## Movie groundwork: stream facts and a reference decode (#196, 2026-12-12)

- `demux_psmf` (`core/src/hle/mpeg.cpp`) runs a whole PSMF file through `PsDemuxer`. `p3p_mpeg_dump` (`platform/pc/mpeg_dump.cpp`) writes its streams: `video.h264`, the ATRAC3plus frames in a RIFF/WAV FFmpeg decodes, and `aus.csv`. `tools/movie_reference.py` adds an external FFmpeg's decode (`video.framemd5`, `reference.wav`) and checks our split against ffprobe. No runtime change; nothing from the game is committed.
- [VERIFIED] Both movies are H.264 Main, CABAC, level 2.1, 480x272, I/P only, one reference frame; ATRAC3plus stereo 44.1 kHz, 744-byte frames (`docs/NEXT_STEPS.md`).
- [VERIFIED] FFmpeg 7.1.1, `P3OPMV_P3P.pmsf`: 2,997 AUs -> 2,997 decoded pictures (`framemd5` SHA-256 `6c8359f5165ded48...`); 2,156 audio AUs -> 4,415,488 samples = 2,156 x 2048 (WAV SHA-256 `bbc16aecdeb2e785...`, RMS 4,400-9,300 per 10 s after the first second). `P3OPMV_P3PB.pmsf`: 2,800 pictures (`8bebf2770789fb7f...`), 2,014 x 2048 samples (`da0dc0ce345e779e...`). A second run gives the same hashes.
- [VERIFIED] Our video split equals ffprobe's on all three movies: 2,997, 2,800 and 190 (pspautotests `test.pmf`) AUs of the same sizes; each PTS we attach (57, 70, 4: only where a PES payload starts, as `basic.expected` needs) equals ffprobe's.
- [VERIFIED] New checks: `test_mpeg` (synthetic PSMF; `test.pmf` gives 190 AUs, 256,088 bytes) and CTest `p3p_movie_reference` (skipped without FFmpeg).
- Next: measure `mvd:STD` on the New 3DS with these AUs (Main/CABAC support and speed), then choose the decoder path.

## Builder exports saves to a PSP or PPSSPP (#20, 2026-12-12)

- `platform/pc/builder/save_import.cpp` now works both ways. `export_save` encrypts a P3P3DS `P3PSAVE.BIN` in mode 5 (what P3P writes on a PSP), with P3P's key and a random 16-byte header, and writes a PSP `PARAM.SFO`: the save's entries, `SAVEDATA_FILE_LIST` with the file's checksum, `SAVEDATA_PARAMS` byte 0 = 0x41 and the mode 5 (+0x70) and mode 1 (+0x10) hashes, as PPSSPP's `UpdateHash` orders them. Console: `--export-save <P3P3DS save folder> --to <memory stick or SAVEDATA folder> [--replace]`; the Windows tab is now **Saves**, with a direction choice. `sfo::write` writes binary entries (format 0x0004).
- [VERIFIED] Two real PPSSPP saves of ULUS-10512 (local, not committed): decrypting them and encrypting again with their own header gives the same 88,516-byte file and the same `SAVEDATA_FILE_LIST` checksum (`P3P3DS_REAL_SAVE=<folder> test_save_import`). The test also encrypts the committed mode 5 vector (made by PPSSPP's code) back to the same bytes.
- [VERIFIED] Builder CLI on one of them: import, export, import again gives the same plain `P3PSAVE.BIN`. The exported `PARAM.SFO` has the same size and layout as PPSSPP's (3,740 bytes); 48 bytes differ: the file checksum (other header) and the two hashes, which that PPSSPP save left zero.
- [INFERRED] PPSSPP loads an exported save: it reads only byte 0 of `SAVEDATA_PARAMS` (`GetSaveCryptMode`) and checks the file checksum with the same cipher that reproduced its own files. Not tried in PPSSPP.
- [UNVERIFIED] A real PSP: the hash at `SAVEDATA_PARAMS`+0x20 uses the console's fuse key (`sceSdMacFinal` mode 6) and stays zero; whether the PSP checks it is not known.
- [VERIFIED] CTest 45/46 pass, `p3p_builder_update_notice` skipped; new checks in `p3p_save_import`, `test_sfo` and `test_builder_progress_json.py`. No runtime change.

## PSPRecomp input path fuzzed under ASan/UBSan (#191, 2026-12-12)

- `recomp/PSPRecomp/tests/fuzz_elf.cpp`: fuzz targets for the path `psp_recomp` takes through an input ELF/PRX (`Elf32Image::from_bytes`, `relocation_sites`, `load_and_relocate`, `find_module_info`, `scan_imports`, `analyze_program` and the Allegrex decoder) and for `inflate_raw_deflate`. Rejected input must end in `psprecomp::Error`. The file builds as libFuzzer targets (command in its header) and as deterministic drivers in CTest (`psprecomp_fuzz_elf`, `psprecomp_fuzz_deflate`), which the Sanitizers CI job runs under ASan/UBSan.
- `elf32.cpp::apply_relocations` skips an empty PSP relocation section: `memcpy` into an empty vector's null `data()` was undefined behaviour (UBSan), the only finding.
- [VERIFIED] Details and counts: `docs/VERIFICATION.md`.

## `p3p-bindiff` rewritten in Rust: no Zig left (#189, 2026-12-12)

- `tools/bindiff` is a Rust crate without dependencies, like `tools/cpk`; the Zig sources, `zig-version` and the pinned Zig download in `check.py` are gone, and so are the Zig entries in `.gitignore`. No P3P3DS tool needs Zig now. Same options, text and JSON output, exit codes and 256 MiB input limit; the executable is `build/bindiff/release/p3p-bindiff`. `bindiff.yml` runs `BinDiff (Rust, <os>)`, still only when `tools/bindiff` changes and not required.
- `p3p-cpk` now refuses a file that reaches its limit (1 GiB for `patch` inputs, the trace and a `bind` container), as the Zig version's `readFileAlloc` did; the #187 port refused only larger ones.
- [VERIFIED] Equivalence with the Zig build: `docs/VERIFICATION.md`.

## `p3p-cpk` rewritten in Rust (#187, 2026-12-12)

- `tools/cpk` is a Rust crate without dependencies (the toolchain pinned like `tools/texpack`); the Zig sources, `zig-version` and the Zig download in `check.py` are gone. Same commands, output, files and exit codes; a folder given as the archive is now `IsDir`. The executable is `build/cpk/release/p3p-cpk`; `release.yml` builds it static (musl on Linux, `+crt-static` on Windows) as it does `p3p-texpack`. CI job: `CPK tool (Rust, <os>)`. Zig is now needed only for the developer tool `tools/bindiff`.
- [VERIFIED] Equivalence with the Zig build on the local ISO and the Russian translation: `docs/VERIFICATION.md`.

## ThreadMan: a restarted thread gets a fresh stack (#100, 2026-12-12)

- `ThreadManager::start_thread` now fills the stack of a thread that has run before with `0xFF` (unless `PSP_THREAD_ATTR_NO_FILLSTACK`) and rewrites the UID at its base and the `$k0` block, as `create_thread` does. A first start keeps the stack `create_thread` wrote. [INFERRED] PSP behaviour: PPSSPP (`__KernelResetThread` -> `FillStack`) and JPCSP (`hleKernelStartThread` -> `SceKernelThreadInfo::reset`) both do it on every start; uOFW has no code and pspautotests no case for it.
- [VERIFIED] `test_hle_threadman` Test G: a thread that wrote into its stack and `$k0` block, exited and was started again sees `0xFF`, its UID and a zeroed `$k0` block; with `NO_FILLSTACK` the body keeps its data. Without the fix 5 checks fail. CTest 42/42, `--verify-bootstrap` PASS, `replay_check.sh 20000000` REPLAY IDENTICAL, events `0fab2f9aacf40641...` and WAV `b15597437b3492c7...`, the same as master without the change (P3P restarts no finished thread on the tested routes).

## 0.4.0 on hardware: 30 fps with sound (#175, 2026-12-11)

- [VERIFIED] Maintainer's New 2DS XL, build `beaf186` (master after #172; `.3dsx` SHA-256 `70ca4de2e6638189...`), values from the bottom-screen Debug page:

  | Scene | Game frames/s | Speed (run / last 10 s) | Main CPU busy (last 10 s) | Idle | Lowest free linear |
  |---|---|---|---|---|---|
  | Field (Yukari, Evoker), vblank 12,601 | 30.0 | 99 % / 100 % | 59 % | 40 % | 2,240 KiB |
  | Persona summon, vblank 14,702 | 30.0 | 99 % / 100 % | 73 % | 27 % | 2,240 KiB |
  | First battle, command menu, vblank 18,907 | 30.0 | 99 % / 100 % | 53 % | 46 % | 2,240 KiB |

  The maintainer saw one drop to 29 fps in battle. Audio runs on core 2 and its buffer counters keep rising. Application memory: 126,976 KiB region, heap 46-47 MiB in use.
- [VERIFIED] By the maintainer, on the same build: sound without crackle or desync (#14 closed), dialogue portraits without a fringe (#4 closed), and the new settings (A/B swap, stick assist off, faster battle and walking, kept in `config.ini` after a restart).
- Before (0.3.0, same console): battle 16-25 fps, 63-86 % of real time, no sound.
- [UNVERIFIED] Later dungeons and large battles; the lowest free linear memory, 2.2 MiB, is the first limit to watch there.
- Next: release 0.4.0 (bump in #175, tag on the maintainer's word), then speed in later parts of the game (#16, #17).

## Diagnostic builds keep every function behind the dispatcher (#167, 2026-12-11)

- #163 made the code generator call classified leaf functions directly (`leaf_XXXXXXXX`, 5,975 of them) and replace seven of them with native code (`native_leaves.txt`). Neither records control transfers, so in the default PC build (transfers recorded) the frontier diagnostics, the transfer budget and `p3p_interpreter_differential` no longer saw guest execution instruction by instruction. #163 already kept native blocks and stack ranges out of such builds; now direct functions and native leaves follow the same rule (`recomp/PSPRecomp/tools/codegen_main.cpp`). The native leaf hash and strict-leaf checks still run in both. `--no-transfer-records` builds (3DS, PC production) are unchanged; `psp_recomp` prints `direct functions: 0 of 5975 classified (2826 leaves), off: transfers recorded` for the default build.
- [VERIFIED] `p3p_interpreter_differential` with the local EBOOT: 0 failures of 1,200 cases (431 before). With ADDU broken in the interpreter (adds 1 when `rt` holds 4) it reports 19 mismatches (`gpr10`); restored, 0 again. CTest 41/41.
- [VERIFIED] PC runner (`.tmp/verify/leaves_off`), compared with the build before #162/#163 (`645d985`): `--verify-bootstrap` PASS; two title runs of 20M dispatches identical (events `0fab2f9aacf40641...`), stopping at `0x08A87150` as before #163 with the same WAV `b15597437b3492c7...`; `new_game.txt` to vblank 9000 (events `423e767b91806b53...`) and the first battle to vblank 32165 (events `164cc651a4af5e7e...`): every frame hash and both WAVs identical to before. `guest_enter` counts equal those before #163 again; what still differs comes from the runtime parts of #163: fewer `hle_hit` (fast import stubs emit none) and 3 / 5 / 56 more `thread_preempt` between background threads.

## Contributed NDSP sound and New 3DS speed-ups merged; their behaviour changes are settings (#162, #163, #166, 2026-12-11)

- #162 (jaidynemma): sound on the 3DS through NDSP (`docs/3DS_PLATFORM.md` section 5). #163 (jaidynemma): PICA200 renderer work (native 400x240, frame splitting, vertex double buffering, frame skipping), a host worker thread for large UMD reads, saves and Layla decompression, native replacements of hot game routines (`profiles/p3p/config/native_leaves.txt`, each checked against a hash of the original code), PSPRecomp fast paths, scheduler changes (a lazy preemption check, no thread switch while interrupts are suspended, a virtual-time floor on the 3DS), new controls and battle/walk speed-ups.
- #166: the controls and speed-ups are settings in `config.ini` and the Settings tab: `nintendo_buttons` and `stick_assist` on, `fast_battle` and `fast_walk` off (faster than the PSP); `audio`, developer `native_code` and `native_check` replace `no_audio.txt`, `no_native.txt` and `native_check.txt` (the files still work as before). The Settings tab gets pages when it has more than 10 rows.
- [VERIFIED] PC runner, before (`645d985`) and after (`ee425ec`) the merge, `.tmp/verify/`: `--verify-bootstrap` PASS. Two title runs of 20M dispatches after the merge: events `aadb3b9b07946830...` and WAV `27dafae1c63bcb75...` both times (before: `1a5f566002148933...`; the 20M budget now ends later in the game, at `0x08B1EEF4` instead of `0x08A87150`, because native leaves and fast stubs use fewer dispatches). `new_game.txt` to vblank 9000 and the first battle to vblank 32165: all 4,418 and 16,000 frame hashes and their times and both WAVs identical to the build before. Events `08b6a978576838f5...` and `b98735f790daf74f...`: fewer `guest_enter`/`hle_hit`, and 5 / 56 more `thread_preempt` between background threads 28-32, about 1 us of virtual time apart.
- [VERIFIED] CTest 40/41 on Windows (MinGW GCC 16.1): `test_bottom_ui` covers the pages. `p3p_savedata` failed after the merge because `sleep_for(50 us)` returns at once on MinGW and the threaded test gave the host worker about 1 ms; it now waits up to 10 s of wall time. `p3p_interpreter_differential` (local EBOOT only, skipped in CI) fails since #163: native leaves skip guest instructions the pure interpreter runs (#167).
- [VERIFIED] devkitARM: `p3p3ds_objects` and `p3p3ds_core` build. `async_renderer.cpp` warns that `p3p_gpu_phase` is `extern` and initialized (from #163).
- [UNVERIFIED] The speed effect of #163 (no measurement in the pull request).
- Next: #167 (differential test with native leaves); Azahar first-battle speed with and without `fast_battle`.

## GE display lists on core 2 by default (#160, 2026-12-10)

- `ge_async` now defaults to on. To turn it off: `config.ini` `ge_async = 0`, the Settings toggle, or an empty `no_ge_async.txt` (the old `ge_async.txt` is no longer needed).
- [VERIFIED] Azahar first battle, last 10 s: **77 %** speed with lists on core 2 and #158; **68 %** with only the renderer on core 2 (#150 A/B, same autotest).

## New 3DS bottom screen: settings, debug, credits; one config file (#156, 2026-12-10)

- Options moved from empty flag files to `sdmc:/p3p3ds/config.ini` (`key = value`; `core/include/p3p3ds/settings.hpp`). A key missing from it falls back to its old flag file (`play_movies.txt`, `no_gpu_thread.txt` inverted, `dump_every.txt` with its number, ...), so older setups and the Azahar autotest keep working. Saving keeps comments, unknown keys and their order. Keys: `docs/3DS_PLATFORM.md` section 10.
- The libctru text console is replaced by a touch UI drawn by the CPU into the single-buffered bottom framebuffer (`core/include/p3p3ds/ui/`). No citro3d, so the GE worker on core 2 is untouched. Tabs: Settings (written to config.ini by the report writer thread; "after restart" on options read at start), Debug (the report, two pages, *Save report*), Credits. The save/load list and the boot and exit messages use the same look (night blue, an original palette).
- Text: the system font from shared memory (libctru `fontGetSystemFont`); its A4 glyph sheets are decoded (PICA200 8x8 tiles, Morton order inside, cells as in libctru `fontCalcGlyphPos`) and box-scaled in software. Save names are drawn as UTF-8, so full-width letters show as they are. The 8x8 console font is used for the report and as fallback. Labels are English with a key each (`BottomUi::tr`).
- [VERIFIED] `test_bottom_ui` (CTest 39/39): config parse/save, flag-file fallback, UTF-8, the rotated framebuffer copy, glyphs from a tiled A4 sheet at 1:1 and half size, the 8x8 font, wrapping, tab and setting touches.
- [VERIFIED] Azahar, maintainer's manual check: every tab and toggle responds to touch; the changed settings were written to `config.ini` (an existing `ge_async.txt` came through as `ge_async = 1`).
- [VERIFIED] Azahar first-battle autotest with lists on core 2, A/B against the #150 build: speed 71 % last 10 s and 72 % run average (the #150 build: 71 % / 72 %), the same 14,107,536 HLE calls. `ui` 0.2 % (0.1 % before), measured while the maintainer was tapping the tabs.
- Next: core-2 renderer, `.tmp`-only measurement (Azahar first battle, lists on core 2, % of time). The per-model-draw state signature costs 7. Of about 5,300 model draws per second that take the slow path, 4,064 join the open batch anyway: GE commands re-send equal values and still bump `state_version`. Bump it only on a real change, then measure.

## GE display lists on core 2, opt-in (#150, 2026-12-10)

- [VERIFIED] GE use in the first battle, PC production build, vblank 22,165-32,165 (temporary counters, not committed): 5,000 lists, one per frame, each enqueued whole (stall address 0, no `sceGeListUpdateStallAddr`); one `sceGeDrawSync` and one finish callback per frame; 120 `sceGeGetCmd`, no `sceGeGetMtx`, `sceGeListSync` or signals.
- [VERIFIED, disassembly] The finish callback (libgu `0x08B63B50`) calls the game's handler `0x08B14300`, which stores `sceKernelGetSystemTimeLow` and increments a frame counter; it does not block.
- `GeManager::run_lists_on(worker)`: `sceGeListEnQueue` registers the list and posts its execution to the GE worker (AsyncRenderer's thread), which decodes the commands and drives its inner renderer directly. Every other GE call (`DrawSync`, `ListSync`, `UpdateStallAddr`, `GetCmd`, `GetMtx`, callbacks, the next enqueue) first settles: waits for the worker, reports a worker stop with `rt.stop` and delivers the finish callbacks on the game's thread in list order. The worker emits no runtime events and does not touch the profile. Off by default; New 3DS: `sdmc:/p3p3ds/ge_async.txt`; PC: `--ge-async` (not deterministic, for frame checks).
- [VERIFIED] `test_hle_graphics`: the same lists (calls, matrices, CLUT, a stall address, a stopping RET) run in the GE call and on a worker thread give the same draws with the registers each saw, the same finish callbacks in the same order, list states and stop; dropping the callback delivery in `settle` fails it. CTest 38/38, `--verify-bootstrap` PASS, replay_check REPLAY IDENTICAL (`1a5f5660...`, WAV `b1559743...`, unchanged).
- [VERIFIED] PC, first-battle frames vblank 25,700-26,400 (2,624 frames, every 5th): identical hashes for the synchronous path, `--ge-thread` and two `--ge-async` runs; with `--ge-async` the main thread times 0 draws (1,604 with `--ge-thread`), same HLE call count.
- [VERIFIED] Azahar, first-battle autotest to vblank 26,400, one build, A/B by flag file: default **19.8 fps, 68 %** (last 10 s; `aot` 52, `hle` 26, `ge` 14; core 2 busy 50 %, wait 0.1 %), lists on core 2 **19.9 fps, 71 %** (`aot` 54, `hle` 39, `ge` 0; core 2 busy 74 %, the game waits for it 31.9 %); whole run 613.7 s and 616.4 s. Reports: `.tmp/perf/az_gesync.txt`, `.tmp/perf/az_geasync.txt`. No gain: the game enqueues each list only at the end of building its frame, so a frame takes about the game's work before the enqueue plus all of core 2's work.
- [INFERRED] With lists on core 2 the frame rate follows core 2: draw preparation (`prep` 25.7 % of the time: per model draw a state signature of about 150 words is built and compared, texture lookup), list decoding (about 23 points of core-2 busy) and vertices (13.2 %). Making core 2 about 40 % cheaper would reach the game's 30 fps in this model; on the default path only faster guest code (#148) helps.
- [VERIFIED] Core-2 cost breakdown, temporary counters (`.tmp` only), share of time: `prep` 29 = signature 7 + texture lookup 5 + batch flush 12 (vertex-run fill inside it) + the rest. Of about 5,300 model draws per second that take the slow path, 4,064 joined the open batch anyway: `state_version` moved on commands that re-sent equal values.
- #158: `GeManager::execute` bumps `state_version` only when a register value or a matrix element really changes; LOADCLUT, TFLUSH, TSYNC and TRXKICK still bump on every write. [VERIFIED] `test_hle_graphics` (equal re-sends keep the version, new values and LOADCLUT move it); PC battle frames with `--ge-async` identical (2,624 frames). [VERIFIED] Azahar, lists on core 2, A/B on the same base:
  - speed **77 %** for the last 10 s (71 % before), wall 605.8 s (616.4 s);
  - fast-path draws 6,350k (5,722k);
  - `prep` 20.1 % (25.6 %); the game waits for core 2 27.7 % (32.2 %);
  - the same 14,107,536 HLE calls.
- Next: the next core-2 costs are vertex fill (about 16 %, a copy of cached vertices every frame) and the signature of the remaining slow draws.

## Function-level code generator: measurements before the design (#148 S0, 2026-12-10)

Stage S0 of [#148](https://github.com/endercodezz/P3P3DS/issues/148): no runtime change; the counters below were temporary and are not in the tree.

- [VERIFIED] Static calling-convention census, `python tools/guest_abi_census.py` (new). A function is what is reachable from a `jal` target inside `.text` by branches, `j` and jump tables; 430 jump tables recognized (`lui`/`addiu` table address, with or without an `sltiu` bound). 10,782 functions cover 93.4 % of `.text`; of the 21,965 entries of the function list, 3,787 are blocks inside another function and 7,396 point outside `.text`. **98.1 % of the functions (95.0 % of the instructions) follow o32**: callee-saved `s0-s7`/`fp` saved and restored, `$ra` saved before calls, `$sp` changed only by the frame (one exception). 3,176 functions are leaves.
- [VERIFIED] `$ra` read as data in 24 functions: by spot checks GCC uses `$31` as an ordinary register after saving it (`sb $ra,6($t5)`, `beq $a3,$ra`, `swc1 $f2,0($ra)`), not to inspect the return address. A native call/return with a check of the restored `$ra` is compatible with them.
- [INFERRED] The remaining flags are an upper bound: 154 functions write `s0-s7`/`fp` unsaved and 122 call out without saving `$ra`; almost all (139/154) start at an `R_MIPS_32` code pointer and are probably cases of jump tables the census does not recognize yet. `jr` on another register without a recognized table: 92 functions, 0.6 % of the instructions; these need the dispatcher fallback in a new generator.
- [VERIFIED] Guest memory outside RAM, PC production build, first-battle window (vblank 22,165-32,165; temporary counters in the `aot_*_slow` paths): only VRAM (`0x04xxxxxx`), 524 loads and 32 stores per vblank. No access through the `0x44`, `0x48` or `0x88` mirrors, scratchpad or kernel addresses. A generator may emit RAM-only access with a single out-of-range branch to the slow path.
- [VERIFIED] PSP threads in the same window: 11, none created or deleted. Stack high water (first word not `0xFF` of the filled stack): `user_main` 18,656 of 262,144 bytes, the CRI and SAS threads 368-2,432 bytes, `SDK WRAP` 624 of 131,072; `root` is not filled and gives no reading. Eleven host fibers with their own stacks are a small cost.
- [VERIFIED] Guest-function profile, `python tools/guest_profile.py` (new; needs a build with line tables for the units, `-DP3P_AOT_OPT="-O2 -g1"`), five runs of the window, 1,781 samples: host code (runtime, HLE, GE) 49.9 %, guest code 33.0 %, unit entry and dispatch 11.6 %, system DLLs 5.6 %. Only **286 guest functions** appear; the hottest 10 make 21 % of the guest-code samples, 50 make 51 %, 100 make 68 %, 200 make 85 %. Hottest: `0x08B57B58` (294 instructions), `0x08B4B2F4` (242, leaf), `0x08B73CF0` (54, leaf). The PC window skips rasterization, so its host share is not the 3DS split.
- [INFERRED, Azahar #146 report] On the 3DS, `sceGeListEnQueue` takes about 375 ms of every battle second on the game's core, of which `ge` (draw records for core 2) is about 160 ms; the rest is display-list decoding in `GeManager::pump`/`execute`. The PSP GE runs lists in parallel with the CPU, so running the list decoding on core 2 too is a second, independent lever. Worker load on core 2 is not measured yet.
- Next: S1 of #148, the new generator for the hottest functions first, checked function by function against the current units.

## Battle speed: HLE clock sampling, GE state deltas (#146, 2026-12-10)

- [VERIFIED] Azahar, first-battle autotest with `profile_seconds.txt` (per-import split of each second; build of #144): `sceGeListEnQueue` ~375 ms of every battle second (about 20-40 lists), `sceDisplayWaitVblankStart` ~80 ms (idle inside), `sceKernelCpuSuspendIntr` and `ResumeIntr` ~16 ms each for ~7,400 calls (2.2 us per call; 0.04 us on the PC). [WRONG] "the ~365 interrupt pairs per frame are most of the HLE share": about 3 %. A temporary build with two extra clock reads per draw dropped the battle from 65 % to 55 % of real time: [INFERRED] one `svcGetSystemTick` pair costs ~1.7 us in Azahar, so the report's two reads per HLE call were most of a cheap import's cost.
- HLE profile (`Runtime::invoke_import_cached`, PSPRecomp `P3P3DS:` patch): an import whose first 64 timed calls average under 2 us is then timed once per 32 calls and counted 32 times; a timed call over 32 us times it on every call again. Calls are counted exactly; imports that contain GE work, file reads or waits stay timed on every call, so the parts the report subtracts from `hle` (ge, io, present, idle) are still measured within it. Test `test_hle_profile_sampling` (fake clock).
- GE hand-off to core 2 (`AsyncRenderer`): a state record after the first one carries only the registers and matrices written since the previous record (`StateDelta`: index/value pairs and the changed matrices) instead of the whole 1.6 KiB snapshot, written straight into the queue. `GeManager::execute` marks every register and matrix write (`GeRegisters::reg_dirty`, `matrix_dirty`); only the queue clears the marks, when it sends them, so writes that keep `state_version` (VADDR, BASE, ...) still reach the worker with the next state change, as with a full copy. List commands in main RAM are fetched with one bounds compare instead of `contains()`.
- [VERIFIED] `test_ge_geometry`: the worker's registers, matrices and CLUT equal the direct path over 6,000 random steps (now with view/proj/tgen changes and register writes that keep `state_version`; the expected side models the queue's contract); breaking the worker's register update makes it fail. PC diagnostic build, first-battle route to vblank 26,400, every 5th displayed frame (2,624 BMPs): byte-identical with and without the GE changes. CTest 38/38, `--verify-bootstrap` PASS, `replay_check.sh 20000000` REPLAY IDENTICAL (events `1a5f566002148933...`, WAV `b15597437b3492c7...`), PC production first-battle WAV `20e559297e275076...` unchanged.
- [VERIFIED] Azahar, first-battle autotest to vblank 26,400 (one run): last 10 s of battle **19.9 fps, 69 % of real time** (#144: 19.2 fps, 65 %), `aot` 53 %, `hle` 24 %, `ge` 16 % (was 20 %); whole run 614 s (622 s). Same draws and HLE calls. Report: `.tmp/perf/az_ge2.txt`.
- Next: `aot` is now over half of the battle: the generated code itself (guest registers live in `ctx`, reloaded at every block boundary) is the largest remaining cost.

## Battle speed: imports run inside generated code (#144, 2026-12-10)

- [VERIFIED, source] Every call to an HLE import left the generated code (`ctx.pc = stub; return;`) and went through `Runtime::run`, unwinding every native frame; the return to the caller then became one more outer dispatch. Whole first-battle route on the PC (temporary counters, not committed): 74,347,488 outer dispatches, 16,372,234 of them imports.
- PSPRecomp (`P3P3DS:` patches): `Runtime::invoke_chained_import` runs the import's handler in place when no dispatch observer is installed and the chain depth allows it. If the handler switched the PSP thread or stopped the runtime, it marks the chain invalid and returns false, and the code returns to the outer loop as before. Generated code calls it at both import exits: a `JAL` to an import continues at the return label when `ctx.pc` is `$ra`; any other jump continues through the unit's local dispatch. `PSPRECOMP_NO_INLINE_IMPORTS=1` turns it off (PC). The PC production runner no longer installs its `guest_enter` observers (they are only for event dumps), so it runs like the 3DS; the diagnostic build keeps them and with them the old path.
- [VERIFIED, ARM ARM FPMul] ARM VFP returns the default NaN `0x7FC00000` for inf*0, the value the `MUL.S` guard produced, so on ARM `AllegrexContext::fpu_mul` is one `vmul.f32`; hosts (x86 gives `0xFFC00000`) keep the guard. `TRUNC.W.S` on ARM uses `vcvt.s32.f32` (saturates like the guest) with NaN still mapped to `INT_MAX`. `AotFastView::ram_offset_of_fast` drops the `& 0x1FFFFFFF` mask (one `bic` per guest access on ARM); out-of-range addresses still go to the slow path, which canonicalizes. ARM disassembly: unit 0035 -6 % instructions, `vmrs` 184 -> 51; unit 0160 `bic` 1,344 -> 1. The `.3dsx` shrinks from 35,607,376 to 34,046,312 bytes.
- [VERIFIED] PSPRecomp test `test_chained_import`: same-thread import continues at `$ra` with its result; a thread switch, a stop, an unregistered stub or an installed observer leave the call to the outer loop. CTest 38/38 (after rebuilding a stale local `p3p-cpk`), `--verify-bootstrap` PASS, `replay_check.sh 20000000` REPLAY IDENTICAL with the previous events `1a5f566002148933...` and WAV `b15597437b3492c7...` (diagnostic build, old import path, new FPU and address code).
- [VERIFIED] PC production build, first-battle route to vblank 32,165 (`first_battle.txt`, maintainer's 4/9 save): WAV `20e559297e275076...` as before (inline imports active); same stop. CPU user time, three interleaved runs each: 6.90 s mean with inline imports, 7.54 s with `PSPRECOMP_NO_INLINE_IMPORTS=1`, 7.48 s for the master build (-8 %).
- [VERIFIED] Azahar (New 3DS mode), first-battle autotest to vblank 26,400, one run: last 10 s of battle **19.2 fps, 65 % of real time** (`aot` 48 %), whole run 622 s wall; the earlier report of build `c7fb8f7` (differs from master only in the report and renderer init) had 17.9 fps, 61 % (`aot` 51 %), 636 s. Same draws (1,063,950) and HLE calls (14,107,531) in both. Report: `.tmp/perf/az_new.txt`. [INFERRED] the gain is the import path and the FPU code; one Azahar run per build, noise not measured.
- Remaining in battle: `aot` about half of the time, `hle` 23 % (about 365 `sceKernelCpuSuspendIntr`/`ResumeIntr` pairs per frame, each with two `svcGetSystemTick` for the HLE timer), `ge` 20 %.

## 3DS renderer: a failed start is reported (#136, 2026-12-10)

- [VERIFIED, source] `GpuRenderer::GpuRenderer` ignored the results of `C3D_Init`, `C3D_RenderTargetCreate`, `DVLB_ParseFile`, `linearAlloc` (vertex/index arena, 1.25 MiB), `vramAlloc` (depth buffer) and `C3D_TexInit` (framebuffer texture). [INFERRED] Out of linear memory or VRAM, the app went on with null buffers and crashed at the first draw.
- Each step is checked now. On failure `GpuRenderer::fail` releases what was made (`release()`, also used by the destructor; every part only if it exists) and throws `GPU renderer: <what> (linear free N KiB, VRAM free N KiB)`; `main()` already reports exceptions under stage `init gpu`. The destructor also closes an unfinished GPU trace file.
- [VERIFIED] Azahar (portable copy in `.tmp/repro/azahar`, own SD), autotest without input to vblank 1500: the build runs as before (10,038 draws, `stage: run`, `failed alloc: 0`). A temporary build asking 64 MiB for the arena (linear heap 12 MiB) stops with `Exception: GPU renderer: no linear memory for the vertex arena (linear free 9945 KiB, VRAM free 5769 KiB)`, `stage: init gpu`. The committed source rebuilds to the same `.3dsx`, byte for byte, as the one run.
- Seen in the same report: `app mem free: 4165632 KiB / 98304 KiB` wraps below zero (in use 126,976 KiB is larger than the region size): explained and replaced by `app mem : N KiB used / N KiB` in #138 (below).

## Shorter README, rules and skills (#142, 2026-12-10)

- `AGENTS.md` is the one rule file, same section numbers; `CLAUDE.md` imports it (`@AGENTS.md`). References to "CLAUDE.md section N" in workflows, scripts and `shell.nix` now name `AGENTS.md`.
- README 6,818 -> about 2,500 words: status, known issues, use and build. The full references of `p3p-cpk`, `p3p-bindiff` and `p3p-texpack` moved to `tools/<tool>/README.md`, the 3DS debug switches to `docs/3DS_PLATFORM.md` section 10; credits unchanged.
- Skills cut to what an agent acts on. Removed as stale: 256-512 KiB units (`psp-static-recomp`; the build uses 16 KiB), the `experiments/3ds_*` plan and Citra (`n3ds-platform`), `docs/reference_traces/` (`psp-emulator-debugging`), `vfs_mount_root` (`p3p-modding-vfs`), the list of implemented HLE modules (`psp-hle-runtime`; `CURRENT_STATE.md` has it). Fixed the split table in `p3p3ds-commit`.
- [VERIFIED] `python tools/sync_agent_skills.py --check` OK; every path cited in the new text exists in the workspace (research clones and game files in the main checkout); `precommit_check.sh` OK. Documentation only: no build or replay needed.

## Draw log: texture filter and wrap (#140, 2026-12-10)

- PC runner `--draw-log` lines end with `filter=` (GE `TEXFILTER`, register `0xC6`) and `wrap=` (`TEXWRAP`, `0xC7`), masked to 24 bits (`core/src/hle/ge.cpp`, `GeManager::log_draw`). Written for #4 (outline around a changed portrait expression), where it showed bilinear filtering with clamp (`0x107`) on the three portrait quads; #4 itself stays open.
- [VERIFIED] PC runner, `replay_check.sh 20000000 --draw-log .tmp/replay/draws.txt --draw-log-from 100`: REPLAY IDENTICAL, events `1a5f566002148933...`, WAV `b15597437b3492c7...`; the same events without `--draw-log`. The log's first draw reads `... ia=08D65776 filter=000107 wrap=000101`. `test_ge_renderer`, `test_hle_graphics`, `test_ge_geometry` pass with the change.

## Builder: window messages no longer leak or get lost (#134, 2026-12-09)

- [VERIFIED] The Windows Builder posted heap payloads from its worker threads with `PostMessageW(..., new T)` and ignored the result in six places (`builder_main.cpp`: build progress x3, log lines, build done, mod done); only the update check freed its payload on failure. `PostMessageW` refuses when the window is gone or its queue holds 10,000 messages (measured by `test_post_owned`); a long compiler log posts one message per line. A refused post leaked the payload, and a refused build-done or mod-done message left the window busy for good.
- `platform/pc/builder/post_owned.hpp`: `post_owned(wnd, msg, unique_ptr<T>, Delivery)` hands the payload over only when the post succeeds and frees it otherwise; `Delivery::UntilWindowGone` (build done, mod done) retries every 10 ms while the window exists. All seven posts use it.
- [VERIFIED] New CTest `p3p_post_owned` (Windows) with a real message-only window: delivered payload freed by the window procedure; full queue and destroyed window free it in `post_owned` (live-object count 0); a completion message posted to a full queue waits and arrives once the window reads its queue. CTest 34/34 (game-free build); `builder_main.cpp` also compiles on Linux (g++-14).
- [UNVERIFIED] A build in the window with a log long enough to fill the queue.

## One PARAM.SFO reader, checked against the buffer (#130, 2026-12-09)

- [VERIFIED] The savedata HLE read PARAM.SFO keys with `std::string(const char *)` (`core/src/hle/savedata.cpp`, `read_sfo_strings`), with only the key's start checked: a key table without a NUL before the end of the file was read past the end of the buffer. The old code, built on its own and given a one-entry PSF whose key `TITL` ends the buffer, returned a 68-byte key: the 64 guard bytes after the buffer were read. Its value check `v + len > d.size()` adds in `size_t`, which wraps on the New 3DS (32 bits) and lets a large offset through.
- The Builder had a second copy of the reader (`platform/pc/builder/game_prep.cpp`, `sfo_find`). Both now use `core/src/sfo.cpp` (`p3p3ds::sfo::parse/find/text/strings/write`; `write` is the former `write_sfo`): positions in 64 bits, `size <= buffer - at`, keys bounded by the buffer; entries outside it are left out.
- [VERIFIED] New CTest `p3p_sfo`: round trip of a save's PARAM.SFO, a key without a NUL, a value past the end, a value that ends exactly at the end, offsets that wrap 32 bits, an entry count beyond the index, non-PSF input; each damaged file is a view into a larger buffer, so reading past it shows up in the result. Passes in a Release build and in a Debug build with `-fsanitize=undefined -fsanitize-undefined-trap-on-error -D_GLIBCXX_ASSERTIONS -fstack-protector-strong` (also `p3p_savedata` and `p3p_save_import`).
- [VERIFIED] Old and new reader give the same strings for all 338 PARAM.SFO files in the workspace (12 distinct contents: P3P3DS saves and test saves).
- [VERIFIED] CTest 37/37 in a worktree without `references/` (5 skipped there: modulemgr, sascore, psp_eboot, mpeg, autotest baseline, none of which uses savedata). `--verify-bootstrap` PASS. Load-game route (`first_battle.txt`, slot 1 of the 4/9 save, `--stop-vblank 12000`): the build before (`1991af5`, events unchanged by #6) and the new build give identical events `845fb3ada6dddb0f...` and WAV `d1a0c5e774d0a7d4...`; a frame at the end shows 4/9 Dark Hour, so the save list was read through the new reader.

## 3DS report: memory over the whole run (#138, 2026-12-10)

- `report.txt` / bottom screen (`platform/3ds/main.cpp`): `heap : N KiB in use (run start N, peak N)` and `linear : N KiB free (lowest N)`, sampled once per second (`sample_memory`: `mallinfo().uordblks`, `linearSpaceFree()`) and at the start of the run. `app mem : N KiB used / N KiB` replaces `app mem free`.
- [VERIFIED] `app mem free: 4165632 KiB / 98304 KiB` in Azahar was a wrap: libctru's `osGetMemRegionFree` is `size - used` in u32 (`libctru/include/3ds/os.h`) and Azahar reports 126,976 KiB used of a 98,304 KiB region.
- [VERIFIED] Azahar, first-battle autotest (`first_battle.txt`, slot 1 of the 4/9 save, to vblank 26,400: load game, room, Dark Hour, battle; 1,063,950 draws, no failed allocation, 635 s wall): heap 55,176 KiB at the start of the run, peak 62,037, 57,833 at the end; linear memory 1,669 KiB free at the end and **1,497 KiB at the lowest** of 12 MiB.
- [UNVERIFIED] Whether the 2.6 MiB of heap gained over the run is a leak or caches filling: one run cannot tell. Next: the same route twice in one session, or a longer route, compared at the same scene. The low linear memory in battle (textures, vertex arena, framebuffers) is the tighter limit.

## One back-face culling rule for 2D and 3D draws (#6, 2026-12-09)

- [VERIFIED] PSP hardware culls by one screen-space rule in through (2D) and transform (3D) mode: pspautotests `tests/gpu/commands/cull` draws the same boxes in both modes, and its `.expected` (recorded on a PSP) gives the same result for both. CULL (0x9B) = 1 keeps triangles with area > 0 on screen (y down; the test's "cw" fan), CULL = 0 keeps area < 0; sprites and clear mode are never culled. PPSSPP's software rasterizer does the same (`GPU/Software/TransformUnit.cpp` takes the cull type from the CULL bit in both modes; `BinManager::AddTriangle` tests screen-space winding). `p3p_autotest` cannot run that PRX (it stops at the GE finish callback), so `test_ge_renderer` case 6 now checks its table: 32 cases, 2D and 3D, normal and clear mode. 8 of them fail with the old code (2D culling and clear mode), 0 with the new.
- [WRONG] "transform mode culls the opposite winding to through mode" (`72bd103`). Transform mode was already right and matches the hardware table; through mode was inverted. There is no Y flip between the modes: the software renderer gets both from `decode_screen_vertices` in PSP screen space, and the 3DS renderer maps both with `kTargetYSign = +1`.
- [WRONG] "the through-mode rule was measured on the logos in Azahar". GE census (temporary counter, not committed): `new_game.txt` for 30M dispatches (logos, title, main menu, new game; 166,598 draws) and `first_day.txt` up to its stop (411,715 draws) have no draw with CULL on. So culling cannot have decided whether the logos appeared. [INFERRED] the Azahar observation behind `6b030d6` had another cause.
- [VERIFIED] Census of the first-battle route (`profiles/p3p/input/local/first_battle.txt`, maintainer's 4/9 save, 100M dispatches): CULL is on in 7,634,772 draws, all with CULL = 0. 7,634,568 are transform draws (unchanged by this fix) and 204 are through-mode triangle strips of 4 vertices: 376 triangles with area > 0 (drawn before, culled now) and 32 with area < 0 (culled before, drawn now).
- Fix: one rule in `core/src/ge/software_renderer.cpp` (also no culling in clear mode, as on hardware) and `platform/3ds/gpu_renderer.cpp` (through mode now uses the PICA mapping that transform mode already used, [VERIFIED] on hardware in the first battle, see "Hardware run of build 72bd103").
- [VERIFIED] Frame comparison, before and after on the same build (PC software renderer; frame hashes of every dumped frame): `new_game.txt` 30M dispatches (647 frames, every 10th), `first_day.txt` to its stop (`scePower::0x04B7766E`, 624 frames, every 30th): all frames identical, and the event dumps are byte-identical. First battle, 100M dispatches: guest execution identical (same stop PC `0x08B7FB9C`, same events), and 16 displayed frames differ: 12860-12867 and 13073-13080 (vblanks about 25,885 and 26,311), two battle camera cuts. Rendered one by one: the game draws two full-screen through-mode strips with CULL = 0 into the current framebuffer, the second textured with the other framebuffer (the previous frame) and blended. They have area < 0. The old rule culled them, so each cut was hard. Now the previous view fades out over 8 frames (a cross-fade). The 376 triangles that are now culled change no other frame. [INFERRED] the cross-fade is the game's intended camera transition (it follows the hardware rule); [UNVERIFIED] against a PSP or PPSSPP capture of that moment.
- [VERIFIED] CTest 36/36, `--verify-bootstrap` PASS, title replay 20M dispatches twice identical: events `1a5f566002148933...` (as before), WAV `b15597437b3492c7...`. `build/3ds` builds.
- [VERIFIED] Azahar (New 3DS mode), `.3dsx` with and without the fix (same build tree, only `gpu_renderer.cpp` swapped): the first-battle route as an unattended autotest (`input.txt` = `first_battle.txt` unchanged, slot 1 of the same 4/9 save, stop at vblank 26,400, a dump every 5 vblanks). An empty `sdmc:/p3p3ds/play_movies.txt` keeps the 3DS from skipping the opening movie with START, so the PC timings hold (load game, room, bed, Dark Hour, battle). Of 5,224 dumps per run, 5,218 are byte-identical. The 6 that differ are the two camera cuts (vblanks 25890, 25895, 25900 and 26315, 26320, 26325): without the fix a hard cut, with it the same cross-fade as on the PC renderer, models, Shadows, walls and HUD intact. Both runs 17 min wall (1,026 s for 440.4 s of guest time, 43 % of real time).

## Review fixes for p3p-cpk and p3p-texpack (#127, 2026-12-09)

- [WRONG] "`bind` writes a folder with the mod's changed files": files the base archives do not have were dropped without a word (the `added` branch of `diff` only printed them). Now written under their own path, counted in `bind ... added=N`; files at the top of a mod folder (Aemulus `Package.xml`, preview pictures) are `ignored`. The Builder passes `ignored` lines on like `unresolved`.
- [VERIFIED] A TOC of rows of 0 bytes passed the size check: 0x7FFFFFF rows in a 2,184-byte CPK made `list` run 35 s. `Table.parse` now refuses `row_size == 0` with more than one row (`BadTable`, immediately).
- [VERIFIED] `extract` of `A.bin` + `a.bin`, or `%83.bin` + the byte 0x83, left one file on Windows; `data/x` + `data/x/y` failed halfway. `refuseCollisions` lists such pairs and stops with `PathCollision` before anything is written.
- [VERIFIED] `p3p-texpack build` accepted `hash = xxh32`, `hash = quick` and `reduceHash = true`, which the runtime does not compute (`core/src/ge/texture_replacement.cpp`: xxh64 of the whole texture): such a pack would replace nothing. `build` refuses them; `inspect` prints `problem`, `keys` warns. Absolute paths and drives in `[hashes]` (`C:/...`, `/etc/...`, `a.png:stream`) are skipped with a warning like `..`. An entry with mip levels but no level 0 is listed under `skipped`; the summary shows `rgb8`.
- [VERIFIED] Windows: `tools/cpk/check.py` 13/13 Zig tests and 41 CLI tests; `cargo clippy --all-targets -D warnings` clean, `cargo test` 17 passed; CTest 0 of 33 failed (6 skipped without game data), `p3p_builder_mod_tools` checks a new file and an ignored `Package.xml`.

## Mod tools in the release package and a Mods tab in the Builder (#125, 2026-12-09)

- [VERIFIED] Before: `make_release.py` packaged the Builder, `sdk/` and README only; `release.yml` built neither `tools/texpack` nor `tools/cpk`. The only Rust mod tool is `p3p-texpack`; `p3p-cpk` (Zig) is the other user-facing one. `p3p-bindiff` stays a developer tool and is not shipped.
- `make_release.py` copies `p3p-texpack` and `p3p-cpk` into `tools/` of both packages (`--texpack` / `--cpk` for other paths); `release.yml` builds them (texpack: `+crt-static` on Windows, `x86_64-unknown-linux-musl` on Linux; cpk: `tools/cpk/check.py --download`) and runs `tests/test_builder_mod_tools.py --require-all` on the packaged files.
- Builder: `mod_tools.cpp` installs a PPSSPP texture pack (`p3p-texpack build`, max 512) into `<SD>/p3p3ds/textures/` and a mod folder or `.cpk` (`p3p-cpk bind` against `profile::kBaseArchives`, `mod_paths.hpp`) into `<SD>/p3p3ds/mods/bind/`; it builds in `work/mods/` first, refuses to replace an installed one without consent and keeps it as `.old`. Windows: a third tab **Mods** (worker thread, Cancel, **Open tools folder**); every platform: `--install-texture-pack` / `--install-mod`. `run_program` (`pipeline.hpp`) is the Pipeline's child-process runner, now shared.
- [VERIFIED] Windows, `tests/test_builder_mod_tools.py` on `make_release.py` output (static-CRT `p3p-texpack.exe` imports only KERNEL32/ntdll/api-ms-win-core-synch, `p3p-cpk.exe` KERNEL32/ntdll): installed pack bytes equal `p3p-texpack build`; a synthetic ULUS10512 image (PARAM.SFO, EBOOT placeholder, two tiny CPKs) gives a `bind/` with the changed files of both archives and one `unresolved` line (exit 1 of p3p-cpk, still installed); no `p3p3ds/`, no `textures.ini`, another disc ID and an occupied target are refused; `--replace` keeps `.old`. CTest: 0 of 33 failed, 6 skipped without game data (`p3p_builder_mod_tools` passed).
- Destination: the SD card or any folder (`InstallOptions::create_folder`). The tab asks before it makes a missing `p3p3ds/` (`NoP3P3DSFolder`); the console makes it and says so; a folder that does not exist is refused. After an install to a drive that is not removable, the tab says to copy `p3p3ds` to the root of the card. Labels name the destination instead of "the SD card that P3P3DS is installed on", and the mod field says "its folder (the one with data inside)" instead of "laid out like bind\".
- [VERIFIED] Windows, the Mods tab of the Builder captured with PrintWindow after a click posted to the tab control: all fields and buttons in place, nothing clipped, Install buttons disabled while their fields are empty, Back/Next hidden. An empty folder as destination plus Install texture pack (WM_SETTEXT, BM_CLICK) shows the question to make `p3p3ds`; the test checks the console path (folder made, pack installed; missing folder refused).
- [UNVERIFIED] The busy state of the tab (status text, Cancel); the Linux musl texpack and the Linux package are checked only by the release workflow; an installed real texture pack or mod in Azahar through the tab.

## Function table names stored once: 6.5 MiB more free heap (#18, 2026-12-09)

- `Runtime::FunctionEntry` (`recomp/PSPRecomp`) points into a set of interned names instead of holding its own `std::string`. The generated code registers its entries under 458 distinct names (237 units, 221 import stubs); a `recomp_unit_NNNN` is 16 characters, one past libstdc++'s short-string limit, so before, every entry also had its own heap block.
- [VERIFIED] Azahar, New 3DS build of the same commit with and without the change, autotest with no input to vblank 600: heap in use 58,864 -> 52,210 KiB (-6,654 KiB) out of 85,720 KiB; same frames (599), HLE calls (172,991) and `linear free` (6,617 KiB) in both runs, no failed allocation.
- [VERIFIED] CTest 35/35. Two title replays of 20M dispatches identical, event SHA-256 `1a5f566002148933522c869ed3febb9eae3d652764501d20e8437b3b1898e605` (the same as before, #107).

## Hot generated units built with -O2 (#16, 2026-12-09)

- `P3P_AOT_HOT_UNITS` in `profiles/p3p/config/aot_layout.cmake` lists the 40 of 237 units that hold 85 % of the generated-code samples in the first battle (PC production runner, `--sample`). The New 3DS build (`P3P_AOT_HOT_OPT`) and the P3P3DS Builder compile them with `-O2`, the others with the `-Os` flags as before.
- [VERIFIED] PC production runner, median of 6 runs: first battle (vblanks 22165-32165) 3.41 -> 2.70 s (-21 %), a window that was not used to choose the units (9600-20600) 3.13 -> 2.51 s (-20 %). All units with `-O2`: 2.56 and 2.47 s.
- [VERIFIED] `.3dsx` 35,437,744 -> 35,830,608 bytes (+1.1 %), heap in Azahar 85,884 -> 85,504 KiB, clean 3DS build with `-j6` 383 -> 414 s.
- [VERIFIED] Azahar to vblank 4000: both builds run to the end, the 14 dumped frames are identical, no failed allocation.
- [VERIFIED] A clean build with the P3P3DS Builder (6 jobs, 271 s) gives the same `.3dsx` as CMake, byte for byte; a second run compiles 0 of 238 files. Peak compiler working set 521 MiB, more than the 450 MiB the Builder reserved per job: now 550.
- [VERIFIED] CTest 35/35, `--verify-bootstrap` PASS. First battle to vblank 32165: events and WAV of the host build unchanged (`a45cd95d030b3cbb...`, `20e559297e275076...`); the production runner gives the same WAV with and without the `-O2` units.
- The ARM11 has other caches than the PC: compare fps and speed in the Evoker and command menu scenes of the first battle.

## Builder 0.3.4 release preparation (#117, 2026-12-08)

- `platform/pc/builder/builder.rc` FileVersion and ProductVersion 0.3.4. Contents since 0.3.3: no `report.txt` writes during play (#71), safe save writes (#101), save import (#111), table registration (#107), memory and thread fixes (#7, #8, #91, #94, #96, #97, #113, #115), CPK tool (#65).
- The maintainer reports that the game works on a console (2026-12-08). Build, scenes and `report.txt` were not recorded, so the points below stay open.

## Event flag delete and sceKernelPollSema results as on the PSP (#115, 2026-12-08)

- [VERIFIED] Deleting an event flag writes its bits to the waiter's `outBits` (`pspautotests/tests/threads/events/wait/wait.expected`, "After delete"). Before, the old value stayed. [INFERRED] for flags that are not 0: the transcripts only delete flags whose bits are 0; PPSSPP writes the current bits.
- [VERIFIED] `sceKernelPollSema` checks the count first: 0 gives `0x800201BD` also for an empty semaphore and for id 0 (`semaphores/poll.expected`, lines 9-11). [WRONG] was the old note that an empty semaphore reports `0x800201AD` for a count of 0.
- [VERIFIED] `test_threadman_sync`: 4 failed checks before the fix, 0 after. `events/wait`, `set`, `clear`, `delete`, `refer` and `semaphores/poll` now match the PSP exactly. `p3p_autotest_baseline` has all 8 event flag programs; `cancel` and `poll` stop at missing imports.
- [VERIFIED] CTest 35/35, `--verify-bootstrap` PASS. Title (20M dispatches, twice), `new_game.txt` to vblank 9000 and the first battle to vblank 32165: events and WAV identical to the build before.

## Short wait timeouts last longer, as on the PSP (#113, 2026-12-08)

- [VERIFIED] A thread that waited in a loop with a 1 µs timeout was ready again after one syscall, so threads with a lower priority never ran. On the PSP they do: `pspautotests/tests/threads/semaphores/shared.h` (`SETUP_SCHED_TEST`) waits like this, and `signal.expected` shows the main thread going on.
- `ThreadManager::block_or_result` now makes timeouts of 1-3 µs last 25 µs and those of 4-249 µs last 250 µs. 0 still returns at once; 250 µs and more are unchanged. This covers every wait that takes a timeout (semaphores, event flags, mutexes, lwmutexes, thread end).
- [INFERRED] The values. They are close to those PPSSPP uses for semaphores, mutexes and event flags, which its comments attribute to hardware; its limit for event flags is 209 µs instead of 249. The PSP transcripts only show that other threads get time. `sceKernelDelayThread` is not changed.
- [VERIFIED] `test_threadman_sync`: 20 failed checks before the fix, 0 after.
- [VERIFIED] `p3p_autotest_baseline` now has all 10 semaphore programs. `signal`, `wait`, `delete`, `priority` and `semaphores` match the PSP exactly, `poll` (2 of 13 lines) and `refer` (1 of 28) run to the end; `cancel`, `create` and `fifo` stop at missing imports. `events/wait` went from 11 to 6 differing lines of 44 and now ends by itself. The lines left in `poll` and `events/wait` are #115.
- [VERIFIED] CTest 35/35, `--verify-bootstrap` PASS. Title (20M dispatches, twice), `new_game.txt` to vblank 9000 and the first battle to vblank 32165: events and WAV identical to the build without the change. Events SHA-256 `1a5f566002148933...`, `0364bf64f29b9434...`, `a45cd95d030b3cbb...`.

## Semaphore signals count the waiting threads (#96, 2026-12-08)

- [VERIFIED] `pspautotests/tests/threads/semaphores/signal.expected`, "Same + 2": count 0, maximum 1, one waiter; a signal of 2 returns 0 and the waiter runs. `ThreadManager::signal_sema` returned `0x800201AE` and left the waiter blocked. The limit check now subtracts the number of waiting threads.
- [INFERRED] Each waiter makes room for one, whatever count it asked for (PPSSPP does the same). The transcript only has a waiter that asks for 1.
- `SemaphoreObject::count` is 64-bit, so repeated large negative signals no longer wrap to a positive count. [UNVERIFIED] what the PSP does there.
- [VERIFIED] `test_threadman_sync`: 4 new checks failed before the fix, 0 after. CTest 35/35, `--verify-bootstrap` PASS.
- [VERIFIED] `p3p_autotest` now provides `sceKernelReferSemaStatus`. `signal.prx` still stops before "Same + 2", because its thread waits in a loop with a 1 µs timeout (#113). With timeouts raised to at least 250 µs in a temporary build, 1 of its 28 lines differed with the old check ("Same + 2") and 0 with the new one.
- [VERIFIED] Replays unchanged. Title (20M dispatches, twice) and `new_game.txt` to vblank 9000: events SHA-256 `1a5f566002148933...` and `0364bf64f29b9434...`, as before. First battle to vblank 32165, run with and without the fix on the same save: events `a45cd95d030b3cbb...` and WAV `20e559297e275076...` both times. These events differ from the `f3f3168b80a91d9d...` of earlier sections also without the fix; [INFERRED] because another memory stick folder was used.

## Builder imports saves from a PSP or PPSSPP (#111, 2026-12-08)

- `platform/pc/builder/save_import.cpp` decrypts `P3PSAVE.BIN` and copies the save to the SD card. The Windows window has a tab for it, the console `--import-save <save folder> --sd <SD card> [--replace]`. The folder name decides the slot. The checksum in `PARAM.SFO` is checked before anything is written; a replaced save stays in `<slot>.old`.
- [VERIFIED] P3P's key (`profiles/p3p/config/savedata.hpp`) comes from its `sceUtilitySavedata` request: size 0x600, secure version 0, one key for the whole slot list. The cipher follows uOFW `src/kd/chnnlsv/chnnlsv.c` (steps and constants) and PSPSDK `samples/savedata` (file layout). PPSSPP was used only as a reference and to encrypt the test files.
- [VERIFIED] Two public ULUS-10512 saves uploaded to GameFAQs in 2010 and 2026 decrypt with matching checksums (both format 0x41, 88,516 -> 88,500 bytes). The second one was loaded on the PC runner: LOAD GAME returns 0 and the classroom of 1/28 is shown and takes input.
- [VERIFIED] Two P3P3DS saves encrypted with PPSSPP's code come back byte for byte. One of them, loaded on the PC runner to vblank 9900, gives the same events and frames as the original save.
- [VERIFIED] New CTest `p3p_save_import`: all three formats, a damaged file, a wrong key, an occupied slot, a renamed folder, other games. CTest 35/35.
- [INFERRED] P3P3DS saves load in PPSSPP when the folder is copied: its loader reads files without `SAVEDATA_PARAMS` as not encrypted. Not tried.
- A PSP cannot read P3P3DS saves (#20).

## Generated units register their entries from a table: 11.2 MiB more heap (#107, 2026-12-08)

- [VERIFIED] Each generated unit registered its entries with one call per entry, 170,815 in total. `psp_recomp` now writes a loop over the unit's dispatch table (`kEntryIds_*`), whose non-zero slots are exactly those entries. Units without such a table keep the old form.
- [VERIFIED] With and without `--no-transfer-records`, the generated code registers the same entries in the same order, and everything else in the 240 files is unchanged.
- [VERIFIED] New 3DS build, same sources with the old and the new generator: `.3dsx` 47,228,196 -> 35,437,608 bytes, `.text` 35,859,840 -> 26,292,528, `.ARM.extab` 2,581,412 -> 366,512.
- [VERIFIED] Azahar, both builds to vblank 4000 with the same input: heap 74,380 -> 85,884 KiB with the same 56,661 KiB in use, 14 of 14 frame dumps identical. Speed is the same (91 % and 92 % of real time).
- [VERIFIED] PC: CTest 34/34, `--verify-bootstrap` PASS, two title replays of 20M dispatches with events and WAV identical to the build before the change. Event SHA-256 `1a5f566002148933522c869ed3febb9eae3d652764501d20e8437b3b1898e605`.

## `psp_recomp` compiles with clang and libc++ (#106, 2026-12-08)

- [VERIFIED] `codegen_main.cpp` used a `std::vector<ImagePatch>` before the struct was defined. libstdc++ accepts that, libc++ does not. The definition now stands where the forward declaration was.
- [VERIFIED] Built with `zig c++` 0.17.1 (clang 22.1.8) for Windows, `psp_recomp` writes the same 240 files as the GCC build, with and without `--no-transfer-records`. The GCC output is unchanged. `codegen_main.cpp` also compiles for `x86_64-macos` and `aarch64-macos`; nothing was linked or run there (#53). CTest 34/34.

## PC runner: `--sample` no longer hangs the game's thread (#105, 2026-12-08)

- [VERIFIED] `platform/pc/sampler.hpp` counted an address while the sampled thread was suspended. A new address allocates, so if that thread held the heap lock, both waited forever. The address is now counted after `ResumeThread`.
- [VERIFIED] New CTest `p3p_sampler` samples a thread that allocates all the time (Windows; skipped elsewhere). The old code hung in 3 of 4 runs, the new code passed 20 of 20. CTest 34/34.
- Only the PC runner with `--sample` was affected. The 3DS build does not contain it.

## Thread start accepts a NULL argument block (#97, 2026-12-08)

- [VERIFIED] `pspautotests/tests/threads/threads/start.c` calls `sceKernelStartThread(thread, 8, NULL)` and `start.expected` records success and entry arguments `(0, NULL)`. The later source comment about NULL and a crash is at a separate probe that omits NULL. `ThreadManager::start_thread` now treats a NULL block as empty before sizing the stack arguments. The signed-length check still runs first.
- [VERIFIED] `test_threadman_sync` exercises the syscall and checks its return, the selected thread's entry PC, and `$a0`/`$a1`. Six checks failed before the fix. Both focused CTests pass after it, including `test_guest_memory`, which now uses an unmapped address to verify recovery from a failed module start.
- [VERIFIED] Release build (`cmake --build build --config Release --parallel 6`), CTest (`ctest --test-dir build -j6`, 33/33), and `--verify-bootstrap --max-dispatches 100000` passed.
- [VERIFIED] `--run-until-blocker --dump-events` (logs and dumps in `.tmp/issue97/`): both 20M-dispatch title replays and a third title replay on the standard Release build end at `0x08A87150`; `new_game.txt` reaches vblank 9000 at `0x08B7FE34`. The event files and WAVs match before and after. Event SHA-256: title `1a5f566002148933522c869ed3febb9eae3d652764501d20e8437b3b1898e605`, new game `0364bf64f29b94343542fa11382979c5f7d85692eaebd1a44271ae037d31be5d`.
- [VERIFIED] First battle from a loaded save (`first_battle.txt`): vblank 32165, PC `0x08B7FE34`, with matching events, WAV and 54 frame dumps. Event SHA-256 `f3f3168b80a91d9da30799d1896eb55a9f6a263d36cb5ad08169059b915c5484`. The two title replays, new game and first battle used the Release objects linked with LLD.
- [VERIFIED] Running `start.prx` directly in `p3p_autotest` stops before the NULL case on missing `sceKernelTerminateThread` (`0x616403BA`), before and after the fix.

## A failed or interrupted save keeps the old one (#101, 2026-12-07)

- [VERIFIED] Overwriting a slot emptied `P3PSAVE.BIN` before the new data was written, so a save cut off at that moment lost both. An error in the last flush was not noticed.
- `core/src/hle/savedata.cpp`, `replace_file`: write `<file>.tmp` and check it, move the old file to `<file>.bak`, move the new one into place, remove `.bak`. If that stopped between the two moves, the old file is put back the next time the slot is listed, loaded or saved. One rename over the old file is not enough: libctru `archive_rename` deletes the target first.
- [VERIFIED] `test_savedata`: a failed write, a failed move and each interrupted state; the new checks fail before the fix and pass after. CTest 33/33.
- [VERIFIED] The same checks built as a small `.3dsx` with the New 3DS build's libraries pass in Azahar, through libctru's `sdmc:` device.
- [VERIFIED] Title (20M dispatches), `new_game.txt` to vblank 9000 and the first battle from a loaded save to vblank 32165: events, WAV and 54 battle frames identical to `ce587d4`.
- A slot being overwritten needs room for one more copy of its largest file for a moment; if there is none, the save fails and the old one stays.
- At a power loss a card may reorder or lose its last writes. Saves damaged by older versions cannot be repaired.

## Fixed-address allocations must be 256-byte aligned (#94, 2026-12-07)

- [VERIFIED] `sceKernelAllocPartitionMemory` with a fixed address rounded an unaligned address down and succeeded. The PSP refuses it: pspautotests `sysmem/partition`, "Near high" (the test's `high` is a block head + 0x10), and uOFW `_allocSysMemory`, `(off & 0xFF) != 0`. Now `0x800200D9`.
- [VERIFIED] `test_guest_memory` fails before the fix and passes after. `partition.prx`: 11 -> 10 mismatches out of 136. CTest 33/33. Title (20M dispatches) and `new_game.txt` to vblank 9000: events and WAV identical to `ce587d4`.

## One owner for guest memory: heap blocks, modules and stacks (#7, 2026-12-07)

- `SysMemManager` owns the user partition `0x08ED0000-0x09FF0000`. Blocks, module images and thread stacks are ranges in one map, placed by first fit from the bottom or the top. They cannot overlap, and freed ranges are used again. The root thread's stack stays outside the partition.
- [VERIFIED] `test_guest_memory` (11 cases): 314 failed checks in 10 cases before the fix, 0 after. The 11th (a module size that wraps) was checked by undoing its fix in a copy of `modulemgr.cpp`: it fails there.
- [VERIFIED] pspautotests `sysmem/partition.prx`: 134 -> 11 mismatches out of 136, now in the baseline. 8 follow the missing `sceKernelTerminateDeleteThread`; one is partition 5 (volatile memory, not modelled). [INFERRED] "Type 1" comes from a small used block at the top of the console's partition. [WRONG] "Near high" has the same cause: it was a missing alignment check (#94).
- [INFERRED] An `Addr` request for a whole free range fails, as in uOFW `_allocSysMemory` (`numSegs >= curSeg->size`). PPSSPP allows it.
- `sceKernelTotalFreeMemSize` was registered under a wrong NID; it is `0xF919F628`.
- A module whose `module_start` returns non-zero is unloaded: its import stubs and exports are removed before its memory can be reused. This needed `Runtime::unregister_function` in `recomp/PSPRecomp`. A failed start no longer leaks its thread.
- [VERIFIED] P3P, PC runner: one 16 MiB heap block at `0x08ED0000-0x09ED0000`, one module at `0x09ED0000`, stacks down to about `0x09F76E00`. Before the fix each movie leaked 8 KiB of stack space; now the second movie's threads get the stacks of the first. [UNVERIFIED] The peak in a long session.
- [VERIFIED] CTest 33/33. Title (20M dispatches), `new_game.txt` to vblank 9000 and the first battle to vblank 32165: events, WAV and 54 battle frames identical to `ce587d4`.
- [INFERRED] No speed change on the New 3DS: only allocation, thread creation and deletion, and module loading changed, none of them per-frame work. Not measured.

## ThreadMan: request validation, and wake-ups that arrive during a callback (#91, 2026-12-07)

From a code review; each defect was reproduced on `ce587d4` first. `test_threadman_sync` has 9 new cases: 25 failed checks before the fixes, 0 after.

- [VERIFIED] A stack size of `0xFFFFFF01` or more wrapped to 0 when rounded up: the thread got an empty stack and 256 bytes of other memory were overwritten. Now `0x80020190`, as in `threads/threads/create.expected`.
- [VERIFIED] A count above 1 on a held non-recursive lwmutex entered the wait queue, and the unlock handed the mutex over with it. `lock_lw_mutex` now refuses it before queueing. [INFERRED] the code `0x800201BD`: PPSSPP returns it, uOFW has no body for `_sceKernelLockLwMutex` and pspautotests has no such case. Try-lock still reports "locked" first, as in uOFW `TryLockLwMutex_600`.
- [VERIFIED] Event flags refuse attribute `0x100`. The program `events/create/create.prx` went from 21 to 6 mismatches out of 30; the rest come after the diagnostic budget runs out.
- [VERIFIED] A thread end or `sceKernelWakeupThread` that arrived while the waiter ran a callback was lost, and a vblank returned a timeout. A thread that exited inside a callback stayed in the wait queue. [UNVERIFIED] that P3P ever hit one of these.
- [VERIFIED] A deleted thread takes its callbacks with it (`callbacks/delete.expected`). A finished thread can be started again; its priority is reset only when better than the caller's (`threads/threads/change.expected`).
- `src_reserve` and `do_seek` had signed overflows for huge guest values. The Release build gave the right results before too, so their tests never failed.
- [VERIFIED] CTest 32/32. Title (20M dispatches), `new_game.txt` to vblank 9000 and the first battle to vblank 32165: events, WAV and 54 battle frames identical to `ce587d4`. Events SHA-256 `1a5f566002148933...`, `0364bf64f29b9434...`, `f3f3168b80a91d9d...`.
- Event-flag docs: the code and the 2026-11-05 section agree with the hardware transcript; the 2026-10-08 review, README and `NEXT_STEPS.md` still listed fixed issues as open and were corrected.

## Mutexes are released when their owner exits; lwmutexes are not (#8, 2026-11-06)

- [VERIFIED] PSP behaviour, `references/pspautotests/tests/threads`: `mutex/lock.expected` has "Woke up after other thread exited", `lwmutex/lock.expected` has "Did not wake on thread exit: OK". A mutex is freed by the kernel; an lwmutex stays locked, its state is in the guest's workarea.
- `ThreadManager::exit_current_thread` frees the mutexes of the thread and hands each to its next waiter. Lwmutexes are unchanged. `sceKernelTerminateThread` is not implemented, and `delete_thread` only accepts ended threads, so exit is the only path.
- [INFERRED] The waiter gets the mutex with result 0, as in an unlock: PPSSPP does this. The pspautotests case locks after the exit.
- [VERIFIED] `test_threadman_sync`: 3 new cases, 5 failed checks before the fix, 0 after. CTest 32/32. `new_game.txt` to vblank 9000 before and after: identical event dumps, SHA-256 `0364bf64f29b9434...`, so that route never ends a thread holding a mutex.

## Mods run on the New 3DS build in Azahar (#23, 2026-11-06)

- [VERIFIED] Azahar, the New 3DS build with no change: a `bind/` folder from `p3p-cpk bind` (1,552 files, 29 MB, the fan translation used as a test mod) in `sdmc:/p3p3ds/mods/bind/`, unattended run to vblank 9900. The first dialogue shows the mod's text.
- [VERIFIED] No slowdown from the mod files in that window: last 12 seconds at 92-100 % speed, `io` 0-1 %, whole run 94 %, `linear free` 3,253 KiB. Azahar's SD says nothing about a real card.
- [VERIFIED] `profiles/p3p/input/new_game.txt` does not reach NEW GAME on the 3DS build: the title accepts a button only from about vblank 8300 there, so its START at 7900 is lost. Input that worked: `8600 CROSS 6`, `8950 UP 6`, `9050 CROSS 6`.
- `sceIoGetstat` on `bind/` paths cost 83 ms per call on a real card (2026-10-04 entry), and this mod adds 1,552 files.

## Russian translation runs on the PC runner, without Aemulus (#87, #23, 2026-11-06)

- `tools/cpk`: `bind <out dir> <mod> <base...>` writes a `bind/` folder: changed files, and the game's containers (nested ones too) with the mod's files put in. `tools/cpk/src/pak.zig` reads and rebuilds the two PAK layouts of the game.
- [VERIFIED] Containers: 252-byte names, data padded to 64 bytes, zero tail; or a 32-bit count, 32-byte names, unpadded. The padding is not always zeros (`data/init_2.bin`). Game files can share a name with another extension (`f021_000.fpc`, `f021_000.pac`), and a folder belongs to the one that holds the file.
- [VERIFIED] The folder rule of `in-container` is Aemulus' own: `Utilities/BinMerging/BinMerger.cs`, `Path.ChangeExtension(file, null)`.
- [VERIFIED] Round trip: 185 of 185 real containers rebuild byte for byte when a file's own data is put back.
- [VERIFIED] Translation v0.8.3: 1,369 changed files and 183 containers written, 266 of 336 in-container files placed. The other 70 are `.tmx` inside `.spr` (interface graphics): `bind` lists them as `unresolved`, and `.spr` is not supported yet.
- [VERIFIED] PC runner, `--mods` with that folder, `profiles/p3p/input/new_game.txt`, stopped at vblank 9600: the game reads `ms0:/PSP/P3P/bind/data/init.bin`, `init_free.bin` and `title/sex_select.bin`, and the first dialogue shows in Russian in Cyrillic, with no runtime change and the original EBOOT.
- [VERIFIED] The two `.text` words of the EBOOT patch are `addiu a0,a0,imm` with another immediate, which fits a moved string. [INFERRED] Not logic.
- [UNVERIFIED] Menus with the patched EBOOT, and anything past the first dialogue.

## First real translation compared: Russian v0.8.3 (#80, #23, 2026-11-06)

- [VERIFIED] [P3P Russian Translation (PSP Version)](https://gamebanana.com/mods/449730) v0.8.3 by Kotone Team, MD5 `5fc0fa81f932311d0988ec4385c0b3b6`: an Aemulus package (`Package.xml`, 1,705 files under `data/`), `texture_override/ULUS10512` (126 files) and an EBOOT patch (`rus_eboot_patch_v0.8.2.xdelta`, source `EBOOT_DEC.BIN`). Not a `mod.cpk`. Game data, kept under `.tmp/` only.
- `tools/cpk`: `diff` accepts a directory as the mod, and a file under a folder named after a game file is `in-container`, not `added`.
- [VERIFIED] `diff` of the package against `umd0.cpk` and `umd1.cpk`: 1,369 `changed` (1,258 `.bf`, 98 `.abin`), 336 `in-container` (229 `.bf`, 72 `.tmx`, 20 `.bmd`, `data/init/font/font0.fnt` under `data/init.bin`), 128 `added` (the texture folder, `Package.xml`, `Preview.png`).
- [VERIFIED] The `in-container` files must first be built into their containers (`p3p-cpk bind`), so the package can't simply be copied to `mods/bind/`.
- [WRONG] A translation needs no EBOOT patch: the mod's description says the menu text is in the EBOOT.
- `tools/cpk`: `patch` applies xdelta (VCDIFF) patches (#83).
- [VERIFIED] `rus_eboot_patch_v0.8.2.xdelta` applies to `profiles/p3p/game/eboot.elf` with its Adler-32 matching, so this is its source. It changes 47,707 of 5,849,468 bytes in 611 ranges, size unchanged: 29,798 in `.rodata`, 17,907 in `.data`, 2 in `.text` (file offsets 0x154578: 0x2484E8C0 -> 0x2484E8BF; 0x154688: 0x2484E8B0 -> 0x2484E8AE). P3P3DS generates its AOT code from the EBOOT, so those 2 bytes need the generated code to change, or a profile patch.
- [INFERRED] Cyrillic comes from a replaced font on Latin character codes: the patch holds `Kluwka dlq lakrossa` ("lacrosse stick" in Russian). One string only.

## `p3p-cpk diff`: what a mod changes in the game's archives (#76, 2026-11-06)

- `tools/cpk`: `diff <mod.cpk> <base.cpk>` or `diff <mod.cpk> <image.iso> <cpk path>...` reports each file of the mod as `added`, `changed` or `same` by extracted content. It is the first step of #23: which files a fan translation replaces.
- [VERIFIED] `umd0.cpk` and `umd1.cpk` share no file name and have no names that differ only in case, so a mod can be compared with both at once. The numbers are in `docs/VERIFICATION.md`.
- [UNVERIFIED] How the game's CRI library matches names: the game reads CPK contents itself, not `core/src/vfs.cpp`. `diff` matches without regard to case and marks `case-differs`, so such a file may not load in the game.
- [UNVERIFIED] No real fan translation was compared yet: none is available locally.

## CPK tool in Zig without .NET: `tools/cpk` (#65, 2026-11-06)

- `tools/cpk` (Zig 0.17.1, host only, one 1.0 MiB executable on Windows): `list`, `extract` and `check-trace` for a CPK on the ISO or a loose `.cpk`. `experiments/cpk-check` stays as the independent oracle. The numbers are in `docs/VERIFICATION.md`.
- [VERIFIED] Same results as CriFsV2Lib on ULUS-10512: all 6,198 listed files, all 6,198 extracted files byte for byte, and the `check-trace` verdict.
- [VERIFIED] Zig 0.17.1 panics when stdout is an asynchronous pipe that fills up (Git Bash/MSYS): `.PENDING => unreachable` in `std/Io/Threaded.zig`, positional and streaming writers alike. `tools/cpk` writes stdout through `WriteFile` on Windows. `tools/bindiff` had the same panic: #74.
- [UNVERIFIED] Community `mod.cpk` files and fan translation archives: only the game's two archives and synthetic fixtures were read so far (#23).

## No report.txt writes during play on the New 3DS (#71, #66, 2026-11-06)

- [VERIFIED] User reports on #66 (New 2DS XL, 0.3.2 build 2f91246, same Samsung EVO Plus 64 GB, attached report.txt and profile_seconds.csv): a run with freezes about 5 s apart had `sd max 2656 ms`, `io 36` (last 10 s), speed 64-74 %; a run without freezes had `sd max 78 ms`, `io 0`, speed 96-99 %.
- [INFERRED] The card's write latency varies between sessions, and while a slow background rewrite runs, the game's ISO reads wait behind it. Not measured directly: no per-second CSV exists of a run with freezes.
- `platform/3ds/main.cpp`: the bottom screen still updates every 5 s, but report.txt is written only at the start of the run (build and `status : running`, before the game reads anything), on exit, and when the bottom screen is touched (through the writer thread; the PSP has no touch screen, so the game never sees it). The new row `report : touch to save, N written` replaces the blank row 5 of the report, so the other rows stay where they were. An empty `sdmc:/p3p3ds/report_live.txt` restores the write every 5 s, for runs that end without an exit (a host crash, a killed emulator).
- [VERIFIED] Azahar, unattended autotest of 1,500 vblanks, this branch: without `report_live.txt` report.txt changed only at the start and at the end (`2 written` in the final report: `booting` and the start write); with it, every 5-6 s (`6 written`). Same speed in both (83 %), so Azahar says nothing about the stall itself: its SD writes take 50 ms.
- [UNVERIFIED] The tap itself was not exercised: a click posted to Azahar's windows did not reach the game (`2 written`). The write path it uses is the one `report_live.txt` ran above, and `hidKeysDown` reports the first frame of a touch [VERIFIED] `3ds/libctru/libctru/source/services/hid.c:199,204`.
- A host crash now leaves only the start report unless `report_live.txt` is present.
- `profile_seconds.csv` (opt-in) still writes every second on the game's thread, so it can disturb a slow card itself.

## BinDiff no longer panics on a full Git Bash pipe (#74, 2026-11-06)

- [VERIFIED] Zig 0.17.1 panics when stdout is an asynchronous pipe that fills up (`.PENDING => unreachable`, `lib/std/Io/Threaded.zig`); pipes of Git Bash/MSYS are asynchronous. `p3p-bindiff --elf` with 3,000 changed sections stopped at about 73 KB with exit 3.
- `tools/bindiff/src/main.zig`: the report is built in memory and written once, through `WriteFile` on Windows. Exit codes are unchanged, also with a closed stdout (exit 2).
- [VERIFIED] The same case through `| cat` now gives the 1,083,473 bytes of the output to a file, exit 1. The new test fails with exit 3 on the build before the fix. `python tools/bindiff/check.py` passes, 15/15 CLI tests; the `x86_64-linux-musl` cross-build passes.
- [VERIFIED] Normal use was rarely affected: at most about 6.3 KB in byte mode, 919 bytes for `--elf --json` of the real EBOOT against itself.

## Builder 0.3.3 release preparation (2026-11-05)

- `platform/pc/builder/builder.rc` FileVersion and ProductVersion 0.3.3 ([#69](https://github.com/endercodezz/P3P3DS/issues/69)). Contents since 0.3.2: Builder update notice (#67), texture packs (texpack converter, PPSSPP-compatible keys, replacement on the PC and in the 3DS renderer), native game preparation (#33), host time audit docs (#50), Zig BinDiff tool.

## Builder shows when a newer release exists (#67, 2026-11-05)

- `platform/pc/builder/update_check.cpp` (version parsing, top-level `tag_name` of a GitHub releases/latest response, comparison; no network code) and the wizard (`builder_main.cpp`): on start a detached thread GETs `https://api.github.com/repos/endercodezz/P3P3DS/releases/latest` with WinHTTP (5 s timeouts, `User-Agent: P3P3DS-Builder/<version>`), and a newer tag shows a bottom-left button that opens `https://github.com/endercodezz/P3P3DS/releases/tag/<tag>`. The page URL is built from the validated tag, never taken from the response. Off with `--no-update-check` or `P3P3DS_NO_UPDATE_CHECK`; `--cli` never checks; `--check-update` prints the result; `P3P3DS_UPDATE_URL` overrides the URL for tests. The version comes from `builder.rc` FileVersion through CMake, so a release still bumps one place.
- [VERIFIED] Windows: real API: "latest release: v0.3.2; no update" in about 1 s. Local test server returning `v9.9.9` (with a foreign `html_url` and a nested `tag_name`): banner "Update: Builder 9.9.9 is available" (window capture `.tmp/upd/banner.png`), page built from the tag. Unreachable server: no banner, `--check-update` returns after about 2 s. Server log: 0 requests from `--cli`, `--no-update-check` and `P3P3DS_NO_UPDATE_CHECK=1`. Imports: system DLLs and UCRT only, plus `WINHTTP.dll`. `test_update_check` and CTest 32/32. [UNVERIFIED] Linux console Builder: only `--version`, no check.

## Texture pack format: Rust writer and C++ reader tested together (#63, 2026-11-05)

- CTest `p3p_texpack_build_rgba8` / `p3p_texpack_build_auto` run `p3p-texpack build` on `tools/texpack/tests/fixtures` (`textures.ini` there), `p3p_texpack_roundtrip` (`tests/test_texture_pack_roundtrip.cpp`) reads both packs with the runtime's `TexturePack` and compares every texel with the fixture formulas after the format's rules (header, entry order, alignment, row order, tiling, format codes, channel packing, keep-original entry). Registered only when CMake finds `cargo` (Linux CI and local builds; not the MSYS2 Windows job).
- [VERIFIED] Passes on Windows (CTest 31/31). Three deliberate format changes each made it fail and were reverted: no row flip in `build.rs` (all RGBA8 texels differ), RGB565 green shifted in `pica.rs` (RGB565 entries differ), width read from the height field in `texture_pack.cpp` (pack rejected as invalid).

## Texture packs replace textures on the PC; 3DS path built (#23, 2026-11-05)

- `core/src/ge/texture_pack.cpp`: `TexturePack` reads the New 3DS pack (`index.bin` checked: magic, version, sizes, sort order; texture data read on demand) and finds an entry in PPSSPP's lookup order; `TextureReplacer` keeps the CLUT bytes and maxSeenV state and is shared by both renderers. `SoftwareRenderer::set_texture_pack` samples the replacement with the PSP texture's normalised coordinates; PC runner `--texture-pack <dir>` prints `[TEXPACK]`. New 3DS: `GpuRenderer::bind_texture` reads a replacement straight into a `C3D_Tex` of the pack's size and format when it uploads a texture (textures narrower than 8 texels keep the original); `platform/3ds/main.cpp` opens `sdmc:/p3p3ds/textures`, the report line `texpack:` shows count, replaced uploads, KiB and read time.
- [VERIFIED] PC, Community Expansion 3x pack converted at max 512: 20M title replay 10,288 of 10,341 textured draws replaced (7 textures loaded, 0 read errors), first-battle route 6,910,728 of 8,713,539 (0 read errors), the same draws the key probe matched. Guest execution unchanged: same stop PC, same event types and counts; only `frame` event fields differ (frame hashes). Frame dumps show the pack's art in place and aligned (title logo, Dark Hour scenes, Yukari portrait, font, hospital background): comparisons in `.tmp/texpacks/cmp_*.png`, `.tmp/texpacks/compare_title.png`.
- [VERIFIED] `test_texture_replacement`: pack index parsing, lookup with the CLUT-only fallback, keep-original entries, RGBA8/RGB565 decode with bottom-up rows, rejection of bad magic, unsorted entries, wrong data size and non-power-of-two sizes. CTest 28/28; devkitARM build of `p3p3ds.3dsx` passes.
- Test files for the New 3DS path: `.tmp/texpacks/for_3ds/` (`p3p3ds.3dsx`, `p3p3ds/textures/` = the pack at max 256, 302 MB).

## New 3DS texture pack format: `p3p-texpack build` (#56, 2026-11-05)

- [VERIFIED] In the Community Expansion 3x pack every replacement matched on the battle route is a uniform multiple of the full PSP texture (192 checked: 166 at 3x, 23 at 2x, 3 at 4.5x; same aspect ratio, not cropped to maxSeenV). So a replacement can be stored at any power-of-two size with that aspect ratio and sampled with the PSP texture's normalised coordinates.
- `build` (`tools/texpack/src/build.rs`, format documented there): `index.bin` (magic `P3TXPACK`, version 1, ignoreAddress flag, 32-byte entries sorted by key: data offset/size, width, height, citro3d texture format) + `textures.bin` (PICA200 data, 128-byte aligned, rows bottom-up like the 3DS renderer's uploads, `tiled_row` in `platform/3ds/gpu_renderer.cpp`). Box downscale with premultiplied alpha to at most `--max-size` per side (default 512); RGB565 if opaque, RGBA5551 if alpha is only 0/255, else RGBA4.
- [VERIFIED] The 3x pack converts in 52 s (max 512, 12 threads): 4,580 textures (10 skipped: files missing from the pack), 871,815,168 bytes; RGBA4 2,813, RGB565 1,673, RGBA5551 94. With `--max-size 256`: 301,750,272 bytes, 27 s. The ATLUS logo entry decodes back to the expected image (512x256 RGB565). `cargo test` 14/14 (sizes, box filter, alpha formats, index layout, alignment, row order).
- Next: read the pack in the runtime and replace textures, first in the PC renderer (frame dumps), then on the 3DS (#23).
## Optional BinDiff host CLI in Zig (#59, 2026-11-05)

- [VERIFIED] `tools/bindiff/src/diff.zig::{compare,parseElf,compareElf}` and `src/main.zig::run` implement positional byte ranges/counts and ELF32 little-endian MIPS/PSP PRX header/segment/section comparison, text/JSON output and exit codes 0/1/2. Metadata entries are paired by table index, without relocation normalization or function matching. The runtime and CMake build do not depend on Zig.
- [VERIFIED] Zig is pinned to 0.17.1 (`tools/bindiff/zig-version`, `build.zig`). `python tools/bindiff/check.py --zig <compiler>` passed format checking, 4 Debug and 4 safe unit tests, safe compilation and 14 CLI regression tests on Windows. The CLI tests compare repeated JSON bytes and use a seeded positional oracle, malformed ELF/PRX, NOBITS, Unicode paths, limits and output errors. `.github/workflows/ci.yml::bindiff` runs the same checks on Windows/Linux with pinned official archive SHA-256 verification.
- [VERIFIED] Separate no-game Windows Release host build succeeded; after merging `origin/master` (`0b4845e`), `ctest --test-dir build/host -j6 --output-on-failure --no-tests=error` reported no failures: 19 tests passed, 6 skipped for missing game/reference fixtures. All BinDiff checks passed again. A local ULUS-10512 ELF self-comparison returned 0 with no changes (5,849,468 bytes, 3 segments, 54 sections). Evidence under `.tmp/bindiff-worktree/.tmp/`: `ctest-bindiff-merged.log`, `bindiff-check-merged.log` and `bindiff-evidence/real-elf.json`.
- [VERIFIED] The exact Windows CI helper path, `python tools/bindiff/check.py --download`, verified the official archive, extracted it and passed all checks (`.tmp/bindiff-worktree/.tmp/bindiff-check.log`). A safe `x86_64-linux` cross-build also passed (`.tmp/bindiff-worktree/.tmp/bindiff-linux-build.log`). [UNVERIFIED] Linux execution until the new CI matrix runs. Next step: inspect both BinDiff CI jobs; no runtime frontier change is claimed.
- [VERIFIED] The first Windows CI checkout failed `zig fmt --check` because of CRLF conversion. `.gitattributes` now pins LF for `tools/bindiff/**`; `git -c core.autocrlf=true checkout-index --prefix=.tmp/bindiff-eol/ -- <Zig sources>` followed by `zig fmt --check` passed, and all BinDiff tests passed again (`.tmp/bindiff-worktree/.tmp/bindiff-check-eol.log`). The formatter gate remains enabled.

## PPSSPP-compatible texture keys find a real P3P pack (#23, 2026-11-05)

- `core/src/ge/xxhash.cpp` (XXH32/XXH64 from the specification) and `core/src/ge/texture_replacement.cpp`: the texture key PPSSPP packs use, reproduced from PPSSPP's behaviour (`references/ppsspp/GPU/Common/TextureCacheCommon.cpp`, `TextureReplacer.cpp`; behavioural reference only). cachekey = (address << 32 | TEXSIZE & 0xF0F) ^ CLUT hash; CLUT hash = XXH32 of min(last load + start index bytes, largest load) palette bytes, seed 0xC0108888, xored with the CLUTFORMAT command word including its 0xC5 byte; data hash = low 32 bits of XXH64, seed 0xBACD7814, row-wise when the buffer is wider, maxSeenV rows for 512-tall textures; lookup order with zeroed-part fallbacks. PC runner: `--texture-keys <file>` (keys from `p3p-texpack keys`) and `--texture-keys-report <csv>` wrap the renderer and report matches; nothing is replaced yet.
- [VERIFIED] With the 2021 Community Expansion 3x v3.0 pack (4,590 keys, `ignoreAddress = true`; downloaded to `.tmp/texpacks/`, not tracked): 20M title replay 10,288 of 10,341 textured draws matched, 7 of 7 textures outside VRAM; the 52 unmatched textures are all render targets in VRAM (0x04000000/0x04088000), which PPSSPP does not replace. First-battle route (`first_battle.txt`, 100M dispatches, 1,005 s): 192 pack textures matched by exact key (6.91 M of 8.71 M textured draws), including CLUT4/CLUT8 2D art, fonts and 3D model textures; every texture of the pack folders seen on the route matched (Dorm Roof 12/12, Orpheus F 5/5, Thanatos 6/6, Title Screen 6/6). Report: `.tmp/texpacks/battle_keys.csv`.
- [INFERRED] The 46 unmatched RAM textures of that route (1.75 M draws, mostly 32x32-64x64 CLUT model textures in transform mode) are not in the pack. One 256x512 texture matched only once maxSeenV reached 512: PPSSPP updates maxSeenV on its rehash schedule, this code on every draw, so first-use keys of 512-tall textures can differ.
- [VERIFIED] `test_texture_replacement`: 42 XXH32/XXH64 vectors from the xxhash-rust crate, key parsing, lookup order, CLUT bytes rules, row-wise and maxSeenV hashing. CTest 28/28. The 20M replay event SHA-256 stays `1a5f566002148933...` with and without `--texture-keys`.
- Next (#23, #56): pack format for the 3DS (keys + converted textures) and the lookup in the 3DS renderer.

## Texture pack converter prototype in Rust (#56, 2026-11-05)

- [VERIFIED] Existing P3P texture packs are PPSSPP packs (`textures.ini`, `hash = xxh64`, `ignoreAddress = true`, PNG; 3x/6x upscales in the 2021 Community Expansion), from the PPSSPP forum threads linked in #56. The 3DS limits (1024x1024, no palettes, 6 MiB cache budget, 1,501 KiB linear memory free in battle) mean packs must be converted on the PC; the runtime lookup is #23.
- `tools/texpack` (Rust 1.98.0 pinned, `png` crate, build output in `build/texpack`): `inspect` parses `textures.ini` by PPSSPP's documented behaviour (`references/ppsspp/GPU/Common/TextureReplacer.cpp`, behavioural reference only) and reports missing, unreadable, non-PNG and over-1024 files and `..` paths; `encode` writes PICA200 texture data for rgba8/rgb8/rgb565/rgba5551/rgba4.
- [VERIFIED] `encode` is byte-identical to devkitPro `tex3ds -r -z none` for all 40 fixture cases (8 synthetic images: every 8-bit value per channel, alpha patterns, non-power-of-two 24x10 and 5x3, RGB, grey, grey+alpha; 5 formats). Found by the fixtures: tex3ds stores texels with alpha 0 as transparent black and truncates channels (`v >> (8 - bits)`). `cargo test --locked` 9/9, `cargo clippy -- -D warnings` clean. Malformed PNG (empty, truncated, not PNG) is rejected without a panic. CI regenerates the fixtures with the container's `tex3ds` and fails on a difference.
- [UNVERIFIED] Not run on a real community pack (not downloaded). ETC1/ETC1A4, downscaling, the pack output format and PPSSPP-compatible keys in the runtime are open (#56, #23).

## Game preparation uses the Builder's C++ ISO -> ELF path (#33, 2026-11-05)

- `platform/pc/builder/game_prep.{hpp,cpp}` (`prepare_executable`): PARAM.SFO identity, EBOOT.BIN decryption and the reference SHA-256 check, used by the Builder's `Pipeline::decrypt` and by the new host command `p3p_prepare_elf`. `tools/prepare_game.py` delegates identity and decryption to `build/p3p_prepare_elf` when it exists (`$P3P_PREPARE_ELF`, `--native-tool`), re-hashes the returned ELF itself, and keeps its Python implementation as the fallback (`--python-only`). Asset extraction stays in Python.
- [VERIFIED] Windows Release: a full `prepare_game.py` run through the native tool and one with `--python-only` produced the same 10 files (manifest SHA-256 `602f0c5b3db33a116ea644e732ab1f9e014ff410f41f892f6407ec63a87c045c`) and the same log apart from the destination path; 36.9 s and 39.0 s. A configure without `profiles/p3p/game/eboot.elf` ("building without the game-derived targets") built `p3p_prepare_elf`, and `--check-only` through it verified `be2abbd4...`.
- [VERIFIED] `tests/test_prepare_game.py` compares both paths on synthetic images (not an ISO, no PARAM.SFO, wrong DISC_ID, no EBOOT.BIN, override with a wrong hash, usage error) and, with the local ISO (`P3P_LOCAL_ISO`, set by CTest), compares the `--check-only` output line by line. `test_psp_eboot` checks that `prepare_executable` returns the same ELF as `decrypt_eboot` and the reference encrypted EBOOT.BIN SHA-256. CTest 27/27. [UNVERIFIED] Linux.
- [VERIFIED] Builder CLI from a package built with this change: the `.3dsx` is byte-identical to the one built before it (SHA-256 `936c38ec78075c84...`, 47,193,444 bytes). That run chose 1 parallel job (low free RAM) and took 1,258 s, against 282 s with 7 jobs earlier the same day; see #47.

## Host time audit: no measured case for Rust (2026-11-05)

- [VERIFIED] Clean Builder run 282 s: devkitARM GCC 252.1 s (89.4 %), link 19.6 s, our decryption and generation 8.5 s together. CTest 27/27 in 57 s, 50 s of it `p3p_interpreter_differential`. 20M PC replay 52 s (29.5 s without rasterization), event SHA-256 unchanged (`1a5f5660...`). See the [verification record](VERIFICATION.md#host-time-audit-and-rust-candidates-50-2026-11-05).
- [INFERRED] No host stage is limited by the language of P3P3DS code; host tooling stays in C++ and Python. Follow-ups: Builder compile time [#47](https://github.com/endercodezz/P3P3DS/issues/47), interpreter differential test [#48](https://github.com/endercodezz/P3P3DS/issues/48), PC runner host time [#49](https://github.com/endercodezz/P3P3DS/issues/49).

## Builder 0.3.2 release preparation (2026-11-05)

- [VERIFIED] Windows Release built from the combined 0.3.2 fixes. The rebuilt Builder reports FileVersion and ProductVersion 0.3.2. `ctest --test-dir build -j6 --output-on-failure --no-tests=error` passed 27/27 (`.tmp/release-032/ctest.log`).
- [VERIFIED] The startup logo fix is in `4d198db`. Azahar frame dumps show the restored logos, and the maintainer reported that they work on console in [#5](https://github.com/endercodezz/P3P3DS/issues/5). Scene fades remain tracked in [#3](https://github.com/endercodezz/P3P3DS/issues/3).

## Savedata rejects unsafe guest path components (2026-11-05)

- [VERIFIED] `core/src/hle/savedata.cpp` validates components before accessing slot paths, including list entries, the list fallback, and the nested SIZES lookup. `tests/test_savedata.cpp` rejects separators, dot segments, drive syntax and empty delete names, preserves the populated slot on rejection, and deletes that slot for a valid request. Error values use uOFW's `SCE_UTILITY_SAVEDATA_ERROR_*_BAD_PARAMS` constants (`references/uofw/include/utility/utility_savedata.h`). [INFERRED] The mode-specific result is appropriate for these rejected paths. No matching PSP hardware transcript for these inputs was run.
- [VERIFIED] Windows Release build, CTest 27/27 and stable bootstrap passed. Both 20M-dispatch replays reached `0x08A87150` at the dispatch budget and matched the pre-change events at SHA-256 `1a5f566002148933522c869ed3febb9eae3d652764501d20e8437b3b1898e605` (`.tmp/savedata-names-13/{run1,run2}.json`; command in `.tmp/verify-runtime-sprint.ps1`).

## Release packages depend on host tests (2026-11-05)

- [VERIFIED] In `.github/workflows/release.yml`, Windows and Linux build the host tests and run CTest before packaging. Publishing depends on both packaging jobs. Parsed the workflow to verify job dependencies and step order. Local Windows Release CTest passed 27/27 (`.tmp/release-gate-25/ctest.log`).

## Event-flag timeouts report the hardware outBits values (2026-11-05)

- [VERIFIED] `sceKernelWaitEventFlag` leaves `outBits` alone for an immediate zero timeout and copies the current flag bits when a queued wait expires. The focused ThreadMan test covers a zero timeout and a real AND|CLEAR timeout. With the same test-only status observer and root-thread exit in both runs, `wait.prx --wait-for-exit` went from 18 to 11 mismatches out of 44, with the first 30 lines identical to hardware after the fix. The remaining differences are the delete case and a later scheduling sequence that exhausts the diagnostic budget. The transcript and baseline comparison are in `.tmp/event-flag-timeout-9/`.
- [VERIFIED] Windows Release build, CTest 27/27 and stable bootstrap passed. The two 20M-dispatch replays reached the budget at `0x08A87150` and matched the pre-change events at SHA-256 `1a5f566002148933522c869ed3febb9eae3d652764501d20e8437b3b1898e605` (`.tmp/event-flag-timeout-9/{run1,run2}.json`).

## Production AUTO generator filters VFPU regex candidates (2026-11-05)

- [VERIFIED] On Windows Release, fresh diagnostic generation took 9.26 s with the C++ literal filter and 40.31 s with the pre-change generator (one run each). The release-mode output also matched. In each mode all 240 files matched the original by filename and SHA-256. The incremental build rewrote 0 of 237 generated units. See the [verification record](VERIFICATION.md#production-vfpu-prefilter-38-2026-11-05).
- [VERIFIED] Release build, `ctest --test-dir build -j6 --output-on-failure` (27/27) and `--verify-bootstrap --max-dispatches 100000` passed. Two runs with `--run-until-blocker --max-dispatches 20000000 --ms0 .tmp/issue27/ms0 --mods .tmp/issue27/mods --dump-events <path>` reached the dispatch budget at `0x08A87150`. Both event dumps match the pre-change replay at SHA-256 `1a5f566002148933522c869ed3febb9eae3d652764501d20e8437b3b1898e605`. Logs and dumps: `.tmp/vfpu-production/`.

## Missing test fixtures and replay failures are reported (2026-11-05)

- [VERIFIED] Windows Release CTest passed 27/27. The source-root SAS test compared 53/53 ADSR curves. Direct runs without the required fixtures returned skip code 77 for SAS, graphics and EBOOT after their independent checks. MPEG runs the independent ring-buffer checks before the PMF check.
- [VERIFIED] `replay_check.sh` failed on the first invocation of the runner with an invalid option even when both event and WAV files already existed with identical bytes. Build, CTest and negative replay evidence: `.tmp/test-skips-26/`.

## Async file open reports driver errors on completion (2026-11-05)

- [VERIFIED] uOFW `src/kd/iofilemgr/iofilemgr.c::open_iob` resolves the device before scheduling `open_main`. Its async worker marks a failed open for release, and `do_get_async_stat` returns the result before freeing the descriptor. `test_iofilemgr` verifies that an unknown device still fails immediately and a missing file on a mounted device returns a pending fd, then reports sign-extended `0x80010002` in the 64-bit async result and releases the fd.
- [VERIFIED] Windows Release build, CTest 27/27 and stable bootstrap passed. Both 20M-dispatch replays matched the original event file at SHA-256 `1a5f566002148933522c869ed3febb9eae3d652764501d20e8437b3b1898e605` and reached `0x08A87150` at the dispatch budget. Evidence: `.tmp/async-open-result-10/`. The title replay did not exercise async opens.

## Host recompiler experiment: typed aligned-memory lowering (2026-11-04)

- [VERIFIED] On Windows, three runs each of the instrumented baseline, direct C++ emission and Rust emission produced the same 240 files as the unmodified PSPRecomp. The baseline spent a median 2.31 s on the aligned-memory pass and 28.41 s on VFPU lowering out of 37.26 s wall. See the [verification record](VERIFICATION.md#psprecomp-auto-lowering-benchmark-34-2026-11-04).
- [VERIFIED] `ctest --test-dir build -j6 --output-on-failure` passed 27/27 on the existing Windows Release build, including decoder compatibility, interpreter differential and bootstrap smoke. Log: `.tmp/psprecomp-34/ctest.log`.
- [INFERRED] The measured Rust integration offers no established advantage for this pass. Keep the production emitter in C++. A future host-codegen task can break down the VFPU rewrites individually.
## Builder AOT layout and runner mod paths use the P3P profile (2026-11-04)

- [VERIFIED] `profiles/p3p/config/aot_layout.cmake` supplies the load base, span and count to CMake and to the Builder through its configured header. The PC and New 3DS runners use the mod alias in `profiles/p3p/config/mod_paths.hpp`, from `p3p/p3p-patches/ULUS10512.ini:6-9`.
- [VERIFIED] Windows Release build, `ctest --test-dir build -j6 --output-on-failure` (27/27), `python tools/verify_aot_layout.py build/generated/auto 237 16384`, stable bootstrap and devkitARM `cmake --build build/3ds --target p3p3ds_objects -j4` passed.
- [VERIFIED] Two PC runs with `--run-until-blocker --max-dispatches 20000000 --ms0 .tmp/issue27/ms0 --mods .tmp/issue27/mods --dump-events <path>` and the pre-change run all reached the dispatch limit at `0x08A87150`. Their event dumps (`.tmp/issue27/baseline.json`, `run1.json`, `run2.json` in the same directory) share SHA-256 `1a5f566002148933522c869ed3febb9eae3d652764501d20e8437b3b1898e605`. No new execution blocker was observed.

## Host VFPU code generation experiment (2026-11-04)

- [VERIFIED] The PSPRecomp AUTO VFPU pass took 29.75 s in the baseline, 0.84 s with a C++ literal prefilter and 0.36 s with a Rust parser (medians of three Windows runs each). All 240 outputs matched the unmodified generator in every run. See the [verification record](VERIFICATION.md#vfpu-text-lowering-comparison-36-2026-11-04).
- [VERIFIED] `python tools/verify_aot_layout.py .tmp/vfpu-lowering/rust-block3 237 16384` passed. `ctest --test-dir build -j6 --output-on-failure` passed 27/27 on the existing Windows Release build. Log: `.tmp/vfpu-lowering/ctest.log`.
- [INFERRED] The C++ filter offers most of the measured improvement. The next production candidate is the C++ filter with byte parity and the existing generator verification gates.

## Known issues tracked on GitHub; issue -> pull request workflow (2026-11-04)

No runtime change; the frontier is the same as in the entry below (logo fix 4d198db in master, not released).

- Every known issue and roadmap step is a GitHub issue: start logos #5, culling #6, SysMem stacks #7, mutexes on owner exit #8, event-flag `outBits` #9, `sceIoOpenAsync` #10, GE callbacks/signals #11, FPU/VFPU edge cases #12, save-name validation #13, sound #14, virtual-time policy #15, battle speed #16, field speed / UMD read latency #17, `Runtime::functions_` memory #18, opening movie #19, PSP save compatibility #20, `.cia` #21, devkitPro detection #22, mods #23, Old 3DS #24, release workflow without tests #25, partial test skips #26, game-specific values outside the profile #27; earlier user reports #3 (transitions) and #4 (portrait fringe). The defects of the code review below keep their evidence here; the issues link back to it.
- CLAUDE.md / AGENTS.md section 16 and the `p3p3ds-commit` skill: work goes issue -> branch -> pull request into `master` (`Closes #n`); no direct push to `master`; merges with a merge commit by the maintainer's decision.

## Logos at start: stale texture binding after a present (2026-10-12)

- [VERIFIED] (Azahar, maintainer's 0.2.6 frame dumps of 2026-10-05, build c4060fc) the logos were already missing in 0.2.8-era builds: the top screen at vblank 300 is all black, while the PC runner shows the ATLUS logo there (displayed frames 70-140 = about vblank 236-420). Not a regression of the GE thread. The maintainer's 0.3.0 report at vblank 207 was taken before the logos (the loading screen with the blue diamond, frames 0-60), so its `tex 0 up 0` says nothing about them.
- New diagnostic: an empty `sdmc:/p3p3ds/gpu_trace.txt` writes the first 1,200 presents and every screen-space draw (target, CPU upload, texture and its decoded contents, blend, alpha and depth test, scissor, first vertices) to `sdmc:/p3p3ds/gpu_trace.log` (`GpuRenderer::set_trace`).
- [VERIFIED] Trace in Azahar: per frame five clear-mode sprites, an opaque black quad (z 50000), the logo (through-mode strip, CLUT4 512x256, decoded contents identical to the PC: 9,320 coloured texels, alpha 255, modulate, blend SRC_ALPHA / 1-SRC_ALPHA, no tests, colour mask 0) and a fading black overlay; all emitted with correct vertices. The untextured loading diamond is visible, the textured logo is not.
- [VERIFIED] Cause, by experiment in Azahar (frame dumps every 30 vblanks): disabling blending, or replacing the colour or alpha combiner, each brought the logo back, and every one of these experiments also forced `C3D_TexBind` again. `present()` draws through `blit()`, which binds the render target's texture to unit 0; the next draw (a clear) made the state valid again without binding a texture; the logo then used the same texture as in the previous frame (`tex == bound_tex_`), so `C3D_TexBind` was skipped and the GPU sampled the black render target. Introduced with the GPU state cache in 3c1f54c (first released in 0.2.8).
- Fix (`platform/3ds/gpu_renderer.cpp` `blit`): `bound_tex_ = nullptr` after its bind. Azahar frame dumps now show the loading diamond (vblank 120-180), ATLUS (240-360), CRIWARE (420-540) and the title (690). [INFERRED] Any frame whose first textured draw reused the texture of the previous frame's last textured draw was affected, not only the logos; candidates: fades and transitions (issue #3). CTest 27/27. Not released yet.

## Report written off the game's thread; new targets cleared (2026-10-11)

- [VERIFIED] User report attached to issue #3 (New 2DS XL, 0.3.0 build f23bc87, 3 minutes from start): `speed 36%`, `ui 58.6` (last 10 s) / `62.2` (run average), `aot 8`, `idle 31`, `fps 30.0` between stalls. On the maintainer's console the same build shows `ui 0.7-0.8`. `ui` covers only the report every 5 s: building the text, the bottom screen and rewriting `sdmc:/p3p3ds/report.txt` (`profile_seconds.txt` absent). [INFERRED] On that SD card one `fopen`/`fclose` rewrite takes about 3 s, and the game stood still for it every 5 s.
- `platform/3ds/main.cpp`: the periodic report is posted to a writer thread on core 0 below the game's priority (a newer report replaces one not yet written); the final report at exit is still written directly after the thread stops. The report shows the longest rewrite so far: `linear free : N KiB  sd max M ms`.
- `platform/3ds/gpu_renderer.cpp` `target_for`: a new render target is filled black (`C3D_FrameBufClear`, queued before the frame's draws) instead of keeping what the previous application left in VRAM. [UNVERIFIED] whether this removes the garbage at start and in transitions (issue #3): the first draw into a target already starts from the guest framebuffer, so the garbage may come from elsewhere.
- Verified: `.3dsx` builds, CTest 27/27. Released as 0.3.1.
- [VERIFIED] Hardware, same user (issue #3, build be4e522, 4.5 minutes): `speed 97%` (last 10 s and run average 99 %), `ui 0.0`, `sd max 2575 ms`: one rewrite of report.txt still takes 2.6 s on that card, now without stopping the game. The user reports the freezes gone and transitions now black on hardware as in Azahar (no more garbage). [VERIFIED] the garbage was uninitialized VRAM of a render target.
- Open after 0.3.1: the ATLUS and CRIWARE logos are still not shown (black); fixed below.

## Hardware: GE on core 2, battles at 16-25 fps (2026-10-11)

Maintainer, New 2DS XL, build 7eabbb8 (the report shows `build b073247`: the build id is taken when CMake configures, not at each build), 7.6 minutes from start through the first days and the first battle. Files: report and five photos of the screens (not tracked).

- [VERIFIED] Core 2 is usable by the `.3dsx` under the Homebrew Launcher and runs in parallel: `cores : core2 ok, parallel x1.98, GE on core2`.
- [VERIFIED] Speed (maintainer's observation and bottom-screen photos): dorm 28-30 fps, dialogue scenes 30 fps most of the time, battle 16-25 fps. Photos: Yukari's Evoker 21.9 fps / 66 % (`aot 63 hle 15 ge 13`, `gpu thd: busy 57 wait 4.3`), the protagonist's Evoker 25.9 fps / 86 % (`aot 70`, `busy 65 wait 0.4`), battle command menu 19.0 fps / 63 % (`aot 66`, `busy 56 wait 0.2`). Final report: run average 90 % of real time, 24,583 vblanks, `vtx: cache hit 100%`, `runs : 6591k draws in 193k runs`, linear free 1,501 KiB. For comparison 0.2.7 on hardware: battle 5-7.5 fps, 18-25 %.
- The game's thread rarely waits for the worker (`wait` 0.0-4.3 % of the time) and the worker is busy 56-65 %: the battle is now bound by the game's own code (`aot` 63-70 %), not by the renderer. [INFERRED] Next gains in battle come from the game code (AOT output, HLE call cost), not from the GE.
- [VERIFIED] New defect: the logos at start are replaced by a gray screen with stripes of old video memory (tiled pictures left over from the Homebrew Launcher, same look as issue #3 on hardware); after them the game continues normally. Report at that moment: vblank 207, `draws 322`, `tex 0 up 0`, `present gpu 54 cpu 99 same 53`. Not seen with the GE on the main thread (0.2.9). [UNVERIFIED] cause: a render target presented on the GPU path (`gpu_seq > cpu_seq`) before it holds the picture, i.e. the order of CPU-write notes and draws differs once they are queued for the worker. Next step: the same start with `sdmc:/p3p3ds/no_gpu_thread.txt` to confirm it is the worker, then a frame log of the first 300 vblanks.
- Released as 0.3.0.

## GE back end on core 2 (2026-10-11)

- [VERIFIED] Azahar run of build 9f2dc29 (maintainer, 2026-10-10): `cores : core2 ok, parallel x2.00`. Same run: Evoker scenes 16.3 fps / 54 % and 13.5 fps / 35 %; in the battle proper (Orpheus attacking) 9.3 fps / 34 %, `ge` 33-36 %, `prep` 17-20 %.
- [VERIFIED] Overlap available (PC production build, battle window vblank 22165-32165, new `--profile` counters): the guest time between a `sceGeListEnQueue` and the game's next `sceGeDrawSync` is 47.1 % of the host time (5,000 windows, one per frame); GE finish callbacks take 0.1 %. [INFERRED] On the 3DS the renderer (about 36 % of the battle) can mostly run beside the game: about 1.4x, battle 34 % -> about 47 %, Evoker 54 % -> about 75 % speed.
- `core/include/p3p3ds/ge/async_renderer.hpp`: `AsyncRenderer` wraps a `GeRenderer`. The GE command processor stays on the game's thread (list parsing is 1-2 %; signals, callbacks and `sceGeGetCmd` need its state) and queues a snapshot of the GE registers and matrices when `state_version` changed, the CLUT when its hash changed, and each draw / transfer / sync; a worker replays the queue (single-producer single-consumer byte ring, release/acquire indices) into the real renderer. New `GeRenderer::drain()`, called by `GeManager::sync` (`sceGeDrawSync` / `sceGeListSync`): the game's thread waits there until the worker is done, as the PSP GE would be. Without a worker every call goes straight through.
- 3DS (`platform/3ds/main.cpp`): the worker runs on core 2 when the start probe reported `core2 ok` and `sdmc:/p3p3ds/no_gpu_thread.txt` is absent; everything that touches citro3d goes through it (present posted per vblank, CPU writes to EDRAM posted at most once per 64 KiB block between other queued work, frame dumps read once the worker is idle, the queue drained before `aptMainLoop` and at exit). Report: `cores : ... GE on core2|core0` and ` gpu thd: busy B wait W` (worker busy share; the game's thread waiting for it, counted in `hle`); `draw:` and `vtx:` are then the worker's steps.
- [VERIFIED] PC runner `--ge-thread` (software renderer behind `AsyncRenderer` on a `std::thread`, drained after every list): `new_game.txt` 60M dispatches gives the same events and WAV as the direct path (`055626D9...`, `22532254...`); the first battle route with rasterization from vblank 21000 to 24000 gives byte-identical event dumps (`7D4CF4A5...`, 11,918 frame hashes, 1,517 of them rendered battle frames). `test_ge_geometry`: 6,000 random draws, state and CLUT changes, transfers, syncs and posted calls through the smallest queue (many wraps) replay exactly as direct calls. CTest 27/27, `--verify-bootstrap` PASS, `.3dsx` builds.

## Old 3DS: stops at start, out of memory (2026-10-11)

- [VERIFIED] Maintainer, original Old 3DS, release 0.2.9 (build fa6e196), photo of the bottom screen: APPLICATION region 65,536 KiB, heap 9,468 KiB after the code is loaded (34 KiB in use), linear free 10,713 KiB; the runtime then fails to allocate 33,554,432 bytes (the 32 MiB PSP RAM) and stops with "Out of memory creating the runtime (std::bad_alloc)". The failure is the intended clean stop, not a crash.
- This confirms on hardware the estimate in `NEXT_STEPS.md` ("Old 3DS / 2DS"): about 112 MB of application memory are needed (code now about 41 MB after the AOT view change, 32 MiB PSP RAM, about 10-15 MB of function tables), the Old 3DS gives 64 MB by default and at most 96 MB. Even with 96 MB it would also run its CPU at 268 MHz without L2 cache, about a third of the New 3DS. [INFERRED] It needs a different approach (compile only hot code ahead of time, interpret the rest), not tuning.

## Game code: local AOT memory view (2026-10-10)

The game's own code (`aot`) is the largest share of the battle (45 % in Azahar, 0.2.9) and stays on the main thread whatever happens to the GE.

- [VERIFIED] GE list parsing is not worth optimising: the battle window (vblank 22165-32165, PC production build) executes 26.4 M GE commands = about 5,300 per frame, about 49 us per frame on the PC (9 ns per command); [INFERRED] about 1-2 % of the time on the 3DS, not 8 % as estimated from `sceGeListEnQueue` minus `ge` (that difference is mostly run filling in `sync()` and the finish callback's guest code). New: `[PROFILE] ge commands=` on the PC runner (`HostProfile::ge_commands`).
- Generated units took the AOT memory view by reference and the compiler reloaded its base and limits after every guest store (a store through `uint8_t*` may alias it). Now each unit entry copies it into a local (`const GuestMemory::AotFastView aot_mem = aot_mem_ref;`, minimal patch in `recomp/PSPRecomp/tools/codegen_main.cpp`; chained calls still pass the shared view). 3DS, the Builder's compile flags and the PC production build also define `PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH` (the `PSPRECOMP_WATCH_WRITE` debug watch reads an environment variable, always empty on the 3DS; VRAM stores keep their observer on the slow path).
- [VERIFIED] 3DS ELF `.text` 44,567,648 -> 40,914,544 bytes (-8.2 %, about 3.5 MiB more free memory). PC production battle window 4.31 / 3.94 s -> 3.83 / 3.67 s (two runs each, noisy). `new_game.txt` 60M replay unchanged (events `055626D9...`, WAV `22532254...`), `--verify-bootstrap` PASS, CTest 27/27 (`psprecomp_tests` expects the new parameter name).

## Second CPU core: availability probe (2026-10-10)

Before moving the GE back end to another core (estimate: at most about 1.6x in battle, since the game code and GE list parsing stay on the main thread [INFERRED]), the runner checks at start whether the `.3dsx` can create a thread on core 2 (else core 1 with `APT_SetAppCpuTimeLimit(30)`) and whether it really runs in parallel: the same busy loop alone, then on both threads at once; `parallel = 2 x alone / together` (2.0: a real second core, 1.0: time-shared, as an emulator may do). Shown as `cores :` in the report and on the loading screen.

## Runs of contiguous model draws (2026-10-10)

For the per-draw cost of the battle (about 2,000 model draws per frame, median 4 vertices).

- [VERIFIED] (Azahar, maintainer, build 988c0af): the protagonist's Evoker scene 15.8-16 fps / 52-53 % speed (was 14-15 fps / 45-48 %), Yukari's Evoker 38 % speed (was 31 %); `sceGeListEnQueue` 25.7 ms per frame in the battle (was 32.4 ms), `vtx` 9.6 % (was 30.1 %); `runs : 2117k draws in 62k runs` (34 draws per run), vertex cache 202 sources, 100 % hits. Screenshots show the models intact. `hle` rose from 11 to 20 % because filling a run now happens in `sync()` at the end of the list, outside the renderer's sampled scope. Released as 0.2.9.

- Azahar run of the cheaper-profiling build (maintainer, 2026-10-10): Yukari's Evoker 11.3 fps / 31 % speed (10.9 / 29 % before), hle 21 -> 11 %; the protagonist's Evoker 14-15 fps / 45-48 %, ge 40, aot 40, idle 7; `draw: prep 6.6 vtx 30.1`, `fill 15.6`. Per second (`profile_seconds.csv`): one `sceGeListEnQueue` costs a median 6.1 ms where ge < 15 % and 33.1 ms where ge >= 35 % (correlation with ge 0.75): list execution is synchronous, so the renderer's per-draw work is inside it, and on the PSP it would overlap the CPU. [INFERRED] the fine `draw:` shares are inflated in Azahar (every timing read is an SVC, which the emulator may use for its own events); fps and speed are the reliable figures.
- [VERIFIED] PC draw log: consecutive non-indexed model draws read consecutive guest memory (vertex address +72 bytes = 4 vertices x 18 per draw).
- `core/include/p3p3ds/ge/model_batch.hpp`: `append_triangles` (strip/fan unrolling shared by both paths) and `ModelRun`. `gpu_renderer.cpp`: a non-indexed, non-morph model draw whose vertices start where the open run ends (same vertex type and material) only appends its indices; the run's block (up to 1,024 vertices reserved) is filled once when the run ends, through the vertex cache (one lookup and one copy per run). A run ends at the next draw that does not continue it, before any other arena allocation, when the batch is submitted, before a block transfer, and when GE execution returns to the guest (new `GeRenderer::sync()`, called at the end of `GeManager::pump` and before a finish callback), so vertices are read before the CPU can change them. Indexed and morphing draws keep the per-draw path. Report: `runs : N draws in M runs`.
- [VERIFIED] `test_ge_geometry`: 400 random draws (lists, strips, fans; random breaks of the vertex address) give, corner by corner in guest memory, the same triangles through runs as converted one by one, with fewer than half as many runs as draws; `ModelRun::continues` checks end address, room, vertex type and material.

## Battle: what the vertex cache did, cheaper profiling, where HLE time goes (2026-10-09)

Maintainer's Azahar run of the vertex-cache build (first Shadow battle, report "last 10 s"): 7-10 fps, speed 29-31 %, aot 33 hle 21 ge 36 idle 8; draw: prep 6.6 vtx 23.7 unif 1.3 sub 0.5; `vtx: fill 12.6 cache hit 100%`; vcache 1,727 KiB, 3,442 sources, 941k hits, 4k misses, 0 volatile. Dorm 18-21 fps (cache not involved: through mode, hit 0 %; no Azahar dorm figure of 0.2.8 to compare with).

- [VERIFIED] The cache works (100 % hits) but `vtx` fell only from 26.5 to 23.7 %: the battle is about 1,975 draws per displayed frame with a median of **4 vertices** (mean 6.4; PC draw log of two battle frames, `--draw-log`, which now also prints the vertex and index addresses `va=`/`ia=`). The unpack of so few vertices was never the main cost; per-draw work is. [WRONG] the earlier reading "26.5 % = vertex unpack" (`vtx` holds all per-draw vertex work).
- [VERIFIED] 3DS profiling read `steady_clock` (an SVC plus 64-bit software divisions) twice per HLE call and per GE primitive. Now: raw system ticks (`RuntimeProfile::clock` / `HostProfile::clock`, converted to seconds only for the report), every HLE call still timed (waits and presents inside calls make sampling unreliable), GE primitives timed one in 8 (`SampledProfileScope`).
- [VERIFIED] HLE calls in the battle window (PC production build, vblank 22165-32165 of `first_battle.txt`, histogram difference): 4.16 M calls = 24,960 per game second, **87.6 % `sceKernelCpuSuspendIntr` / `sceKernelCpuResumeIntr`** (10,929 pairs per game second, about 360 per frame), then `sceKernelGetSystemTimeLow` 817/s, `sceAudioOutputPannedBlocking` 689/s, lwmutex lock/unlock 404/s each.
- [VERIFIED] HLE time by import in that window on the PC (`--profile`, new per-import list; inclusive times): `sceGeListEnQueue` 10.1 % of host time (91 us per call, one per frame: GE list execution, the renderer's own share 3.9 %), `sceAudioOutputPannedBlocking` 5.1 %, Suspend/ResumeIntr 3.6 % together (0.05 us each), `__sceSasCore` 1.0 %. On the 3DS the GE list command processing counts as `hle`, not `ge` (`ge` is the renderer only). On the 3DS `sdmc:/p3p3ds/profile_seconds.txt` writes the top three imports per second to `profile_seconds.csv`.
- PC runner: `--stop-vblank <n>` ends a run at a vblank (a sampled scene without the rest of the route); `--profile` with `--sample-from` covers only the sampled window and lists the 12 imports with the most time.
- Replay `new_game.txt` 60M dispatches unchanged (events `055626D9...`, WAV `22532254...`); CTest 27/27.

## Model vertex cache for battle speed (2026-10-08)

For the battle's vertex unpack (26.5 % of time in Azahar, 0.2.8). Not yet measured in Azahar or on hardware.

- `core/include/p3p3ds/ge/vertex_cache.hpp`: converted model vertices kept across frames, keyed by vertex address, vertex type (GE 0x12), referenced index range and, for vertices without a colour, the material colour (0x55/0x58). An entry holds a copy of the exact guest bytes and is used only while they are identical (`memcmp`, no hash), so CPU writes to vertex buffers are always seen. A source that changes on 3 uses in a row (vertices animated by the game's CPU code) is left uncached for 120 frames. Budget 2 MiB of the main heap; over budget, sources unused in the current and previous frame are dropped (at most once per frame), otherwise the draw is unpacked as before.
- `platform/3ds/gpu_renderer.cpp` `draw_model`: a hit is one `memcpy` of the shader vertices into the frame's vertex arena instead of `decode_model_vertices` plus the repack loop; batching, the arena and GPU data lifetime are unchanged (the GPU reads only this frame's arena). Morphing draws are never cached.
- Measuring: bottom-screen line `vtx: fill F cache hit H%` (F: share of time getting model vertices into the arena, part of `vtx`; H: hits over the last 10 s); SD report line `vcache` (KiB, sources, hits, misses, volatile, full). An empty `sdmc:/p3p3ds/no_vertex_cache.txt` turns the cache off for A/B runs.
- [VERIFIED] `test_ge_geometry`: reuse only for identical bytes, reconversion after a one-byte change, material in the key, volatile window, budget refusal and eviction, and cached decoded vertices of the battle type `0x00015A` equal to a fresh decode after a vertex is rewritten. CTest 27/27. 3DS objects build with devkitARM.
- [UNVERIFIED] the speed gain; [INFERRED] most battle models are static in guest memory (skinning is done by the shader from bone matrices, the census found no morphing), so a high hit rate is expected.

## Fixed: VFPU prefixes of new threads, retry lost after preemption (2026-10-08)

The first two defects of the code review below.

- [VERIFIED] `AllegrexContext` now starts with source/target prefixes `0xE4` (identity) and destination prefix 0 (minimal patch in `recomp/PSPRecomp/include/psprecomp/allegrex_context.hpp`), so every new PSP thread and the root context start like a PSP thread. Hardware evidence: pspautotests baseline 9/48 programs exact instead of 6/48 (`cpu/vfpu/callout`, `convert_scaled`, `minmax` now exact; `exact`, `minmax_zero`, `overlap` closer), 0 worse; `tests/autotest_baseline.txt` updated. `test_interpreter_diff` no longer sets `0xE4` by hand.
- [VERIFIED] The runtime records the thread-switch generation at the entry of each import call (`runtime_import_entry_generation`, minimal patch in `recomp/PSPRecomp/src/runtime.cpp`, nested calls restore the outer value). `ThreadManager::resume_pc` uses `$ra` only when the calling thread is still the one inside the call; a thread loaded during the call keeps its saved pc, so a thread woken from a retry wait and preempted in the same post-import hook re-runs `sceAudioOutputBlocking` (and the other retry waits) instead of continuing at `$ra` with a stale `$v0`.
- Tests: `test_threadman_sync` `retry_survives_preemption` (offsets -4..+4 around the collision of the slot-free time and a higher-priority deadline; asserts the preempt-after-wake case is really reached) and `new_thread_vfpu_prefixes`. Both fail on the previous code (stashed fix: the stub check and both prefix checks fail) and pass now. CTest 27/27, `--verify-bootstrap` PASS.
- [VERIFIED] Replay `new_game.txt`, 60M dispatches, two runs with the fix: events SHA-256 `055626D9CA87DD748A479CCEC81D610A4AF8B003835BE2D1480E0843362EB19C`, WAV `22532254F1E331E3C606702FFDFBC18AF1757168F456CD7A7C0BBE33663C54C1`, both identical to each other **and to the build before the fix**: on this route (title, NEW GAME, protagonist selection) neither defect changed P3P's behaviour. [UNVERIFIED] effect on later scenes (battle, the audio threads under load).

## Code review: open defects and hypotheses (2026-10-08)

Read-only review of HEAD `fa45224`; nothing in the runtime changed. Repro programs and notes are local (`.tmp/review_{codegen,hle,3ds,tests}/`, not committed). Entries marked fixed were corrected later; the others are open, and README "Known issues" lists the user-visible ones.

Correctness (ranked by likely impact):
- **Fixed** (section above). [VERIFIED] New PSP threads start with VFPU prefixes 0 instead of `0xE4`: `core/src/hle/threadman.cpp` `start_thread` assigns `AllegrexContext{}`, whose `vfpu_ctrl` is zero (`allegrex_context.hpp`). Prefix 0 makes every lane read X, so the first prefixed VFPU operation of each thread reads a broadcast X (host demo: C000.q reads `1 1 1 1` instead of `1 2 3 4`). The value on hardware is [INFERRED] from PPSSPP (`sceKernelThread.cpp`, thread context reset: S/T prefix `0xE4`, CC `0x3F`, fcr31 `0xE00`). `test_interpreter_diff` sets `0xE4` by hand and cannot see it. [UNVERIFIED] which P3P threads are affected.
- **Fixed** (section above). [VERIFIED] A retry wait is skipped when the thread is preempted right after being dispatched: `ThreadManager::resume_pc` treats "pc is an import stub" as "inside an HLE call, resume at `$ra`", but a thread woken from a retry wait also sits at the stub and must re-run the call. Repro: a priority-40 thread in `sceAudioOutputBlocking` resumes at `$ra` with a stale `$v0` when a priority-32 thread's `sceKernelDelayThread(0)` expires in the same post-import hook. Affects `sceAudioOutputBlocking`/`OutputPannedBlocking`, `sceIoWaitAsync` (stale result, op left pending), `sceCtrlRead*`, module start waits. Must be fixed before NDSP audio.
- **Fixed** (#6, section "One back-face culling rule" above: through mode was inverted, no Y flip). [INFERRED] Back-face culling: since `72bd103` through mode and transform mode use opposite rules (`software_renderer.cpp`, `gpu_renderer.cpp`); PPSSPP uses one screen-space rule from the CULL bit in both modes (`GPU/GLES/StateMappingGLES.cpp`, `GPU/Software/TransformUnit.cpp`). The split may compensate an unidentified Y flip. Test: count through-mode draws with CULL on in `--draw-log`, then compare frame hashes of the input scripts with one uniform rule.
- **Fixed** in #7 ("One owner for guest memory" above). [VERIFIED] SysMem and thread stacks: stacks bump down from `0x09FF0000` with no check against the SysMem heap growing up to `0x09FF0000` (repro: heap block `08ED0000..09FF0000` and a new stack `09FEC000..09FF0000` overlap); stacks are never reclaimed (255 create/delete cycles of 64 KiB stacks fail with `0x80020190`); `sceKernelStartModule` leaks a 256 KiB stack; `free_partition_memory` never reuses space; `Addr` allocations do not check overlap; `High` is allocated low. [UNVERIFIED] P3P's own peak and alloc/free pattern.
- [VERIFIED] Mutexes are not released when the owning thread exits (repro: deadlock); fixed in #8. [WRONG] for lwmutexes: on the PSP they stay locked.
- **Fixed** in #9 ("Event-flag timeouts" above). [VERIFIED] Event flag `outBits`: not written on a real timeout and written on a zero timeout; hardware does the opposite (`pspautotests/tests/threads/events/wait/wait.expected`).
- **Fixed** in #10. [VERIFIED] `sceIoOpenAsync` returns open errors synchronously; uOFW reports them through the async result (`iofilemgr.c`, `open_iob`).
- [VERIFIED] GE: finish callbacks run inside `sceGeListEnQueue`/`UpdateStallAddr` instead of later; SIGNAL handlers are never called; `EnQueueHead` runs the list at once.
- [VERIFIED] FPU/VFPU: `vsin`/`vcos`/`vrot` use the host `sinf`/`cosf` (`vcos(1.0)` = -4.37e-8 instead of 0); `sqrt.s`/`div.s` NaN sign follows the host; the 3DS runs with flush-to-zero and default NaN (libctru `syscalls.c`), the PC does not, so PC runs are not a bit-exact reference for denormals and NaN; `divu` by zero gives LO `0xFFFFFFFF` where hardware gives `0x0000FFFF` for dividends up to `0xFFFF` (the 4 `cpu_div` lines in the autotest baseline); `madd`/`msub` accumulate in signed 64-bit (undefined on overflow; GCC wraps in practice); `round.w.s` rounds half away from zero (P3P has none); `vdot` zero sign differs between interpreter and AOT.
- **Fixed** in #13. [VERIFIED] `sceUtilitySavedata` builds host paths from guest strings without checks (`..`, `/`, empty names); delete modes call `remove_all`, and an empty game+save name would remove every save.

Speed and memory (3DS):
- [VERIFIED] Only Core 0 is used; GE work runs synchronously on the main thread. Core 2 needs exheader flag `0x2000` (see `3DS_PLATFORM.md` section 3; the old claim about `APT_SetAppCpuTimeLimit` is [WRONG]).
- [VERIFIED] The profiling timers are always on (`platform/3ds/main.cpp`): two `steady_clock::now()` (an SVC plus 64-bit divisions) per HLE call and per GE PRIM. [INFERRED] 1-5 % of the time, and they inflate the hle/ge shares.
- [VERIFIED] AOT guest memory access: a `lw` is 10 ARM instructions with 4 loads (view base and limit reloaded after every guest store through possible aliasing); a local copy of the fast view cuts unit 0049 by 2.7 %, `PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH` by 1.1 %. AOT units build with `-Os -fno-schedule-insns2`; only size, never run time, was measured for these flags.
- [INFERRED] Vertex unpack: the battle's main vertex types (`0x00015A`: s16 position/normal, u16 UV, 4444 colour; skinned `0x014342`: u8 weights) are formats the PICA200 reads natively except u16 (sign fix-up in the shader) and packed colours. Copying the raw bytes and folding the scale factors into the matrices may remove most of the 26.5 % instead of caching unpacked vertices. Time the steps inside the `vtx` bucket on hardware first.
- **Fixed** in #18. [WRONG] (the size) `Runtime::functions_` held about 170,000 entries, each with a 16-character `std::string` (one past the short-string limit, so a heap allocation each): it cost 6.5 MiB in Azahar, not about 10 MiB.
- [INFERRED] Field drops: every file read, including `ms0:` and SD mods, holds the caller for 200 us + 0.5 us per byte of virtual time (UMD speed, `IoManager::transfer_us`), and the 3DS pacing then sleeps that difference. At 89-91 % speed, 30 fps would show as 27, but the dorm shows 21-26, so frames are lost in virtual time too. Test: dorm route on the PC runner with near-zero read latency, compare game frames per virtual second.
- [INFERRED] Virtual-time policy: guest code costs 0 us, so slow scenes play in slow motion (never frame-skipped), and a future NDSP output fed by the virtual clock will underrun; a thread spinning on memory without HLE calls never lets deadlines expire (hang risk; the PSP would preempt).

Tests and CI:
- [VERIFIED] `release.yml` publishes packages without running CTest and does not depend on `ci.yml`.
- [VERIFIED] Without `references/pspautotests` or the game, `test_sascore` (0 of 53 curves), `test_hle_graphics` and `test_psp_eboot` skip their main checks but report Passed; `test_mpeg` returns 77 before its reference-free ring-buffer tables run. CI's "3 skipped" hides 3 partial skips.
- [VERIFIED] `tools/run_autotests.py` baseline: 10 entries already have mismatches equal to their expected line count and cannot get worse; a change of stop reason is not detected; `--update` records regressions.
- [VERIFIED] `verify_p3p_decoder` and `p3p_analysis_comparison` compare against the implementation's own earlier output (change detectors, not correctness checks). `replay_check.sh` (skill `p3p-run-triage`) ignores the runner's exit status, so two identical early crashes print "REPLAY IDENTICAL".
- [VERIFIED] Game-specific values outside `profiles/p3p/config/` (CLAUDE.md section 8): unit count 237, load base and unit span in `platform/pc/builder/pipeline.cpp`; mod prefix `ms0:/PSP/P3P` in both runners.
- [VERIFIED] `recomp/PSPRecomp/profiles/vcs/**` (227 files, FFmpeg headers) and `profiles/p3p/config/frontier_checkpoint.json` are not used by the build.
- Running CTest from Git Bash picks MSYS `/usr/bin/ctest`, which mangles the paths (all BAD_COMMAND); use the `CMAKE_CTEST_COMMAND` from `build/CMakeCache.txt` (27/27 pass that way).

## Battle speed: per-draw GPU work cut, 5.8 -> 9.9 fps in Azahar (2026-10-06)

Measured by the maintainer in Azahar (New 3DS mode), Evoker scene of the first battle, "last 10 s" of the bottom-screen report; the maintainer finds Azahar close to the console.

| Build | Change | fps | speed | GE share |
|---|---|---|---|---|
| 72bd103 | (culling fix, baseline) | 5.8-5.9 | 19 % | 66 % |
| 3c1f54c | only changed state sent per draw | (not measured separately) | | |
| cea9aae | uniforms rebuilt only on change; one-pass vertex unpack | 6.5-6.6 | 22 % | 62 % |
| 03c2aec | consecutive model draws with identical state batched | 7.7-7.8 | 24-25 % | 55 % |
| 65d261b | fast path for draws with unchanged GE state | 9.9 | 33 % | 42 % |

- [VERIFIED] (Azahar) Before: each of about 2,000 draws per frame re-sent the vertex buffer configuration (about 40 command words), texture unit, TexEnv, blend/depth/cull and scissor; the command buffer filled about four times per frame. After 3c1f54c: no early submits in battle, about 25-33 command words per screen draw.
- [VERIFIED] (Azahar) Batching: 2.07 M model draws became 55 k GPU draws (PC draw log: 4,076 draws in two battle frames form about 100 runs of identical state). Fast path: 1.81 M of the 2.07 M draws.
- Remaining split in battle (65d261b, Azahar): aot 29, hle 19, ge 42 (vertex unpack 26.5, preparation 4.4, uniforms 1.0, submit 0.5), idle 8 %. The game's own code (aot + hle, 48 % of the time at 33 % speed) alone limits the battle to roughly 70 % speed; next targets: vertex unpack per draw (cache unpacked models across frames) and the AOT/HLE cost.
- Report on the bottom screen: line `draw:` (prep, vtx, unif, sub: % of time per draw step, sampled every 16th draw with the cost of the tick call removed), `flush cmd/arena` (early submits), `w/draw` (command words per screen draw), `merge Nk>Mk fKk` (model draws > GPU batches, fast-path draws).
- Unattended runs: `sdmc:/p3p3ds/autotest/` (input.txt route, savedata.txt slot, stop.txt vblank, dump_every.txt, ms0/), for measurements without anyone at the controls.

## Hardware run of build 72bd103: first battle renders correctly, 5-7.5 fps (2026-10-05)

Maintainer, New 2DS XL, 572 s wall, quit with START+SELECT in the battle; three photos (Evoker scene, protagonist on the roof).

- [VERIFIED] The culling fix works on hardware: the protagonist has her face (closed eyes in the Evoker scene, open eyes with the Evoker drawn), hair and uniform without spikes; the roof, its walls, the green floor and the starry sky are drawn. The maintainer: "everything works".
- [VERIFIED] Speed in the Evoker scene: 7.5 game frames/s, last 10 s 25 % of real time (aot 21, hle 8, ge 63, idle 0 %; GE: hash 0.3, GPU wait 9.8-10.5 %). At quit (battle): 5.2 frames/s, last 10 s 18 % (aot 17, hle 6, ge 70, idle 5 %; GPU wait 20.4 %). Run: 4.19 M draws, 17.98 M triangles, 3,458 frame flushes, 665 render-target binds.
- [INFERRED] The GE share is still CPU work per draw (vertex unpack, state and uniform updates; about 1,000 draws per frame), and the GPU wait doubled in the battle proper: the GPU now draws the full scene (walls and floor were culled before). Next: measure the split of GE time.

## First battle on the PC; inside-out models were a culling bug (2026-10-05)

- PC route through the first battle: the maintainer's 4/9 evening save, own room, cursor on the bed right of the pillow, "Sleep", then CROSS through the Dark Hour scenes, the Evoker, Orpheus and the battle to the hospital (local, ignored: `profiles/p3p/input/local/first_battle.txt`; about 55 M dispatches to the Evoker scene).
- [VERIFIED] GE census of that run: 7.8 M transform-mode draws, all lit; 2.0 M skinned (u8 weights, 1-6 per vertex; weight sums 1.000 in every logged vertex); no morphing, no texture-coordinate generation; the fog enable bit (0x1F) is set on 7.2 M draws, but no fog is visible in the game (maintainer) [UNVERIFIED whether the fog parameters have any effect; not a known issue]. The dorm field before it is through mode only (2.7 M draws): the battle is the first use of transform, skinning and lighting.
- [VERIFIED] The PC software renderer (CPU reference) showed the same picture as the 3DS photos of build 029f3c8: spiky collar and sleeves, a face without eyes, black surroundings. So the shader was not the cause.
- [VERIFIED] Cause: back-face culling. The eye mesh (texture with the eyes, one bone) projects onto the face but every one of its triangles was culled. With the culled winding inverted for transform mode (through mode unchanged: its rule was measured on the logos in Azahar) the PC frames show the face with eyes, the hair and uniform without spikes, and the roof, sky, moon, the Shadow, Orpheus and Thanatos. The old rule drew the back faces of closed models (inside out) and culled the walls and floor turned to the camera.
- Fixed in both renderers: software renderer and PICA `C3D_CullFace` (`platform/3ds/gpu_renderer.cpp`). Unit test `test_ge_renderer` case 6: CULL = 1 keeps triangles counter-clockwise on screen (y down) in transform mode; it fails with the old rule.
- PC runner `--draw-log <file> --draw-log-from <frame>`: one line per GE draw (vertex type, framebuffer, texture with its filter and wrap, blend, alpha and depth test, culling, screen bounds) for the two displayed frames after that frame index, and for skinned draws the bone matrices and per vertex the weights and screen position.

## Hardware run of build 029f3c8: shader draws characters, battle still wrong and slow (2026-10-04)

Maintainer, New 2DS XL, 448 s wall, quit during the first battle; two photos of the Evoker scene.

- [VERIFIED] Field: own room 30 fps, dorm lounge 25, 2nd floor 21, 3rd floor 26; speed about 89-91 %. Not better than before the shader: field draws are mostly through mode (2D), which still takes the CPU path.
- [VERIFIED] Battle: the protagonist (Evoker scene) is now drawn, textured and lit; the Evoker is in her hand. Distorted: some limbs and parts of the hair are stretched or misplaced ("exploded"), the face area is blank, the surroundings stay black except a few lit beams.
- [VERIFIED] Battle speed: 7-11 game frames/s at the Shadow. Report, last 10 s: speed 19-26 %, aot 21 %, hle 7-8 %, ge 62-65 %, idle 6 %; GE: texture hashing 0.3 %, conversion 0.0 %, GPU wait 7.2-8.4 %. Run: 3.67 M draws, 2,759 frame flushes, 6 CPU-to-target uploads.
- [INFERRED] The GE share is CPU work per draw outside hashing, uploads and GPU wait: unpacking model vertices (`ge::decode_model_vertex` per vertex), the screen path of the many 2D draws, citro3d state and uniform updates. To measure before changing: a split of GE time (vertex unpack, screen path, state).
- [UNVERIFIED] causes of the distortion, to check one by one against the PC software renderer (same decode, CPU skinning/lighting reference) once the PC route reaches the battle (`profiles/p3p/input/local/first_battle.txt` reaches the own room): (1) the shader's float24 precision for bone blending; (2) a mismatch between the GPU path and the CPU reference (bone row layout, weight count, uniform cache across draws); (3) PSP features still missing on both paths (texture-coordinate generation / environment mapping, morph + skin combinations). The black surroundings may be lit geometry whose material or light setup the shader handles differently from the PSP, or a texture mode not yet supported.
- Comparison switch for the maintainer: an empty `sdmc:/p3p3ds/cpu_vertices.txt` forces the CPU transform (no skinning/lighting on that path on 3DS).

## GitHub Actions: CI and Builder releases (2026-10-04)

- [VERIFIED] First automated release v0.2.6 (commit 2e053cd): all jobs green, release published with `P3P3DS-Builder-0.2.6.zip` (2,353,068 bytes, `FileVersion` 0.2.6) and `P3P3DS-Builder-0.2.6-linux.tar.gz` (2,916,300 bytes); `sdk/VERSION` `0.2.6 2e053cd` in both.

- Both CMake projects build without the game (`P3P_HAVE_GAME` off when `profiles/p3p/game/eboot.elf` is missing): host runtime, tools, Builder and the tests that do not run game code; the New 3DS runtime objects and libraries plus the CWCheat patch list (now its own custom command), the runner objects in the object library `p3p3ds_objects`.
- Two tests depended on local state and now do not: `test_hle_graphics` skips its reset-list block without the ELF; `test_chase_frontier.py` creates `.tmp/` (absent in a fresh clone; it passed only when another test had created it first).
- [VERIFIED] Clean worktree without the game (Windows MinGW): build OK, CTest 24/24 (3 skipped: pspautotests absent), also with `.tmp/` removed; 3DS build without the game: `main.o`, `gpu_renderer.o`, `ge_shbin.o`, both libraries and a `patches.txt` identical to the game build's. With the game: host CTest 27/27, `.3dsx` links.
- `.github/workflows/ci.yml` (push to master, pull requests) and `release.yml` (tag `v*` -> packages for Windows and Linux, GitHub release; manual run = dry run). README "Continuous integration and releases".
- [VERIFIED] First runs on GitHub: CI green on all three jobs (Linux GCC 14 CTest 24/24 with 3 skipped, about 1 min; Windows MSYS2 24/24, about 3 min; New 3DS runtime about 1 min). Release dry run (manual, ref master) green; publish skipped as designed. Packages: Windows zip 2.35 MB (`FileVersion` 0.2.5), Linux tar.gz 2.92 MB with static `P3P3DS-Builder` and `psp_recomp` (no PT_INTERP/PT_DYNAMIC), stripped runtime objects, `sdk/VERSION` = commit.
- [VERIFIED] End to end: the CI-built Windows Builder turned the maintainer's ISO into `p3p3ds.3dsx` (50.8 MB) in 259 s with the local devkitPro (`--jobs 10`). [UNVERIFIED] the Linux package on a real Linux machine with devkitPro.

## Frame drops at dialog text and character loads: Mod Support stat (2026-10-04)

Azahar 2126.1.2 (New 3DS mode, build b5f79144 plus this change's diagnostics), maintainer playing the opening.

- [VERIFIED] Not Azahar: at a drop its status bar showed `Speed: 100%` with `App: 17 FPS`. Not the game logic: it renders 1 frame per 2 vblanks in drops too (17.7 frames at 35 vblanks/s); the vblank rate falls, i.e. the runtime falls behind real time.
- [VERIFIED] Not the recompiled code: per-second split (new `sdmc:/p3p3ds/profile_seconds.txt` switch -> `profile_seconds.csv`), 19 slow seconds (< 50 vblanks) vs 123 steady: AOT share lower in slow seconds (34.6 % vs 39.9 %), HLE share up (32 % vs 18.8 %) with fewer HLE calls.
- [VERIFIED] Cause: `sceIoGetstat` at 83 ms per call (48 calls, 4,007 ms in the slow seconds; 2 calls in 123 steady seconds). PC runner `new_game.txt` events: every getstat is `ms0:/PSP/P3P/bind/...` (CWCheat Mod Support), all missing, including voice files (`bind/data/sound/voice/v450001.afs`) loaded with dialog lines. Each lookup did several SD operations in `HostFileSystem::resolve`.
- Fix: `HostFileSystem(root, fixed_contents=true)` for the read-only mod folder lists each directory once and answers lookups from memory (sizes only for found files). Regression checks in `tests/test_iofilemgr.cpp` compare it with uncached lookups.
- Diagnostics kept: `io` (VFS read time) in the report split; per-import HLE time in `psprecomp::runtime_profile()` (`per_import`), top 3 per second in the CSV.
- [VERIFIED] CTest 27/27 (2 skipped as before).

## P3P3DS Builder on Linux (2026-10-04)

Tooling only; the runtime frontier is unchanged.

- `platform/pc/builder/`: the pipeline is portable (`posix_spawn` on POSIX, `CreateProcessW` + job object on Windows; arguments as a list instead of a quoted command line; `.exe` suffix only on Windows; devkitPro from `$DEVKITPRO` or `/opt/devkitpro`; job count from `MemAvailable`). On Linux `P3P3DS-Builder` is a console program with the `--cli` options; the Win32 wizard is unchanged. `make_release.py` packages the host platform (`-linux.tar.gz` on Linux).
- [VERIFIED] Linux GCC 16.2 (nixpkgs): builds static, CTest 27/27 (2 skipped as before). Stub-devkitPro run (real decryption, SHA-256 `be2abbd4...`, and real `psp_recomp`; stub compiler/linker/packagers, paths with spaces): forced compiler failure reported with its log, resumed build compiled 174 of 238 units, linked through the response file and packaged.
- [VERIFIED] MinGW-w64 GCC 15.3 cross build of `P3P3DS-Builder.exe` links; imports only system DLLs; `-Wall -Wextra` warning counts unchanged (pipeline 0, wizard 11 pre-existing).
- [UNVERIFIED] a real Linux build with devkitPro to a `.3dsx`; the Windows `.exe` was not run; cancellation by Ctrl+C on Linux.

## Vertex shader: GPU transform, skinning and lighting (2026-10-03)

For the black, slow battle (section below). Not yet run on hardware or in Azahar.

- Core (`core/src/ge/geometry.cpp`): vertex decoding reads guest memory through a host pointer instead of per-component accessors; morph targets are blended with MORPH_WEIGHT 0x2C-0x33 (the vertex stride now counts every morph target); skinning with the 8 bone matrices; GE vertex lighting (4 lights: directional/point/spot, ambient/diffuse/specular/powered diffuse, attenuation, material colours from the vertex colour per MATERIAL_COLOR 0x53, scene ambient, NORMAL_REVERSE). Register numbers from PSPSDK `guInternal.h`/`sceGuLight*.c`; behaviour cross-checked against PPSSPP `GPU/Software/Lighting.cpp` (no code copied). This is the CPU reference and is used by the PC software renderer: lit draws on the PC now get lighting. [INFERRED] float arithmetic instead of the hardware's fixed point; separate specular colour added to the primary colour.
- 3DS (`platform/3ds/shaders/ge.v.pica`, `gpu_renderer.cpp`): transform-mode triangles, strips and fans are drawn as model vertices; the CPU only unpacks the referenced vertices and copies indices (`C3D_DrawElements`), the PICA200 shader does bone blending, WORLD, VIEW x PROJ x viewport (one matrix) and lighting. Through mode, sprites and clear mode keep the CPU transform. Uniforms are only written when they change. `sdmc:/p3p3ds/cpu_vertices.txt` forces the old CPU transform for comparison. Report: `model_draws` counters in the GPU stats.
- [VERIFIED] CTest 27/27 on the PC (first-day replays unchanged except lit draws); shader assembles with picasso; 3DS build links. Flat shading of transformed triangles is now smooth on the GPU path.
- PC route to the first battle: maintainer save 4/9 (slot 1) -> LOAD GAME -> sign-in sheet -> "Go back to your room" (`.tmp` input scripts, not yet in `profiles/p3p/input/`).

## Hardware run of build 06818ae (0.2.5): first battle reached, scene black (2026-10-03)

Maintainer, New 2DS XL, 602 s wall, quit with START+SELECT during the first battle.

- [VERIFIED] The first Shadow no longer crashes: the battle starts and runs. The command-buffer fix (live fill from `GPUCMD_GetBuffer`) holds: 2,706 frame flushes, no panic.
- [VERIFIED] Picture in battle (maintainer's description): everything is black except the protagonist's gun (Evoker) and the Shadow; the party members are black silhouettes; of Orpheus only his instrument (lyre) is visible. The scene reads as "a floating gun on a black background".
- [VERIFIED] Speed in battle: 5-10 game frames/s. Report: last 10 s speed 21 %, split aot 28 %, hle 9 %, ge 49 %, present 0 %, idle 6 %; in GE texture hashing 0.6 %, conversion 0.1 %, GPU wait 3.7 %; ui 8.2 %. Run average 49 % of real time (aot 32, hle 11, ge 36, idle 11, ui 8.6). 5.9 M draws in 602 s (build 472599b: 4.7 M in 1,250 s), 23.6 M triangles, 294 textures cached, cpu->rtt 4.
- [INFERRED] Black models: the vertex path (`core/src/ge/geometry.cpp`, `decode_screen_vertices`) implements neither lighting (GE enable 0x17) nor skinning (bone weights; the layout's `weights` field is decoded but positions are not blended with the bone matrices) nor morphing. A lit vertex without its own colour takes the material ambient colour (registers 0x55/0x58), which for lit materials is typically dark, and the texture is modulated by it: black. The gun and the Shadow are probably drawn unlit or with vertex colours. Skinned party models would additionally sit in bind/bone space. The first-day census counted 12,684 lit draws; battles light almost everything. To verify on the PC runner: census of a battle (lighting, skinning, morph counts) and frames of the software renderer, which shares this vertex path.
- [INFERRED] GE at 49 % in battle is CPU vertex work: all transform (and later lighting/skinning) runs on the ARM11 per vertex; hashing, uploads and GPU wait are small. Moving transform, lighting and skinning to the PICA200 vertex shader is the matching fix.
- [VERIFIED] ui 8 %: redrawing the bottom-screen report once per second (libctru console) plus the SD report every 5 s costs 8 % of the time, and the maintainer saw the bottom screen flicker. Now the report is drawn every 5 s together with the SD report, row by row in place (no screen clear, no scrolling).

## Hardware run of build 472599b: about 30 fps, crash at the first Shadow fixed (2026-10-03)

- [VERIFIED] Maintainer, New 2DS XL: saves work; mostly a steady 30 game frames/s, outside battle sometimes down to 20, at the first Shadow down to 15. Report after 1,250 s: 88 % of real time; run average aot 44 %, hle 14 %, ge 21 % (texture hashing 3.3 %, conversion 0.6 %, GPU wait 7.4 %), present 0 %, idle (pacing sleep) 19 %, ui 2.2 %; 32,966 presents skipped as unchanged. Last 10 s before the crash (the Shadow): speed 33 %, ge 49 %.
- [VERIFIED] Crash: Luma exception screen, `svcBreak` from `GPUCMD_AddInternal` (libctru gpu.c:33, command buffer full) called by `C3D_DrawArrays` (addresses resolved with arm-none-eabi-addr2line on the build's ELF). Cause: since unchanged presents are skipped, a frame stays open across vblanks, and the flush rule (every 1,500th draw counted since start) did not bound one frame. The first fix used `C3D_GetCmdBufUsage()` and crashed the same way on hardware (build 45b5ff0, same `GPUCMD_AddInternal` panic from `C3D_DrawArrays`): citro3d updates that value only when a frame is submitted (3ds/citro3d/source/base.c). Now the live fill from libctru `GPUCMD_GetBuffer` is checked before each draw (submit above 75 %). Same build: 30 fps with drops to 25 in the field, 15 at the Shadow.
- [INFERRED] The GE share at the Shadow is not hashing or texture conversion; the report now also counts CPU-written framebuffers re-uploaded to GPU targets (`cpu->rtt`) and frame flushes, to locate it.

## Speed work 1: host costs outside the game code (2026-10-02)

Measured on the PC with a host build configured like the 3DS one (`-DP3P_PRODUCTION_RUNTIME=ON`, build directory `build/prod`, AOT flags of the 3DS build) and the new statistical profiler (`--sample <file> [--sample-from <vblank>]`, report with `tools/profile_symbols.py`). Same scripted route (title to the faculty office, 89.4 M dispatches, no rasterization) before and after; the run ends at the same guest PC.

- [VERIFIED] Host time of the route: 24.0 s before, 11.2 s after. Before, 29 % of the samples in gameplay were in the Windows heap (ntdll/ucrtbase): call sites of `Runtime::event` built a `std::map` and strings for every HLE call (`hle_hit`) even with diagnostics compiled out, and the GE census did a dozen string-keyed map updates and an `snprintf` per draw. Now `event` is an inline guard over a stack array, the census is off in the production runtime, `sceSasCore` mixing uses the inline memory accessors, the per-syscall deadline scan is skipped until the earliest deadline, and the GE command loop looks its list up once per list instead of once per command.
- [VERIFIED] Memory leak: every display list ever enqueued stayed in `GeManager::lists_` (17,084 lists on this route). Now the 64 most recent completed lists are kept. [INFERRED] over the 40-minute hardware session this was on the order of 15 MB of heap.
- 3DS renderer: `C3D_FrameEnd(0)` flushed the data cache over the whole 12 MiB linear heap at each call (3ds/citro3d/source/renderqueue.c); now only this frame's vertices are flushed and the command list with `GX_CMDLIST_FLUSH`. A present that would show the same picture again is skipped (queued draws stay in the open frame).
- 3DS report: time split over the last 10 s and the run average (aot, hle, ge, present, idle = pacing sleep, ui), and in GE: texture hashing, texture conversion, GPU wait. Earlier reports counted pacing sleep and presentation inside "hle".

## Maintainer session in Azahar: saves work, Dark Hour stop, speed (2026-10-02)

- [VERIFIED] In-game saving works: two saves made at the dorm (slots DATA00 and DATA01, "4/7 (Tu) Evening Dorm" and "4/9 (Th) Evening Dorm"), each with P3PSAVE.BIN (88,500 bytes), PARAM.SFO, ICON0.PNG and PIC1.PNG; the maintainer reports saving and loading as working. The bottom-screen menu showed P3P's internal slot names (DATA0a, DATA10, ...) and mojibake: SAVEDATA_DETAIL is UTF-8 with the hero's name in full-width letters and a gender sign. Now: slots numbered 01, 02, ..., the detail line shown in the list, full-width forms converted to ASCII.
- [VERIFIED] Stop at the first Shadow (battle transition): missing `scePower::0xEBD177D6` (scePowerSetClockFrequency350, name from recomp/PSP-recompilation-project/src/rt/nid_names.h). Implemented with `scePowerSetClockFrequency` (0x737486F2): argument check of pspautotests power/freq.expected (below 19 MHz -> 0x800001FE), clock not modelled. [UNVERIFIED] past that point.
- [VERIFIED] Speed in Azahar (build bfa6474, 1,398 s wall): name entry 74 % / 11.9 game fps, faculty office 66 % / 16.5 fps, Velvet Room 61 % / 11.9 fps, Dark Hour rooftop 13 vblanks/s / 6.5 fps at that moment; average 56 %. Time split HLE 60 % (GE rendering 16 %), AOT + dispatch 39 %; 19.6 M HLE calls (about 14,000/s). [INFERRED] the sceCtrl fix lets scenes that ran at 20 frames/s run at 30, i.e. up to 1.5x more work per guest second, so lower speed than the earlier hardware run (87 %, build f6c9611) is expected; Azahar is not a timing reference for hardware.
- PC runner: `--render-from <vblank>` skips rasterization before that vblank (display lists still run): a run to the school took 176 s instead of about 540 s.

## sceCtrl sampling time: menus at 30 fps (2026-10-02)

- [VERIFIED] The main menu ran at 20 game frames/s in virtual time (15.8/s in Azahar): P3P's loop is WaitVblankStartMultiCB(2) then sceCtrlReadBufferPositive, and the read waited for the next vblank. Hardware samples a little after vblank start (references/pspautotests/tests/ctrl/vblank.expected: an interrupt handler still sees the previous sample, blocking reads return 10-15 lines into the frame); reads now wait for vblank + 700 us ([INFERRED] point in that window). Main menu: 30 frames/s virtual. The title now appears at vblank 6627 (110.5 s) instead of 7965 (133 s); `title_start.txt` and `new_game.txt` were retimed and NEW GAME reaches "Welcome to the world of P3P."; `first_day.txt` must be re-recorded. 27/27 CTest (`test_input` expectations follow the new sampling).

## Real New 3DS, savedata, pacing (2026-10-02)

- [VERIFIED] Maintainer's New 3DS (hardware), build f6c9611: 40 minutes of play (2,381 s guest in 2,734 s wall, 87 % of real time) from the title through NEW GAME into the Dark Hour; the APPLICATION region is 126,976 KiB, the heap 71,220 KiB with 60,284 KiB in use. No sound. Time split: AOT + dispatch 55 %, HLE 42 % (GE rendering 10 %). Stop at the first Shadow: missing `sceGe_user::0xDC93CFEF` (`sceGeGetCmd`, battle transition effect).
- [VERIFIED] `sceGeGetCmd` / `sceGeGetMtx` from uOFW `src/kd/ge/ge.c`.
- [VERIFIED] `sceUtilitySavedata` (`core/src/hle/savedata.cpp`): P3P's LOAD GAME uses mode 4 (LISTLOAD) with gameName ULUS10512, saveNameList DATA00.., P3PSAVE.BIN (0x159B4 bytes) and a key. Implemented: status sequence of the pspautotests transcripts, AUTO/LOAD/SAVE, LISTLOAD/LISTSAVE/LISTDELETE through a host dialog (3DS: bottom-screen menu; PC: `--savedata latest|cancel|N`), delete, SIZES; saves under `ms0:/PSP/SAVEDATA/<game><slot>/` with the data file unencrypted plus PARAM.SFO and icons. PC: LOAD GAME with no saves returns to the main menu (result 0x80110307). `tests/test_savedata.cpp` covers a save/load round trip, cancel, no data, SIZES. Saves are not exchangeable with PSP/PPSSPP (no encryption).
- [VERIFIED] 3DS runner: real-time pacing (the guest clock no longer runs ahead: 60 vblanks/s in Azahar instead of up to 95); the fps line now counts game frames (framebuffer changes, 31.7/s on the title screen) next to vblanks/s.
- Old 3DS: not feasible as designed: about 112 MB of application memory are needed (44 MB code, 32 MB PSP RAM), Old 3DS offers 64 MB (96 MB in its largest mode), and its CPU runs at 268 MHz without L2 cache.

## P3P3DS Builder: ISO -> .3dsx on the user's PC (2026-10-02)

- [VERIFIED] `platform/pc/builder/` (`P3P3DS-Builder.exe` + `sdk/`): Windows wizard with progress, time estimate and Persona 3 trivia; decrypts EBOOT.BIN in C++ (same SHA-256 as `tools/prepare_game.py`), generates and compiles the 237 units with the user's devkitARM, links prebuilt runtime objects, packages the `.3dsx`, optionally copies it and the ISO to the SD card. Clean build from the release package: 263 s (12 jobs); the result reaches the title screen in Azahar. Release package: `make_release.py`, 2.3 MB zip without game data. Details: `docs/3DS_PLATFORM.md` 8.5-8.6. 26/26 CTest (new: `p3p_psp_eboot`).
- [UNVERIFIED] The builder on a PC other than the maintainer's (devkitPro detection, older CPUs).

## New 3DS: GPU renderer, title screen and main menu (2026-10-01)

- [VERIFIED] PICA200 GE backend (`platform/3ds/gpu_renderer.cpp`, design and measurements in `docs/3DS_PLATFORM.md` 4.4). In Azahar the logos, the title screen and the main menu render correctly; logo positions are pixel-identical to the PC software frames. Speed 92 % of real time, 45 fps (was 6 %, 2 fps with CPU rendering). Frame dumps: `sdmc:/p3p3ds/dump_every.txt`.
- [VERIFIED] Vertex/texel decoding moved to `core/src/ge/geometry.cpp`, shared by both renderers: PC first-day frames unchanged (7,199 frame hashes identical to the run before the move); `tests/test_ge_geometry.cpp` checks `decode_texture` against `fetch_texel` for all non-DXT formats. 25/25 CTest.
- [VERIFIED] The opening movie (black: no decoder) is skipped with START (PC check); the 3DS runner presses START while a CPU-written picture is shown and movie frames are decoded. `BlankMpegDecoder` fills rows instead of 130k checked stores per picture.
- [VERIFIED] Maintainer check in Azahar (2026-10-02): NEW GAME and the following scenes run and render without visible problems; no sound (no ndsp backend yet); loading a save crashes, also after starting a new game.
- Blocker: LOAD GAME / saving call `sceUtilitySavedataInitStart` (0x50C4CD57), not implemented.

## First New 3DS build boots in Azahar (2026-10-01)

- [VERIFIED] `platform/3ds/` builds `p3p3ds.3dsx` (devkitARM GCC 16.1). Core and runtime sources are shared with the host build through `cmake/p3p3ds_sources.cmake`; `DisplayState::on_vblank` is the presentation hook. ARM fixes: `std::min/max/clamp` with explicit types (`uint32_t`/`int32_t` are `long` on ARM newlib), including a one-line patch in `recomp/PSPRecomp/include/psprecomp/allegrex_context.hpp`.
- [VERIFIED] In Azahar (New 3DS mode) the game runs after three memory fixes (heap split, code size, direct-table window): 314 vblanks in 111.9 s wall, about 5 % of real time. Details, numbers and what is not verified: `docs/3DS_PLATFORM.md` sections 8.3 and 8.5.
- [VERIFIED] `sceIoRead` stages data in 256 KiB chunks instead of one host buffer of the requested size (P3P issues reads of tens of MiB).
- [VERIFIED] Azahar screenshots by the maintainer: ATLUS and CRIWARE logos render correctly on the top screen; the opening movie is black (no video decoder, as on PC). Profile: software rendering 91 % of wall time, game code and dispatch a few percent (`docs/3DS_PLATFORM.md` 8.3).
- Not done: PICA200 renderer, ndsp audio, `.cia`.

## First game day with scripted input; profile and GE census (2026-10-01)

- [VERIFIED] With vblank-keyed input scripts the game runs from NEW GAME through the protagonist selection, the Dark Hour dorm lobby (3D), the game's own name-entry keyboard, Mitsuru's introduction, the protagonist's room (the navigation cursor follows DOWN/RIGHT/LEFT input: `.tmp/room3/` frames 13420 vs 13590), going to bed, the next morning with Yukari, and Gekkoukan High's "1st Floor, Main Lobby" with 3D students. Runs of 1,270 s and 2,291 s virtual time (26,318 / 46,731 frames) ended only at the dispatch budget: no missing service, no deadlock, audio produced throughout (0 late, 0 clipped). The repeated-message loops seen in long runs ("You are tired today...", "You should go to the Faculty Office.") are the game answering scripted CROSS taps on an exit, not hangs: every frame differs (cursor animation) and moving the cursor away works. Checked visually; key frames copied to `.tmp/showcase/` (not committed).
- [UNVERIFIED] `profiles/p3p/input/first_day.txt`: the lobby-movement tail after the added dismiss tap (vblank 44450) was not re-run; the steps before it were verified in the exploration runs above.
- [VERIFIED] `--profile` (HLE timer: minimal patch in `recomp/PSPRecomp/src/runtime.cpp`; interpreter/renderer timers in core): 20M dispatches to the title menu take 46.4 s wall; HLE 70.4 % (6.1 M calls, includes GE rendering started from list submission and the scheduler hook), software rendering 37.6 % (15,411 draws), interpreter 0.000 s (13 entries); AOT code + dispatch is the remainder (~30 %). Numbers in `docs/3DS_PLATFORM.md` section 8.4.
- [VERIFIED] GE feature census (`ge_feature_summary` event, `GeManager::count_features`): up to the title menu all 15,411 draws are through-mode; 9,497 of 9,550 textured draws ask for linear filtering (renderer: nearest only), 53 line-strip draws are not rasterized, textures are CLUT4/CLUT8 (+53 RGBA8888). The 3D sections were run before the census existed; their feature mix is not yet measured.
- [VERIFIED] Replay with `title_start.txt`: two runs byte-identical, SHA-256 `69B5F7B197972B92A142437A71248A7A5F66CCC51067F430A3924CFDAB57E09A` (changed from `5D5DDB35...` only by the new `ge_feature_summary` event). 24/24 CTest.
- [VERIFIED] Maintainer check (2026-10-01): the first-day screens match the original game without graphical artifacts, and the first-day audio (`--wav`) is the original music and sound, without artifacts. No emulator reference captures are planned.

Immediate blocker for live play: no window/live input (SDL3 absent). Next: a renderer pass driven by the census of the 3D sections (linear filtering, line primitives, lighting/skinning if used).

## pspautotests CPU/FPU/VFPU against hardware (2026-10-01)

- [VERIFIED] `platform/pc/autotest.cpp` (`p3p_autotest <test.prx>`): loads a pspautotests program through the real `sceKernelLoadModule`/`sceKernelStartModule` HLE path, runs it on the interpreter fallback, captures its output (harness-only `emulator:`/`kemulator:` devctl devices from `references/pspautotests/common/common.c`) and diffs it with the hardware `.expected`. SysMem is configured as a full 24 MiB user partition for the test ([INFERRED] 0x08800000-0x0A000000; newlib requests a 0x1500000-byte heap). The interpreter shares its instruction helpers with the AOT generator, so mismatches here are semantics both paths share — exactly what the AOT-vs-interpreter differential cannot see. Test PRXs run interpreted only; no AOT units are generated for them.
- [VERIFIED] `tools/run_autotests.py` + `tests/autotest_baseline.txt` (CTest `p3p_autotest_baseline`, fails on any regression): 6/48 programs match hardware exactly (`cpu_alu`, `cpu_branch2`, `lsu`, `matrix`, `minmax_tie`, `systemparam`). Known gaps, now measurable: FPU rounding/NaN/branch-hazard details (`fpu` 3/2026 lines, `rounding` 18/336, `roundmode` 63/308 — P3P never executes `ctc1`/`cfc1`); VFPU transcendental last bits (`vrot` 356/409 lines differ only by a few ULP of sin/cos; no bit-exact algorithm in `psp/vfpu-docs`, PPSSPP's may not be copied); VFPU prefix saturation/consume rules (`prefix_sat` 174/196, `prefix_consume`); unlowered encodings used only by tests (`0xD480000C`, `vfpu4` group `0xD0438480`, `ll`/`sc`, `cfc1 $0`). Static use in P3P (`experiments/p3p-analysis/mnemonic_histogram.cpp`): `vrot` 44, `vpfxs`/`vpfxt` 120 each, `vpfxd` 35, `vsin`/`vcos`/`vasin` 41, `trunc.w.s` 4,255, `cvt.s.w` 6,081, no `vavg`/`ll`/`sc`/`ctc1`.
- [VERIFIED] `sceUtilityGetSystemParamInt`/`String` (`core/src/hle/utility.cpp`): 23/23 lines of `utility/systemparam.expected`; values live in `KernelState::system_params()` (default: the reference console, English).

## New Game start (2026-10-01)

- [VERIFIED] `profiles/p3p/input/new_game.txt` (START at vblank 7965, UP at 8300, CROSS at 8400; CROSS confirms in this release): the game checks `title/sex_select.bin` and `scheduler/scheduler_04.bf` through the mod chain and shows the protagonist selection scene with the dialog "> Welcome to the world of P3P." (frames 3810-6941, `.tmp/ng1/`), then waits for input. 40M dispatches, 300 s virtual, no blocker.
- Also: LICENSE (MIT) added; `.agents/skills/` mirrors `.claude/skills/` (`tools/sync_agent_skills.py`, CTest `p3p_skills_mirror`); CLAUDE.md/AGENTS.md section 9 no longer names `data.cpk`, and both gained section 18 (project skills). 23/23 CTest.

## Host input and leaving the title screen (2026-10-01)

- [VERIFIED] `core/include/p3p3ds/input.hpp` / `core/src/input.cpp`: `InputSource` sampled by sceCtrl with the virtual vblank count (`HostInput::refresh`), and `InputScript`, a vblank-keyed button/stick script (`<vblank> <BUTTONS> [hold]`, `<vblank> stick x y`). Button bits from `psp/pspsdk/src/ctrl/pspctrl.h` = `references/uofw/include/ctrl.h`. Runner: `--input <file>`; `--gamepad` polls XInput pad 0 live (`platform/pc/host_input.hpp`, mapping A/B/X/Y = Cross/Circle/Square/Triangle) — live polling is [UNVERIFIED]: no pad was attached and the run is not paced to wall time. Keyboard: a default key map exists as data only (no window to receive keys). `ctrl_buttons` events trace each change.
- [VERIFIED] `tests/test_input.cpp`: parser/semantics, XInput mapping, and `sceCtrlReadBufferPositive` returning scripted buttons at vblanks 1-4.
- [VERIFIED] `profiles/p3p/input/title_start.txt` (`7965 START 6`): the game leaves "PRESS ANY BUTTON" and shows the main menu NEW GAME / LOAD GAME / CONFIG / DATA INSTALL (frame 3690, cursor on LOAD GAME), then without further input returns to the title (frame 4140). Checked visually in `.tmp/in1/`. Without a script the run is unchanged (SHA-256 `399C7DBC...27D4`). With the script, two 20M-dispatch replays are byte-identical: events `5D5DDB353F63CDF34899BE4DDE272B8493B6507064A1F5380E17D72D4FFFC54C`, WAV `3E4904A5...2430`. 22/22 CTest.
- [UNVERIFIED] No window: the vendored SDL3 (`references/static-recomp/rexglue-sdk/thirdparty/sdl3`) is an empty submodule and `recomp/PSP-recompilation-project/SDL3.dll` has no headers.

## AOT without transfer-record diagnostics (2026-10-01)

- [VERIFIED] `psp_recomp --no-transfer-records` / CMake `-DP3P_AOT_TRANSFER_RECORDS=OFF` omit the per-branch `rt.record_transfer` calls. PC host: text 81.54 to 73.68 MB, clean build 642 to 583 s, 20M dispatches 43.9 to 36.3 s, with identical frame hashes, WAV and stop PC (table: `docs/3DS_PLATFORM.md` section 8.2). Default build unchanged (replay SHA-256 `399C7DBC...27D4` as before). 21/21 CTest.
- [UNVERIFIED] devkitARM is not installed, so the 3DS harness and ARM11 size measurements were not done (section 8.3).

## PCM output on PC (2026-10-01)

- [VERIFIED] `platform/pc/pcm_mixer.hpp`: every accepted `sceAudio` buffer (AudioState PcmSink, volume-scaled) is mixed at its virtual start time into a 44.1 kHz stereo S16 timeline; `--wav <file>` streams it to a WAV. `tests/test_pcm_mixer.cpp` checks placement, overlap sum/clamp, late buffers and the WAV header.
- [VERIFIED] 20M-dispatch run: 52,428 buffers, 146 s of audio, 0 late, 0 clipped, peak 7,523. Silent through the logos and the movie (ATRAC3plus has no decoder yet), then non-silent from ~115 s (title screen): RMS 260-1,180 per second, first-difference/signal energy 0.012 (low-frequency content, not noise). The PCM is produced by the game's own CRI code; the maintainer listened to the first-day recording and confirmed it (see above). Two replays: event dump and WAV byte-identical (WAV SHA-256 `74A7CC1EBFA509472B8A2A4A4C6F896CB64E0C0946906B785E207D5BF8CA2E4F`, events `399C7DBC1288CDB560987DBAE8DEF9B2C55F177FC685055D2F3740B218C627D4`). 21/21 CTest.
- [UNVERIFIED] No live audio device yet (offline WAV only).

## Opening movie, title screen and attract loop (2026-10-01)

- [VERIFIED] `core/src/hle/mpeg.cpp`: all 25 imported `sceMpeg` services. PSMF program-stream demultiplexer: AVC AUs split at H.264 access-unit delimiters, ATRAC3plus AUs = one 752-byte frame (header `0F D0`), PES PTS/DTS attached only when a PES payload starts at the AU, AVC attribute = `nal_ref_idc` of the AU's slice, ringbuffer packets freed once every registered stream consumed them. `tests/test_mpeg.cpp` replays pspautotests `video/mpeg/basic.c` on `test.pmf`: **2,905/2,905 lines of `basic.expected` identical** (180 frames: available sizes, callback offsets/counts, put results, AU sizes/timestamps/attributes, decode results), plus the `ringbuffer/{memsize,construct,avail,destruct}.expected` tables. Decoding is behind `MpegDecoder`; the default outputs black pictures and silence [UNVERIFIED substitute] (plan: `docs/NEXT_STEPS.md`).
- [VERIFIED] `ThreadManager::call_guest`: an HLE service can call a guest function on the calling thread (return sentinel `0x2C`) and continue when it returns; the guest function may block. `sceMpegRingbufferPut` uses it for the read callback (which calls `sceIoRead`), as on hardware.
- [VERIFIED] Also added: `sceUmdGetDriveStat` (`0x32` when activated, `umd/wait/wait.expected`; other states [INFERRED]), `sceKernelPowerTick` (uOFW `sysmem/suspend.c`), `sceDmacMemcpy`/`TryMemcpy` (error codes from `dmac/dmactest.expected`; synchronous copy [INFERRED]); `tests/test_misc_hle.cpp`. GE finish callbacks (interrupt context, cannot block) run to completion with a 1,000,000-dispatch runaway cap instead of 32.
- [VERIFIED] The game now plays its 100 s opening movie (`P3OPMV_P3P.pmsf`, 2,407 ringbuffer puts, black frames), then shows the **title screen** ("PRESS ANY BUTTON", frame 3600 at virtual 132.9 s), and without input loops through its attract sequence (logos, movie, title) indefinitely: a 200M-dispatch run reached 38,314 frames (virtual 24 min, 7 min wall) with no blocker. Checked visually from frame dumps.
- [VERIFIED] 20/20 CTest, `--verify-bootstrap` PASS. Two `--run-until-blocker --max-dispatches 20000000 --ms0 .tmp/ms0` replays byte-identical, SHA-256 `D3FFC30303EC0C2CB739E4C89AA721CF55B37ABD539CED423DEAE51BDAF6898F`; the title frame dump is bit-identical across three runs.

Immediate blocker: none in the attract loop. Next: host controller input (to leave the title screen), host PCM output, a PC window.

## GE display-list execution and first visible frames (2026-10-01)

- [VERIFIED] `core/src/hle/ge.cpp` executes GE lists (JUMP/BJUMP/CALL/RET, SIGNAL 1-3, FINISH/END, BASE/OFFSET/ORIGIN, bone/world/view/proj/texgen matrices, LOADCLUT, TRANSFERSTART, PRIM) and hands the decoded register file to a `ge::GeRenderer` (`core/include/p3p3ds/ge/renderer.hpp`). `ge::SoftwareRenderer` (`core/src/ge/software_renderer.cpp`) is the target-agnostic reference backend: it rasterizes into guest EDRAM (points/lines are not drawn; sprites, triangles, strips, fans; through and transform mode; 16/32-bit and CLUT4/8/16/32 textures, swizzle; texture functions; alpha/depth tests; blending; clear mode; masks; block transfer). DXT textures render magenta, BEZIER/SPLINE stop explicitly. Rasterization rules are [INFERRED] (not compared to hardware captures).
- [VERIFIED] `tests/test_ge_renderer.cpp` (sprite coverage + scissor, linear vs swizzled CLUT4 sampled exactly, 50% alpha blend, clear mode, block transfer). CPU writes to render targets no longer halt the run (only `--stop-on-any-vram-write`).
- [VERIFIED] The runner hashes every displayed framebuffer (`frame` event, FNV-1a, non-black pixel count) and writes BMPs with `--frames-dir <dir> [--frame-every N]` (`platform/pc/frame_dump.hpp`). In one run (virtual 12.6 s, 227 frames, ~5 s wall) the game shows a loading indicator, the **ATLUS logo** (frames ~70-140) and the **CRIWARE logo** (frames ~150-220); checked visually from `.tmp/frames`. No PPSSPP screenshot comparison was possible offline.
- [VERIFIED] 18/18 CTest, `--verify-bootstrap` PASS. Two `--run-until-blocker --max-dispatches 400000000 --ms0 .tmp/ms0` replays byte-identical, SHA-256 `F983FD7AF8B7B12463A266C311AD2E84042EDAE6CF1254F853CFCD56C3F52B3D`; identical frame hash sequences.
- [UNVERIFIED] No host window yet: SDL3 is not available offline (vendored `SDL3` tree empty), so presentation is frame dumps only.

Immediate blocker: missing `sceMpeg::0x682A619B` (`sceMpegInit`) — the opening movie (item 5).

## SAS, controller, cache/time services and remaining VFPU (2026-10-01)

- [VERIFIED] `core/src/hle/sascore.cpp`: all 27 `sceSasCore` imports — VAG ADPCM / PCM / noise voices, pitch, volumes, ADSR state machine (32-sample key-on delay, linear/bent/exponential/direct curves), pause/end flags, grain mixing into stereo S16 (`__sceSasCore`, `WithMix`). Reverb parameters are stored but not mixed [UNVERIFIED]. `tests/test_sascore.cpp` replays the call sequences of `pspautotests/tests/audio/sascore/adsrcurve.cpp` and matches **53/53** hardware envelope traces in `adsrcurve.expected` exactly, plus init/volume/pitch/PCM/VAG/ADSR-mode/key-on/off checks from the other `.expected` files. Envelope-to-amplitude scaling is [INFERRED]. P3P initializes SAS with grain 256, 32 voices, stereo.
- [VERIFIED] `UtilsForUser` cache maintenance is a real no-op on coherent host memory (same policy as `CACHE` in codegen); libc clock/time/gettimeofday use the virtual clock with an [INFERRED] fixed 2008-01-01 epoch. `sceCtrl` follows `references/uofw/src/kd/ctrl/ctrl.c` (sampling mode returns the previous mode, idle threshold range, Read* waits for the next vblank sample, Peek* immediate) with a host input state (no buttons, centred sticks by default).
- [VERIFIED] VFPU: `vcrs.t`, `vi2uc`, `vbfy1`, `vsgn`, `vsocp` lowered per `psp/vfpu-docs/inst-vfpu-desc.yaml`; `verify_p3p_decoder`: 912,808 lowerable, 0 decoded-but-unlowered, 251 BREAK.
- [VERIFIED] 17/17 CTest; two replays byte-identical, SHA-256 `3E279BA9F8328472AC1B1D7E04B89FFF1DDBB463305EAF40CFD5F2EF47D79223`. New threads `sas thread` (32) and `SDK WRAP` (33) start.

Immediate blocker: GE display-list command the setup-only GE model rejects (`GE unsupported command`, list near `0x08D647C4`) — real GE execution (item 6).

## Game PRX modules (2026-10-01)

- [VERIFIED] `USRDIR/module/libsuppreacc.prx` is an unencrypted ELF PRX (`scesupPreAcc_library`, 8 exports, imports IoFileMgr/ThreadMan/sceSuspend); `libfont.prx`/`libccc.prx` carry `~SCE` headers. `core/src/hle/modulemgr.cpp` really loads unencrypted PRX code (SysMem block, relocation at the block base), serves its imports through dynamic HLE wrappers, binds the EBOOT's imports of its libraries to its exports (7 bound stubs) and runs it via the interpreter fallback. Start follows uOFW `_StartModule`: module_start in a `SceModmgrStart` thread with the module's `$gp`, caller waits for its end; RESIDENT returns the id, NO_RESIDENT unloads; an entry-less module (this one: `e_entry` 0xFFFFFFFF, no module_start export) starts with status 0. `libfont.prx`/`libccc.prx` are accepted as HLE modules by file name [INFERRED]; any other encrypted module stops explicitly.
- [VERIFIED] `test_modulemgr` (real UMD; skips without it) and 16/16 CTest. Two replays byte-identical, SHA-256 `723B58A2EBAF760FEA218CC8E63085E5D94BEBE34A91EDEDD91A59E53443029F`. The loaded module's code executed (370 interpreted instructions).

Immediate blocker: missing `sceSasCore::__sceSasInit` (`0x42778A9F`), caller `0x08B699C8`.

## IoFileMgr, VFS and mod chain (2026-10-01)

- [VERIFIED] `core/src/vfs.cpp`: ISO9660 backend (UMD image read in place, case-insensitive) and host-directory backend. `core/src/hle/iofilemgr.cpp` implements the 20 imported `IoFileMgrForUser` services plus `StdioForUser` after `references/uofw/src/kd/iofilemgr/iofilemgr.c`: one pending async op per fd, `PollAsync`=1 while pending, `WaitAsync[CB]` blocks (retry at the stub) and writes the 64-bit result, `ASYNC_BUSY`/`NO_ASYNC_OP`, 64-bit `Lseek` in `$a2:$a3`/`$t0`, `Getstat`, `Dopen/Dread/Dclose`. Synchronous calls hold the caller for [INFERRED] UMD time (200 us + bytes/2 us) on the virtual clock. The runner mounts `disc0:` from `--umd` (default: the single `*.iso` in the working directory) and `ms0:` from `--ms0` (default `out/ms0`).
- [VERIFIED] ULUS-10512 has no `data.cpk`: `PSP_GAME/USRDIR` holds `umd0.cpk` (5,860 files), `umd1.cpk` (338), `MEMST.CPK`, `module/{libfont,libsuppreacc,libccc}.prx` and `sound/pmsf/*.pmsf`. The CLAUDE.md section 9 wording "data.cpk" is [WRONG] for this release; the chain applies to the archives the game binds.
- [VERIFIED] On PSP the community chain is the CWCheat "Mod Support" code in `p3p/p3p-patches/ULUS10512.ini` (115 constant writes: strings plus a code cave at `0x08806DF0-0x08806FFC` and redirected calls): `ms0:/PSP/P3P/bind/` > `mod.cpk` > `mod1.cpk`..`mod3.cpk` > original. `profiles/p3p/config/cwcheat_patches.txt` selects it; `tools/cwcheat_patches.py` turns it into a patch list that `psp_recomp --auto` applies after relocation before analysis/codegen and emits as `apply_generated_patches()`, which the runner and the differential test call, so AOT code and the guest image agree. `--mods <dir>` aliases `ms0:/PSP/P3P` to the mods directory (3DS target: `sdmc:/p3p3ds/mods/`). Mods remain data.
- [VERIFIED] Observed: the patched game opens `ms0:/PSP/P3P/mod.cpk`, `mod1-3.cpk` (absent: `0x80010002`), then `disc0:/PSP_GAME/USRDIR/umd0.cpk` and `umd1.cpk`, and reads each CPK header+TOC. With CriFsV2Lib's `SampleData.cpk` (test asset, not game data) as `mod.cpk` the game binds and reads it first. `experiments/cpk-check` (CriFsV2Lib sources compiled offline against the local .NET 10 pack) classifies all 6 traced reads (`--io-trace`) as CPK metadata of `mod.cpk`, `umd0.cpk` (header+TOC end exactly at first file data `0x3A000`) and `umd1.cpk`; 0 unclassified. No file-data read happened before the next blocker, so byte comparison of file contents is not yet exercised. Loose `bind/` files were not exercised.
- [VERIFIED] `test_iofilemgr` (synthetic ISO + host dirs) covers sync/async semantics, errors, stat/dir listing and alias precedence. 15/15 CTest; two replays byte-identical, SHA-256 `CF6B477539A67E8CE724752552BF59D4688A4FEC3C4BA03C1A1C922A5E61EF43`. Diagnostics now cap high-frequency event types per type (`Runtime::event_type_limits`, counts in the dump) instead of halting at 50,000 events.

Immediate blocker: missing `ModuleMgrForUser::sceKernelLoadModule` (`0x977DE386`), caller `0x08807EB8` (loading `USRDIR/module/*.prx`).

## sceAudio channel contracts (2026-10-01)

- [VERIFIED] All 12 imported `sceAudio` services follow `references/uofw/src/kd/audio/audio.c` / `include/audio.h`: reserve/release/data length/volume/config/rest length, `Output`/`OutputPanned` (non-blocking, `OUTPUT_BUSY`) and their blocking forms (retry at the stub), plus `Output2*` as the SRC channel. Accepted buffers go to an `AudioState::PcmSink` as volume-scaled stereo S16 at 44.1 kHz; no host device is attached yet. `rest_length` and SRC blocking are [INFERRED] timing approximations.
- [VERIFIED] 14/14 CTest (audio contract cases in `p3p_threadman_sync`). Two replays byte-identical, SHA-256 `14DCF9E7234900BA85349CB11F3FDC38324F85C9F26BDDC24148A65C5552EDA9`. Next blocker: missing `IoFileMgrForUser::sceIoOpen`, caller `0x08B40CE8`.

## ThreadMan with waits and virtual time (2026-10-01)

- [VERIFIED] `core/src/hle/threadman.cpp` + `threadman_hle.cpp` replace the DIRTY_FIRST_FRAME stubs (LwMutex lock/unlock/try, DelayThread, GetSystemTimeLow, event flags, CpuSuspend/ResumeIntr) with kernel objects and wait queues: threads (create/start/exit/delete/wait-end/sleep/wakeup/suspend/resume/priority/refer), semaphores, event flags, mutexes, lwmutexes (user workarea per `references/uofw/src/kd/usersystemlib/lwmutex.c`), callbacks with real guest delivery (`sceKernelCheckCallback`, *CB waits, return sentinel `0x24`). uOFW threadman is unreversed, so error codes/edge cases follow `references/pspautotests/tests/threads/**/*.expected`; PPSSPP only cross-checked.
- [VERIFIED] Scheduling: strict priority, FIFO within a level, immediate preemption when a waker readies a higher-priority thread. Virtual clock: +1 us per HLE call (`kSyscallCostUs`, [INFERRED] policy), idle jumps to the earliest deadline, deadlock (all threads waiting without a deadline) stops with a named list. VBlank waits use a 16,683 us period on that clock; `sceAudioOutputBlocking` follows uOFW's one-queued-buffer model and retries at the stub when the slot frees; `sceUmdActivate` notifies the registered UMD callback (hardware: `pspautotests/tests/umd/callbacks/umd.expected`; argument `0x32` is [INFERRED]).
- [VERIFIED] `test_threadman_sync` (CTest `p3p_threadman_sync`) covers each primitive's errors, blocking/wake/preemption, timeouts (zero and elapsed, remaining written back), delete-wakes, lwmutex handover and `numWaitThreads`, recursion/overflow, sleep/wakeup counting, wait-end status, callback frames (check + CB wait, non-zero return deletes), deadlock detection and blocking audio retry.
- [VERIFIED] 14/14 CTest, `--verify-bootstrap` PASS. Two `--run-until-blocker --max-dispatches 5000000` replays are byte-identical, SHA-256 `BA99ED613474E6633FA5DB90D04C1C17BDF34A1FDF3D5C56EF816FF84D2D97DD`. The game now passes the old audio blocker, delivers the UMD callback, and initializes CRI middleware: threads `SceWaveMain` (7), `CriThread` x3 (10/14/17), `CRI ADX Audio` (28), `CRI ADX File` (29), `CRI Wave out` (30). UIDs moved because semaphores/flags now take real UIDs.
- [INFERRED] Thread stacks still bump down from `0x09FF0000` outside SysMem (which grows up from `0x08ED0000`); they can only collide if both regions meet. [WRONG] as a safety statement: nothing checked that they meet (code review 2026-10-08); fixed in #7.

Immediate blocker: missing `sceAudio::0x95FD0C2D` (`sceAudioChangeChannelConfig`), caller `0x08B64F90`, `user_main` UID 2.

## Interpreter fallback (2026-10-01)

- [VERIFIED] `core/src/interpreter.cpp` executes any guest PC without a registered AOT entry. Instruction semantics mirror `recomp/PSPRecomp/tools/codegen_main.cpp` (same helpers, same link/delay-slot/condition order). `Runtime` gained a fallback hook (`set_runtime_fallback_hook`): with it installed the outer loop uses exact per-PC lookup, and a unit entered at a non-entry PC returns to the dispatcher (`Runtime::unregistered_entry`) instead of stopping. The first entry at each PC is logged as `interpreter_enter`; `--no-interpreter` restores the old stop.
- [VERIFIED] `test_interpreter_diff` (CTest `p3p_interpreter_differential`): from identical CPU/RAM/VRAM state, AOT(+fallback) and pure interpretation must agree on all GPR/HI/LO/FPR/FCR31/VFPU state, RAM, VRAM, last transfer and stop class after N recorded transfers (`Runtime::transfer_budget`). Default: 400 fully-lowerable analyzer functions x 3 register seeds (every odd seed starts at an interior unregistered PC) = 1,200 cases, 0 failures. Extended run: 500 functions x 4 seeds, budget 1,000: 2,000 cases, 69,093 transfers, 1,016 fallback entries, 0 failures.
- [VERIFIED] Real-execution check: a MANUAL build with only the 114 original `p3p_functions.csv` groups and **no frontier seeds** stops at `0x08B1C594` with `--no-interpreter`, but with the interpreter reaches the same `sceAudio::0x136CAF51` blocker as AUTO (39 interpreter entries, 17 PCs, 2,534 instructions). Its 206 semantic events (all HLE calls, arguments, results) are identical to the AUTO run.
- [VERIFIED] That comparison exposed a codegen bug, now fixed in `codegen_main.cpp`: a fixed transfer to an import stub inside the same CFG/unit became a `goto` into the stub's `jr ra` (P3P's tail call `j sceKernelCpuResumeIntr` at `0x08B73E24`), silently skipping the HLE. Import checks now precede local labels, MANUAL mode gets the stub set, and AUTO no longer emits the 221 stub bodies (751,453 PCs / 170,803 entries).
- [VERIFIED] 13/13 CTest, `--verify-bootstrap` PASS, `chase_frontier.py --check-only --output .tmp/interp-check` PASS. AUTO replays are byte-identical, SHA-256 `65D6315C6BDC88B922B1388511AFB6B2441B9EB3F2DDB5488429FC5D3DB4A767`; blocker unchanged (missing `sceAudioOutputBlocking`, UID 5).
- [UNVERIFIED] pspautotests CPU/FPU PRX were not run: their harness needs newlib stdio over `sceIo`/`host0:`, semaphores and thread creation. Planned once ThreadMan and IoFileMgr exist.

## Whole-.text AOT generation (2026-10-01)

Default build is now `P3P_AOT_MODE=AUTO`: `psp_recomp --auto` lowers the whole analyzer CFG instead of the 21-seed manifest. `MANUAL` remains for the legacy frontier tooling.

- [VERIFIED] `psp_recomp profiles/p3p/game/eboot.elf --auto <dir> 0x08804000 16384`: 21,965 function seeds (same list as `p3p_report_functions_auto.csv`), 751,674 emitted instruction PCs, 171,024 block entries, **237 units x 16 KiB** + registry, 123 MB of C++, generated in ~40 s. Layout is pinned in `profiles/p3p/config/aot_layout.cmake` and checked by `tools/verify_aot_layout.py`.
- [VERIFIED] Clean `p3p_aot` build, GCC 16.1 `-O2`, `-j10`, i5-12400F / 16 GB: **780 s wall, 4.8 GiB peak RSS** (all compilers). Largest unit (`generated_unit_0049`): 21.3 s / 570 MiB at `-O2`, 13.6 s at `-O1`. Objects: 238 files, 101.6 MiB; `p3p_pc_bootstrap.exe` 79.8 MiB (77.4 MiB text). Incremental regeneration only recompiles changed units (Ninja restat).
- [VERIFIED] Minimal `recomp/PSPRecomp` fixes required for volume (each commented `P3P3DS`): `codegen_main.cpp` in-place `text.replace()` lowering was O(n^2); a `JAL` to an import stub re-emitted forever (`continue` without advancing `pc`); direct unit chaining named non-existent units for targets without a block entry (data decoded as code, e.g. `0x08B80BE0 -> 0x0C382C34`). `allegrex_context.hpp` `_ct` scalar helpers now mirror the runtime helpers for indices >= 144 (P3P uses `mfvc $zero,255` = `0x486000FF`).
- [VERIFIED] 12/12 CTest, `--verify-bootstrap` PASS, `py -3 -B tools/chase_frontier.py --check-only --output .tmp/auto-check` PASS (independent regeneration byte-identical for all units). Two `--run-until-blocker` replays are byte-identical, SHA-256 `77F38CDCED51D38E1130CEDEC011B7647CDD17B694143716DC2686A41F5DDF05`; blocker unchanged: missing `sceAudio::0x136CAF51` from `0x08B650F8`, UID 5. 171,026 registered entries.
- [INFERRED] Manual seed `0x08B13400` (`p3p_functions.csv`) is an interior loop PC, not a function entry: it is covered as an instruction but not a registered block entry in AUTO mode. Such PCs are the interpreter fallback's job.

## Repository hygiene (2026-09-30)

- [VERIFIED] `build/generated/p3p_generated.cpp` (derived from the proprietary EBOOT) is no longer tracked; CMake regenerates it (`CMakeLists.txt` `P3P_GENERATED_CPP`). It remains in history since `62edefb`; purging requires a maintainer-run `git filter-repo`, not done here.
- [VERIFIED] `logs/p3p_bootstrap_latest.log` and `profiles/p3p/config/frontier_checkpoint.json` contain only addresses/counters/hashes, no game bytes.
- [VERIFIED] at the time: no top-level LICENSE existed and `recomp/PSP-recompilation-project` (with `font/jpn0.pgf`, a PSP firmware font, and `SDL3.dll`) was tracked. Both changed later: LICENSE (MIT) was added in `55c4f31` and the research trees were untracked in `b322cfd`. `p3p_generated.cpp` (`62edefb`..`f9c9216`), `jpn0.pgf` and `SDL3.dll` remain in the pushed history; removing them needs a maintainer-run history rewrite (agents may not, CLAUDE.md section 17). `logs/` is ignored, so the log cited above is a local file.

## Older entries

The frontier-chasing log of September 2026 (UMD, audio and thread-entry blockers before whole-.text AOT, the frontier checker workflow) was removed on 2026-10-06; it is in the git history of this file.

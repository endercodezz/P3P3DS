# P3P3DS

**P3P3DS** runs *Shin Megami Tensei: Persona 3 Portable* (`ULUS-10512`, North American release) natively on the **New Nintendo 3DS / New 3DS XL / New 2DS XL**. The game's code is statically recompiled to C++ and runs on a small PSP kernel layer; it is not a general PSP emulator.

© 2026-2027 [endercodezz](https://github.com/endercodezz) and [contributors](https://github.com/endercodezz/P3P3DS/graphs/contributors). Licensed under [GPL-3.0-or-later](#license).

## Status: playable, early

- **New 3DS** (maintainer's New 2DS XL, 0.5.0): **runs stably with sound**, saving and loading work. The opening movie is the one thing that does not play yet. Measured in 0.4.0: 30 fps (the game's own target) in the field, during a Persona summon and in the first battle, 99-100 % of real time, with one drop to 29 fps in battle.
- **PC development runner**: boots through the logos, the opening movie (black frames, with its sound), the title screen with audio and, with scripted input, New Game, name entry, the first night in the dorm and the walk to school. Runs are bit-for-bit deterministic.

### Known issues

All issues are tracked on [GitHub Issues](https://github.com/endercodezz/P3P3DS/issues).

| Issue | State |
|---|---|
| Opening movie skipped ([#19](https://github.com/endercodezz/P3P3DS/issues/19)) | always skipped on the 3DS ([#218](https://github.com/endercodezz/P3P3DS/issues/218)); no H.264 decoder yet (the ATRAC3plus sound decodes) |
| Speed in later dungeons and large battles ([#179](https://github.com/endercodezz/P3P3DS/issues/179)) | 30 fps measured in the first battle and the field; a player reports 4-5 fps near floor 25 of Tartarus |
| Old 3DS / 2DS: "Out of memory" at start ([#24](https://github.com/endercodezz/P3P3DS/issues/24)) | not supported: needs about 100 MB and the New 3DS CPU; the Old 3DS has at most 96 MB and 268 MHz without L2 cache |
| FPU/VFPU edge cases (`vsin`/`vcos`, `divu` by zero, NaN signs) ([#12](https://github.com/endercodezz/P3P3DS/issues/12)) | small numeric differences |

Bug reports help most with `sdmc:/p3p3ds/report.txt` attached (build, speed, where the time goes).

## Running on a New 3DS

There is **no download of the game**: the `.3dsx` contains code generated from the game's executable, so it must never be shared. The **P3P3DS Launcher** makes `p3p3ds.3dsx` from your own copy on your computer.

You need:
- a New 3DS / New 3DS XL / New 2DS XL with custom firmware and the Homebrew Launcher;
- your own *Persona 3 Portable* `ULUS-10512` ISO;
- Windows 10/11, Linux x86-64 or macOS 13+ on Apple silicon with [devkitPro](https://devkitpro.org/wiki/Getting_Started) and its **3DS Development** component (`dkp-pacman -S 3ds-dev` on Linux and macOS).

### With the P3P3DS Launcher (beta)

The launcher comes with 0.5.0 and replaces the Builder's window. Releases up to 0.4.1 hold the Builder instead: unpack its archive and run `P3P3DS-Builder`.

1. Download the launcher from [Releases](https://github.com/endercodezz/P3P3DS/releases):
   - Windows: `P3P3DS.Launcher-win-x64-Setup.exe`, or the `Portable.zip`;
   - Linux x86-64: `P3P3DS.Launcher-linux-x64.AppImage` (make it executable);
   - macOS on Apple silicon: `P3P3DS.Launcher-osx-arm64-Setup.pkg`, or the `Portable.zip`.

   The Windows portable zip holds one program to start, `P3P3DS.Launcher.exe`; `licenses/` has the licence texts and `current/` everything else. Keep them together.

   The packages are not signed, so Windows and macOS ask before the first start.
2. Open **Build game**, choose your ISO. If the SD card is in the computer, choose it on the **Copy to SD card** tab. devkitPro is found when installed in the usual place; otherwise set it in **Settings**.
3. For a fan translation choose it under **Game language**, get its package from the page the launcher opens, unpack it and select the folder. Known now: Russian 0.8.3 by Kotone Team. Its files go to the SD card (or folder) you chose, together with the build made for it. The Spanish translation by HxCannon (1.4 DUB, and UNDUB with Japanese voices) is a complete ISO instead: choose that ISO in step 2 and leave **Game language** at the original.
4. Press **Build 3DSX** and wait 5-15 minutes; an interrupted build continues where it stopped.
5. Press **Install to SD** on the **Copy to SD card** tab, or **Send to the console** on the **Send over Wi-Fi** tab with [ftpd](https://github.com/mtheall/ftpd) running on the console (the translation, mods and textures go along), or copy the files as shown [below](#on-the-sd-card). Both tabs also take a `.3dsx` you built earlier; over Wi-Fi an ISO that is already on the console need not be sent again.

The launcher is in English, Spanish and Russian (the button with the globe), downloads its own updates from GitHub releases (Settings turns this off) and shows what is new in each. The package contains no game data: the launcher, the console Builder that does the work, the prebuilt 3DS runtime, the code generator and the mod tools.

#### The Builder in a console

`P3P3DS-Builder` is in the `builder/` folder of the launcher (`current/builder/` in the Windows portable zip; unpack the AppImage with `--appimage-extract`) and works without it: `P3P3DS-Builder --iso <iso> [--devkitpro <dir>] [--out <file>] [--jobs <n>]`, with `--cli` on Windows. `--list-translations` prints the known translations; `--translation <id> --translation-package <unpacked folder> --sd <SD card or folder>` builds with one. On Linux and macOS devkitPro is looked up in `$DEVKITPRO`, then `/opt/devkitpro`; on NixOS run it inside `p3p-3ds` from `shell.nix`. It asks GitHub for the latest release and names a newer one (nothing is downloaded or sent): `--check-update` prints the check alone; `--no-update-check` or `P3P3DS_NO_UPDATE_CHECK=1` turns it off. For a launcher or script that runs the Builder, `--progress-json` (any console mode, both systems) writes one JSON object per line on stdout (`start`, `progress`, `log`, `translation`, `update`, `done`; format in `platform/pc/builder/progress_json.hpp`) and the usual text on stderr.

### Move a save between a PSP or PPSSPP and P3P3DS

The launcher's **Saves** page works in both directions.

- **From a PSP or PPSSPP to P3P3DS**: choose the save folder (`PSP/SAVEDATA/ULUS10512DATA00` on the memory stick or in PPSSPP; the last two digits are the slot) and your SD card, and press **Import to SD**.
- **From P3P3DS to a PSP or PPSSPP**: choose the save on the SD card (`p3p3ds/ms0/PSP/SAVEDATA/ULUS10512DATA00`) and the memory stick or PPSSPP's `memstick` folder, and press **Export save**. The copy is encrypted as the game does it on a PSP.

In a console:

```bash
P3P3DS-Builder --import-save <save folder> --sd <SD card> [--replace]
P3P3DS-Builder --export-save <P3P3DS save folder> --to <memory stick or SAVEDATA folder> [--replace]
```

The save keeps its slot; rename the folder first to move it to another one. A taken slot is replaced only after you agree (`--replace`), and the old save is kept in a folder ending in `.old`. The original is not changed; a damaged save is refused.

### Texture packs and mods

The launcher's **Mods** page installs into the `p3p3ds` folder of the place you choose: the SD card, or any folder you copy to the card's root later. Its **Installed** tab lists what is there and removes it.

- **Install textures**: a PPSSPP pack (the folder with `textures.ini`) is converted for the 3DS into `p3p3ds/textures/` ([p3p-texpack](tools/texpack/README.md)). Run `p3p-texpack inspect <pack-dir>` to check the PNG files before installation.
- **Install mod**: a mod folder (with `data` inside, laid out like `bind/`) or its `.cpk` is compared with your ISO and built into `p3p3ds/mods/bind/` ([p3p-cpk](tools/cpk/README.md) `bind`). Several mods can be installed, also with a translation: the page lists them, the top one wins where two change the same file, and each can be moved or removed. Files it cannot place are listed and the game keeps its own copies.

An installed texture pack, or a mod installed another way, is replaced only after you agree, and the old one is kept as `.old`. **Open tools folder** opens the tools for the command line. In a console:

```bash
P3P3DS-Builder --install-texture-pack <pack folder> --sd <SD card or folder> [--max-size <n>] [--replace]
P3P3DS-Builder --install-mod <mod folder|mod.cpk> --iso <your ISO> --sd <SD card or folder> [--replace]
P3P3DS-Builder --list-mods --sd <SD card or folder>
P3P3DS-Builder --arrange-mods <id,id,...|none> --iso <your ISO> --sd <SD card or folder>
```

### On the SD card

```text
SD card
├── 3ds/
│   └── p3p3ds.3dsx
└── p3p3ds/
    └── <any name>.iso       <- your ULUS-10512 image (the first .iso found is used)
```

The runner creates `p3p3ds/ms0/` (memory stick, saves in `ms0/PSP/SAVEDATA/`), `p3p3ds/mods/` and `p3p3ds/report.txt`. Start **P3P3DS** from the Homebrew Launcher. Azahar works too, in New 3DS mode with the ISO on its virtual SD card.

| 3DS | PSP |
|---|---|
| A / B / Y / X | Cross (confirm) / Circle (back) / Square / Triangle (setting: or B / A by position) |
| D-Pad, Circle Pad | D-Pad, analog stick |
| L / R, START, SELECT | L / R, START, SELECT |
| C-stick left / right in Tartarus | L / R camera rotation |
| Circle Pad in menus | also the D-Pad |
| START + SELECT | quit P3P3DS |

- The top screen shows the game. The bottom screen is a touch menu: **Settings** (saved to `sdmc:/p3p3ds/config.ini`), **Debug** (fps, speed, memory and where the time goes; *Save report* writes it to `sdmc:/p3p3ds/report.txt`, also written at start and on exit) and **Credits**. In the report, `tex B` shows active texture bytes, bytes waiting for GPU completion, their peak, and cumulative eviction and scan counts.
- Settings: *Save the report every 5 s* (for crashes; can stutter on a slow card), *Sound*, *A confirms, B goes back* and *Circle Pad in menus, C-stick camera* (both on by default), *Faster battle animations* and *Faster Tartarus walking* (off by default: faster than the PSP), and developer options ([`docs/3DS_PLATFORM.md`](docs/3DS_PLATFORM.md) section 10). The old empty switch files (`play_movies.txt`, ...) still work for keys `config.ini` does not set.
- Save and load through the list on the bottom screen (D-Pad to choose, A to confirm, B to go back).
- "Out of memory" on a New 3DS means the Homebrew Launcher started with a smaller memory mode than the game needs.

## Architecture

```text
Decrypted P3P executable (Allegrex MIPS ELF)
        │  psp_recomp --auto (recomp/PSPRecomp)
        ▼
237 C++ units of 16 KiB  ──  GCC on PC, devkitARM GCC on the New 3DS
        ▼
P3P3DS runtime (core/)
  ├── interpreter fallback for code the static analysis missed
  ├── PSP HLE kernel: SysMem, ThreadMan (deterministic virtual clock), IoFileMgr,
  │   ModuleMgr, UMD, Display, Ctrl, Audio, SasCore, Mpeg, ...
  ├── VFS: UMD ISO9660, memory stick, mod chain
  └── GE display-list executor → renderer interface
        ├── platform/pc:  software renderer, frame dumps, WAV, event traces
        └── platform/3ds: citro3d renderer on the PICA200 (GE back end on CPU core 2)
```

Kernel services implement only what P3P imports, with contracts from uOFW, PSPSDK and pspautotests hardware output. Details: [`docs/3DS_PLATFORM.md`](docs/3DS_PLATFORM.md), [`docs/ARCHITECTURE_OPTIONS.md`](docs/ARCHITECTURE_OPTIONS.md).

For code generation experiments, add `--local-integer-leaves` to a `psp_recomp --auto` invocation with `--no-transfer-records`. This uses local variables for registers in small, forward-only integer functions without memory accesses or calls. The Builder and normal builds leave it off. See [the #210 measurements](docs/VERIFICATION.md#integer-leaf-registers-210).

### Mods and translations

The runtime is language-neutral: no strings, fonts or translation hacks are built in. P3P3DS [registers mod layers](profiles/p3p/config/mod_support.hpp) with the game’s archive loader at startup. The game resolves files in this order without an external patch list:

```text
sdmc:/p3p3ds/mods/bind/<path>          loose files (PSP: ms0:/PSP/P3P/bind/)
sdmc:/p3p3ds/mods/mod.cpk, mod1-3.cpk  mod archives
disc0:/PSP_GAME/USRDIR/umd0.cpk, umd1.cpk   original archives
```

Direct loading requires a named CPK with a complete TOC header, including `TocSize`. Its index and workspace must fit in the remaining 4 MiB shared by the mod layers. Invalid or oversized indexes are skipped. For other layouts, try **Install mod** in Builder and check its report for unresolved files.

On PC, `--mods <dir>` maps `ms0:/PSP/P3P` to a folder. Translations may need more than files (fonts, encoding tables, `.bmd`/`.bf` scripts, executable hooks).

## Repository structure

```text
core/            target-agnostic runtime: HLE kernel, VFS, interpreter, GE executor, software renderer
platform/pc/     PC development runner and the P3P3DS Builder
platform/3ds/    New 3DS runner (.3dsx)
profiles/p3p/    P3P profile: AOT layout, patches, addresses, input scripts
recomp/PSPRecomp static recompilation framework (P3P3DS fork of PSPRecomp by Jessica Natalia)
tests/           CTest suites
tools/           build and analysis scripts, p3p-cpk, p3p-bindiff, p3p-texpack
experiments/     standalone analyses and checks
docs/            current state, roadmap, claim registry, research notes
```

## Building from source

Requirements: CMake 3.20+, Ninja, a C++20 compiler (tested with GCC 16.1 / MinGW-w64), Python 3.10+, about 5 GB of RAM (a clean build of the generated code takes about 11 minutes on 12 threads). Optional: Rust for `tools/cpk`, `tools/texpack` and `tools/bindiff`, devkitPro `3ds-dev` for the 3DS build.

### Game files

The repository contains no game data. Prepare your own ISO once:

```bash
python tools/prepare_game.py "/path/to/Persona 3 Portable.iso"
```

It checks the ISO and `PARAM.SFO`, decrypts `EBOOT.BIN` to `profiles/p3p/game/eboot.elf`, checks its SHA-256 and extracts `USRDIR/` (all gitignored). It uses `build/p3p_prepare_elf` when built (the Builder's code), else Python (`--python-only`); `--decrypted-eboot <elf>` takes an already decrypted executable. The runner reads game data from the ISO: keep it in the repository root or pass `--umd <iso>`.

### PC build and tests

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j10
ctest --test-dir build -j6
```

Without `profiles/p3p/game/eboot.elf` the game-derived targets (AOT code, PC runner, tests that run game code) are skipped; everything else builds. `-DP3P_AOT_TRANSFER_RECORDS=OFF` drops per-branch diagnostics (about 17 % faster, no transfer trace for the frontier tooling).

### New 3DS build

Needs devkitPro with the 3DS packages and the host build (for `psp_recomp`); run from devkitPro's msys2 shell:

```bash
export DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM
cmake -S platform/3ds -B build/3ds -G "Unix Makefiles" -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/3DS.cmake -DCMAKE_BUILD_TYPE=Release
make -C build/3ds -j10
```

The result, `build/3ds/p3p3ds.3dsx`, embeds code from your game executable: for your own use only.

### New 3DS build on macOS without CMake (experimental)

The release has a macOS Builder (above); this script builds everything from source instead, with no CMake: the Xcode command line tools, Python 3 and devkitPro's `3ds-dev`. CI does not run this script; CTest `p3p_build_mac_script` compares its flags and file lists with CMake.

```bash
tools/build_mac.sh "/path/to/Persona 3 Portable.iso"
```

It compiles the Builder and its `sdk/` folder, then runs it. The result is `build/mac/output/p3p3ds.3dsx` (a second argument chooses another build folder): for your own use only.

With the 3DS's SD card plugged in (or `SD=<folder>`) it asks first, then copies the `.3dsx` and your ISO onto the card. `tools/build_mac.sh --sdk-only [build folder]` builds only `psp_recomp` and `sdk/`, without an ISO.

### Builder release

```bash
cmake --build build --target p3p3ds_builder
python platform/pc/builder/make_release.py --version <x.y.z> --devkitpro <devkitPro folder>
```

`make_release.py` needs the host build, `build/3ds/` and the mod tools (`--texpack` / `--cpk` for other paths); it writes `out/P3P3DS-Builder-<version>/` and a `.zip` (Windows) or `.tar.gz` (Linux, macOS). `python platform/pc/launcher/package.py out/P3P3DS-Builder-<version>` then wraps that folder with the launcher into the Velopack package and update feed in `out/launcher/packages/<rid>/<version>/`. It needs the .NET 10 SDK and, because the launcher is compiled with Native AOT, the system's C++ linker: Visual Studio's C++ tools on Windows, `clang` and `zlib1g-dev` on Linux, Xcode on macOS. `--previous github` (used by CI) adds a delta package against the last release. Normally CI does both and publishes only the launcher packages: bump `FileVersion` in `platform/pc/builder/builder.rc` and write the version's section of [`docs/RELEASE_NOTES.md`](docs/RELEASE_NOTES.md) in a pull request, then tag `master` with `v<version>`; `.github/workflows/release.yml` builds, checks (`platform/pc/launcher/release_files.py`) and publishes the release. Run by hand, it does all but the publishing.

### Continuous integration

`.github/workflows/ci.yml` runs on every pull request and push to `master`, without game data: Linux (GCC 14), Windows (MSYS2 UCRT64) and macOS (Apple clang, Apple silicon) host build + CTest, the New 3DS runtime in the `devkitpro/devkitarm` container, `tools/texpack`, and `tools/cpk` on all three systems. `.github/workflows/bindiff.yml` checks the developer tool `tools/bindiff` on both systems only when it changes. `master` takes changes only through pull requests; the maintainer's are merged automatically when these checks pass (`.github/workflows/automerge.yml`), and their branches are then deleted (`.github/workflows/delete-branch.yml`).

### Run the game on PC

```bash
./build/p3p_pc_bootstrap.exe --run-until-blocker --max-dispatches 20000000 \
    --frames-dir .tmp/frames --frame-every 60 --wav .tmp/p3p.wav --dump-events .tmp/run.json
```

Reaches the title screen in about 45 s and prints the stop reason. Two runs with the same options give byte-identical traces, frames and audio.

| Option | Purpose |
|---|---|
| `--run-until-blocker` | run until a missing service, a fault or the dispatch budget |
| `--max-dispatches <n>` | dispatch budget (20M ≈ title screen) |
| `--umd <iso>` | game image mounted as `disc0:` (default: the single `*.iso` in the working directory) |
| `--ms0 <dir>` / `--mods <dir>` | memory stick root (default `out/ms0`) / folder mapped to `ms0:/PSP/P3P` |
| `--input <file>` | vblank-keyed controller script (format in `core/include/p3p3ds/input.hpp`) |
| `--gamepad` | read XInput controller 0 |
| `--frames-dir <dir>` `--frame-every <n>` | write displayed frames as BMP |
| `--wav <file>` | mix all game audio into a 44.1 kHz stereo WAV |
| `--dump-events <json>` / `--io-trace <csv>` | execution trace / file reads |
| `--draw-log <file>` `--draw-log-from <frame>` | GE draw state of two displayed frames |
| `--texture-pack <dir>` | use a converted texture pack |
| `--profile` | wall-time split between HLE, GE and interpreter |
| `--no-interpreter` | stop at code without AOT instead of interpreting |
| `--verify-bootstrap` | fixed early-boot checkpoint used by CTest |

## Documentation

- [`docs/CURRENT_STATE.md`](docs/CURRENT_STATE.md): what works, with evidence for every claim.
- [`docs/NEXT_STEPS.md`](docs/NEXT_STEPS.md): roadmap.
- [`docs/VERIFICATION.md`](docs/VERIFICATION.md): claim registry.
- [`docs/3DS_PLATFORM.md`](docs/3DS_PLATFORM.md): New 3DS backend, measurements and debug switches.
- [`AGENTS.md`](AGENTS.md): engineering rules for contributors and coding agents (`CLAUDE.md` imports it); skills in `.agents/skills/`.

## License

Copyright (C) 2026-2027 enderlit (aka endercodezz) and contributors.

P3P3DS is free software: you can redistribute it and/or modify it under the terms of the [GNU General Public License](LICENSE) as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version (`GPL-3.0-or-later`). It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

- P3P3DS moved from the MIT License to the GPL on 2026-12-13 (#231): commit `90b3235` is the last revision under MIT. Earlier revisions, releases v0.1.0 to v0.4.1 included, keep the MIT License; from the next commit the combined project is distributed under GPL-3.0-or-later, as MIT permits. [`LICENSES/MIT.txt`](LICENSES/MIT.txt) keeps the MIT notice and credits everyone who contributed under it.
- [`REUSE.toml`](REUSE.toml) gives the licence of every file in SPDX terms. New contributions are accepted under GPL-3.0-or-later: see [`CONTRIBUTING.md`](CONTRIBUTING.md).

`recomp/PSPRecomp` is P3P3DS's fork of [PSPRecomp](https://github.com/jessicanataliagta/PSPRecomp) by Jessica Natalia with new P3P3DS modifications under GPL-3.0-or-later. Upstream and earlier MIT code retain the MIT license and original copyright notice ([`recomp/PSPRecomp/LICENSE`](recomp/PSPRecomp/LICENSE)); upstream's unused GTA: Vice City Stories profile is not included. The Launcher ships dependency notices in `licenses/THIRD-PARTY-NOTICES.txt`. The separately licensed audio component is [`third_party/atrac3plus`](third_party/atrac3plus/README.md), a C++ port of FFmpeg's ATRAC3plus decoder for the movie sound, which is under the **GNU LGPL 2.1 or later** ([`COPYING.LGPLv2.1`](third_party/atrac3plus/COPYING.LGPLv2.1)); P3P3DS links it statically, and the release ships its licence and keeps it a separate library so it can be relinked. Research sources are not part of the repository: [`docs/REPOSITORIES.md`](docs/REPOSITORIES.md) lists them (the build does not need them; tests that compare against pspautotests skip without a local copy). Game data is never part of the repository.

## Legal notice

- P3P3DS is an independent reverse-engineering and open-source research project.
- It is not affiliated with, endorsed by, or connected to Atlus, SEGA, Sony Interactive Entertainment, or Nintendo.
- No proprietary game binaries, copyrighted assets, encrypted firmware keys, or commercial code are distributed in this repository.
- All reverse engineering data and HLE implementations come from independent analysis, open-source references (`pspsdk`, `uofw`) and public community research.

## Upstream References & Credits

P3P3DS stands on many open projects. Full inventory with licences and how each is used: [`docs/REPOSITORIES.md`](docs/REPOSITORIES.md). Code is never copied from GPL emulators; they are read as behaviour references.

**Static recompilation**

- [PSPRecomp](https://github.com/jessicanataliagta/PSPRecomp) by Jessica Natalia — C++20 static recompilation framework. P3P3DS is built on it: `recomp/PSPRecomp` is our fork, developed further here, with the original license and copyright kept.
- [Yakumo](https://github.com/TeamGDB/Yakumo) by TeamGDB — Static recompilation port of *Monster Hunter Portable 3rd HD Ver.*
- [PSP-recompilation-project](https://github.com/sal063/PSP-recompilation-project) by sal063, [psprecomp](https://github.com/sp00nznet/psprecomp) by sp00nznet, [psprecomp](https://github.com/wizardengineer/psprecomp) by wizardengineer — other PSP static recompilers, design comparison.

**Media**

- [FFmpeg](https://ffmpeg.org) — the ATRAC3plus decoder by Maxim Poliakovski, ported to C++ in `third_party/atrac3plus` (LGPL-2.1-or-later), and the reference decode the movie tools compare against.

**PSP behaviour and hardware**

- [PPSSPP](https://github.com/hrydgard/ppsspp) by Henrik Rydgård & contributors — PSP emulation ground truth and HLE reference.
- [pspautotests](https://github.com/hrydgard/pspautotests) — Hardware behavioral test suite (the HLE tests replay its expected outputs).
- [uOFW](https://github.com/uofw/uofw) — Reverse-engineered PSP firmware modules (kernel, ThreadMan, IoFileMgr, audio).
- [PSPSDK](https://github.com/pspdev/pspsdk), [vfpu-docs](https://github.com/pspdev/vfpu-docs), [prxtool](https://github.com/pspdev/prxtool), [psp-ghidra-scripts](https://github.com/pspdev/psp-ghidra-scripts) by pspdev — SDK headers and GE command list, VFPU documentation, PRX and NID tooling.
- [ghidra-allegrex](https://github.com/kotcrab/ghidra-allegrex) by kotcrab — Allegrex/VFPU processor module for Ghidra.
- [JPCSP](https://github.com/jpcsp/jpcsp) — Independent PSP emulator, second behaviour reference.

**Nintendo 3DS**

- [libctru](https://github.com/devkitPro/libctru), [citro3d](https://github.com/devkitPro/citro3d), [citro2d](https://github.com/devkitPro/citro2d), [3ds-examples](https://github.com/devkitPro/3ds-examples) and [picasso](https://github.com/devkitPro/picasso) by devkitPro — 3DS homebrew SDK, GPU library, samples and the PICA200 shader assembler.
- [nihstro](https://github.com/neobrain/nihstro) by neobrain — PICA200 shader assembler/disassembler, encoding cross-check.
- [Azahar](https://github.com/azahar-emu/azahar) — 3DS emulator used for testing builds.
- [DaedalusX64-3DS](https://github.com/MasterFeizz/DaedalusX64-3DS) by MasterFeizz — Battle-tested Citro3D rendering and NDSP audio pipeline for MIPS on 3DS.
- [GLASS](https://github.com/kynex7510/GLASS) by kynex7510 — OpenGL ES 2 layer over the PICA200, platform research.

**Persona 3 Portable and modding**

- [zarroboogs](https://github.com/zarroboogs/p3p-patches) & [DniweTamp](https://github.com/DniweTamp/Persona-3-Portable-Mod-Menu) — P3P community patches and reverse engineering research.
- [Atlus-Script-Tools](https://github.com/tge-was-taken/Atlus-Script-Tools), [Amicitia](https://github.com/tge-was-taken/Amicitia) and [AtlusFileSystemLibrary](https://github.com/tge-was-taken/AtlusFileSystemLibrary) by TGE, [AemulusModManager](https://github.com/TekkaGB/AemulusModManager) by TekkaGB, [CriFsV2Lib](https://github.com/Sewer56/CriFsV2Lib) by Sewer56, [CriPakTools](https://github.com/esperknight/CriPakTools) by esperknight — Atlus script, archive and CPK tools.
- [Persona 3 Dual](https://github.com/p3d-project/persona-3-dual) by the p3d-project team — Nintendo dual-screen Persona UI/presentation and constrained handheld-rendering reference.

**Other static recompilation and runtime references**

- [XenonRecomp](https://github.com/hedge-dev/XenonRecomp) by hedge-dev — Xbox 360 PPC-to-C++ static recompilation architecture/analysis reference.
- [ReXGlue](https://github.com/rexglue/rexglue-sdk) by Tom Clay & contributors — Xbox 360 AOT runtime and Xenia-derived platform architecture reference.
- [Xenia](https://github.com/xenia-project/xenia) by Ben Vanik & contributors — Kernel, memory, and GPU architecture reference for Xbox recomp ecosystem.
- [N64Recomp](https://github.com/N64Recomp/N64Recomp) by Mr-Wiseguy & contributors — MIPS static recompilation, indirect calls, relocations and jump-table reference.
- [N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime), [Zelda64Recomp](https://github.com/Zelda64Recomp/Zelda64Recomp) and [UnleashedRecomp](https://github.com/hedge-dev/UnleashedRecomp) — runtimes and complete recompiled games.

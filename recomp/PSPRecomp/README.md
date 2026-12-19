# PSPRecomp

> **P3P3DS fork.** This directory is P3P3DS's fork of [PSPRecomp](https://github.com/jessicanataliagta/PSPRecomp) by Jessica Natalia, developed further as part of P3P3DS (see the P3P3DS `AGENTS.md`, section 5). New P3P3DS modifications after 90b3235 are GPL-3.0-or-later, and `include/psprecomp/vfpu_trig.hpp` comes from PPSSPP (GPL-2.0-or-later). The original copyright and MIT license are kept in [`LICENSE`](LICENSE). The text below is the upstream README with short P3P3DS notes.

PSPRecomp is a static recompilation framework for PSP software. It reads an Allegrex/MIPS executable, analyzes guest code, emits C++ translation units, and runs them through a native host runtime instead of shipping a PSP interpreter or JIT.

The repository is split between a reusable framework and game-specific profiles. The first working profile is GTA: Vice City Stories (`profiles/vcs`). P3P3DS: the upstream GTA: Vice City Stories profile (`profiles/vcs`) is not part of this copy; P3P3DS does not build it (#151).

## Repository layout

```text
include/psprecomp/   Public runtime and Allegrex interfaces
src/                 ELF/PRX loading, decoder, memory, runtime and support code
tools/               Generic analyzer, recompiler and reverse-engineering helpers
tests/               Framework regression tests
configs/             Generic examples and PSP NID data
profiles/            Game-specific hosts, generated code, configuration and tests
```

Game-specific addresses, HLE behavior, native fast paths, renderer integration and generated AOT code belong under a profile. The framework should remain usable without any profile selected.

## Requirements

- CMake 3.20 or newer
- A C++20 compiler

## Build the framework only

```bash
cmake -S . -B out/framework -DPSPRECOMP_PROFILE=""
cmake --build out/framework --config Release
ctest --test-dir out/framework -C Release --output-on-failure
```

This builds `psprecomp_core`, `psp_analyze`, `psp_recomp`, `dump_function` and the framework tests.

## Build a profile

Profiles are selected with `PSPRECOMP_PROFILE`:

```bash
cmake -S . -B out/<profile> -DPSPRECOMP_PROFILE=<profile>
cmake --build out/<profile> --config Release
```

## Create another profile

See [`docs/PROFILE_GUIDE.md`](docs/PROFILE_GUIDE.md). A new title normally provides its own generated corpus, HLE/profile host, configuration, tests and optional native fast paths without modifying the framework for game-specific addresses.

## Game files

No commercial game executable or asset is included. PSPRecomp does not ship an EBOOT decryption implementation. Profiles expect files obtained from the user's own copy in the format documented by that profile.

## Source provenance

See [`docs/SOURCE_PROVENANCE.md`](docs/SOURCE_PROVENANCE.md) for the project rules around independently written code, profile boundaries, decryption and third-party source.

## Third-party code

The framework is MIT licensed. Individual profiles may include separately licensed dependencies or assets; their notices stay beside those files.

## License

Upstream PSPRecomp framework code is distributed under the MIT License. See [`LICENSE`](LICENSE).

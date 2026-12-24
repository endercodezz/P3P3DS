# p3p-cpk

Host-only CLI (Rust, no dependencies) that reads CPK archives straight from the ISO, or a loose `.cpk` such as a `mod.cpk`, without the .NET SDK. The Builder package ships it in `tools/`.

## Build and test

From the repository root, with Python 3.12+:

```bash
python tools/cpk/check.py   # Clippy, unit tests, release build, CLI tests
```

`rustup` installs the Rust version pinned in `tools/cpk/rust-toolchain.toml` on first use. Fixtures stay in `.tmp/`, the executable in `build/cpk/release/` (`p3p-cpk.exe` on Windows). The tool was written in Zig before #187; the Rust version gives the same output, files and exit codes, except that a folder given as an archive is `IsDir`.

## Commands

```bash
p3p-cpk list game.iso /PSP_GAME/USRDIR/umd0.cpk .bmd
p3p-cpk list mods/mod.cpk
p3p-cpk extract game.iso /PSP_GAME/USRDIR/umd0.cpk data/battle .tmp/extract
p3p-cpk diff mods/mod.cpk game.iso /PSP_GAME/USRDIR/umd0.cpk /PSP_GAME/USRDIR/umd1.cpk
p3p-cpk bind mods/bind my-mod game.iso /PSP_GAME/USRDIR/umd0.cpk /PSP_GAME/USRDIR/umd1.cpk
p3p-cpk patch <source> <patch.xdelta> <output>
p3p-cpk check-trace game.iso .tmp/io-trace.csv ms0:/PSP/P3P=.tmp/mods
```

- `list`: directory and name, offset, stored and extracted size, CRILAYLA compression; the optional last argument filters on a case-insensitive substring of `dir/name`. An archive it cannot read fully is an error, so it doubles as a check of a community `mod.cpk`.
- `extract`: writes files under their CPK directories, decompressed. All output paths are checked before the first write; `..`, absolute paths, names unsafe on Windows, names that collide (case or `%XX`) or a file where a folder is needed stop it with nothing written.
- `diff`: what a `mod.cpk`, a `bind/` folder or an Aemulus package does to the game's archives. Each file is `added`, `changed` or `same` by extracted content; a file under a folder named after a game file (`data/init/a.tmx` for `data/init.bin`) is `in-container`; a match that differs only in case is marked `case-differs`.
- `bind`: makes a mod usable without Aemulus. Writes a `bind/` folder with changed and new files and rebuilds the game's containers around `in-container` files (a `.tmx` inside an `.spr` too, if it has the size of the game's); copy it to `sdmc:/p3p3ds/mods/bind/` (tested in Azahar). Files it cannot place (inside an `.spr`) are `unresolved`; files at the top of a mod folder (`Package.xml`, preview picture) are `ignored`.
- `patch`: applies a VCDIFF patch such as an EBOOT patch, checking its checksums; `p3p-bindiff --elf` then shows what changed.
- `check-trace`: verifies `p3p_pc_bootstrap --io-trace`: each `.cpk` read must be metadata or lie inside one file with the same FNV-1a 64.

Exit codes: **0** success; **1** `check-trace` found differences, `diff` found anything but `same`, or `bind` left files `unresolved`; **2** usage, input or output error. Keep game files and extracts under `.tmp/`.

`experiments/cpk-check` (CriFsV2Lib, .NET) is the independent check of this tool.

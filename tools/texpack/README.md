# p3p-texpack

Host-only Rust CLI that checks PPSSPP texture packs for P3P (`textures.ini` + PNG) and converts them for the New 3DS. The Builder package ships it in `tools/`; the Builder's **Mods** tab runs `build` for you. Tracking issues: [#23](https://github.com/endercodezz/P3P3DS/issues/23), [#56](https://github.com/endercodezz/P3P3DS/issues/56).

## Commands

From `tools/texpack`:

```bash
cargo run --release -- inspect <pack dir>
cargo run --release -- keys <pack dir> > keys.txt
cargo run --release -- build <pack dir> <out dir> [--max-size 512] [--format auto|rgba8|rgb8|rgb565|rgba5551|rgba4]
cargo run --release -- encode <image.png> --format rgba8|rgb8|rgb565|rgba5551|rgba4 --out <file>
```

- `inspect` decodes each referenced PNG through IEND and lists its key, mip level, dimensions, color type and bit depth. It reports missing or corrupt images together and exits with code 1. Use UTF-8 for `textures.ini`; a line that is not UTF-8 is read as Latin-1. Section headers can end with a comment such as `[hashes] # UI` or `[hashes] ; UI`. Values are read like PPSSPP does: `#` starts a comment, `\#` is a literal `#`, and double quotes around a value are dropped. NUL bytes are invalid even in comments. Malformed sections and mip lists are errors. Lines without a key or `=`, unsupported keys and unsafe path components produce warnings; `build` lists them as `skipped`. Links resolving outside the pack are errors.
- Use `key = base.png` and `key_1 = mip.png` for PPSSPP. The converter also accepts `key = base.png|mip.png` for consecutive mip levels (#56). Current PPSSPP rejects pipes in file names (`GPU/Common/TextureReplacer.cpp`, `HasParentDirComponent` check). An empty value or a single `|` disables replacement in the converter.
- `keys` writes the pack's texture keys. The PC runner computes the same PPSSPP-compatible keys (`core/include/p3p3ds/ge/texture_replacement.hpp`): `p3p_pc_bootstrap ... --texture-keys keys.txt --texture-keys-report keys.csv` prints `[TEXKEYS]` and lists every texture key of the run and whether the pack has it.
- `build` writes the New 3DS pack format (`index.bin` + `textures.bin`, documented in `src/build.rs`): images downscaled to at most `--max-size` texels per side, RGB565 / RGBA5551 / RGBA4 chosen from the alpha channel. It refuses a pack whose `textures.ini` sets `hash` other than `xxh64` or `reduceHash = true` (the runtime looks textures up by the xxh64 of the whole texture, so nothing would match; `inspect` lists these as `problem`, `keys` warns). Paths leaving the pack (`..`, absolute, a drive) are skipped with a warning; an entry with mip levels but no level 0 is `skipped`.
- `encode` converts one image; the output equals devkitPro `tex3ds -r -z none`.

## Using a converted pack

- New 3DS: copy `index.bin` and `textures.bin` to `sdmc:/p3p3ds/textures/`. The bottom-screen report's `texpack:` line shows the texture count, replaced uploads, KiB and milliseconds spent reading.
- PC runner: `--texture-pack <out dir>`.

CI runs clippy and the tests with the pinned toolchain and regenerates the fixtures with `tex3ds` in the devkitARM container.

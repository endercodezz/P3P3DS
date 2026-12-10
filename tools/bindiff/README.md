# p3p-bindiff

Host-only CLI (Zig 0.17.1), separate from the CMake and Builder builds. It compares files byte by byte at the same positions, or, with `--elf`, the headers, segments and sections of decrypted ELF32 little-endian MIPS/PSP PRX files. It does not decrypt, relocate or match functions (use the preparation and `psp_analyze` tools for that).

## Build and test

From the repository root, with Python 3.12+:

```bash
python tools/bindiff/check.py              # format check, Debug/safe unit tests, safe build, CLI tests
python tools/bindiff/check.py --download   # download the pinned Zig (SHA-256 checked) first
build/bindiff/bin/p3p-bindiff --json old.dat new.dat
build/bindiff/bin/p3p-bindiff --elf --json old.elf new.elf
```

`p3p-bindiff.exe` on Windows; `--zig <path>` picks an existing compiler. Downloads and caches stay in `.cache/`, fixtures in `.tmp/`, the executable in `build/bindiff/`; `--download` supports x86-64 Windows and Linux and does not touch PATH. The version is pinned in `tools/bindiff/zig-version` and enforced by `build.zig`.

## Behaviour

- Exit codes: **0** byte-identical, **1** different, **2** usage, input or output error. `--help`, `--version` and `--` (paths starting with `-`) are supported. Each input must be under 256 MiB.
- Comparison is positional: an insertion shifts every later offset. `changed_bytes` counts mismatches in the common prefix, `added_bytes`/`removed_bytes` the extra tail. Ranges are half-open `[start,end)` and include tails; at most 256 ranges are emitted (`ranges_truncated`), while `range_count` and totals stay complete.
- JSON schema version 1: `mode`, input paths, byte equality, `bytes` totals and ranges, and with `--elf` an `elf` object with both headers and header, segment and section changes. ELF entries are paired by table index; added or removed entries have a null side; modified ones show both versions with file offsets and virtual addresses (no load base added). `content_equal` compares payloads and is null for missing or NOBITS entries. Section names are UTF-8 strings, or byte arrays when not valid UTF-8.
- Rejected with code 2 in ELF mode: other ELF classes, endianness or machines, extended numbering, encrypted `~PSP`, PBP containers, malformed metadata. Byte mode still compares their raw bytes.

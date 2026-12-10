---
name: psp-static-recomp
description: Guide offline static recompilation of PSP Allegrex MIPS code into C/C++ translation units, control flow analysis, jump table resolution, and VFPU lowering.
---

# Allegrex static recompilation

Use when analysing the decrypted executable, changing control-flow analysis, jump tables, instruction or VFPU lowering, or the generated units.

## 1. What the build does

- `P3P_AOT_MODE=AUTO` (default): `tools/cwcheat_patches.py` -> patch list -> `psp_recomp <elf> --auto build/generated/auto 0x08804000 16384 patches.txt [--no-transfer-records]` -> `tools/verify_aot_layout.py`. The layout is pinned in `profiles/p3p/config/aot_layout.cmake`: **237 units of 16 KiB** plus a registry (larger units cost too much compiler time and memory: the largest already needs 21 s / 570 MiB at `-O2`).
- PCs without an AOT entry run in the interpreter fallback (`core/src/interpreter.cpp`), whose semantics mirror `codegen_main.cpp`; seeds are not chased by hand.
- `--no-transfer-records` drops the per-branch `rt.record_transfer` diagnostics (PC: -9.6 % text, -17 % run time, same output); keep them for frontier tooling.

## 2. Changing the lowering

- Keep `tests/test_interpreter_diff.cpp` at 0 mismatches (AOT vs interpreter, 1,200 cases) and the `experiments/p3p-analysis/verify_decoder.cpp` ground truths (912,808 lowerable, 0 decoded-but-unlowered, 251 BREAK).
- Re-prove the game replay (`p3p-run-triage` skill). A change that should not alter behaviour must reproduce the previous replay SHA-256 exactly.
- Instruction semantics against hardware: `python tools/run_autotests.py` runs the pspautotests CPU/FPU/VFPU programs through `build/p3p_autotest` and compares with `tests/autotest_baseline.txt`; one program: `build/p3p_autotest.exe references/pspautotests/tests/cpu/vfpu/vrot.prx`. After a fix, rerun with `--update` and commit the better baseline.
- Whether P3P uses an instruction at all: `build/mnemonic_histogram.exe profiles/p3p/game/eboot.elf v cvt`.
- `recomp/PSPRecomp/tools/codegen_main.cpp` has mixed CRLF/LF endings: edit it byte-exactly (`p3p3ds-commit` skill, section 4) and mark each patch `P3P3DS:`.

## 3. An unsupported opcode or a bad block

1. No blind workaround (a `nop`, skipped instructions).
2. Disassemble the word and check it against `psp/ghidra-allegrex` (`allegrex.slaspec`) and `references/ppsspp/Core/MIPS/MIPSDis.cpp`.
3. Reproduce it in a small test in `experiments/` or `tests/`.
4. Find the cause: jump-table index, data inside `.text`, an unhandled VFPU prefix, a delay-slot or branch-likely pairing.
5. Fix the recompiler or the profile (game-specific hints in `profiles/p3p/config/p3p_functions.csv`). Never hand-edit generated `unit_*.cpp`.

## 4. References

- `recomp/PSPRecomp/src/program_analysis.cpp` (control flow, entry discovery), `recomp/PSPRecomp/tools/codegen_main.cpp` (lowering, VFPU).
- `recomp/N64Recomp/src/analysis/` (jump tables), `recomp/Yakumo/profiles/mhp3rd/` (a full PSP game recompiled), `recomp/PSP-recompilation-project/tools/codegen.py` (another MIPS-to-C lowering).

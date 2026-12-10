---
name: psp-emulator-debugging
description: Guide using PPSSPP as a runtime reference environment for reverse engineering PSP games and developing P3P3DS. Provides workflows for breakpoints, register comparison, function boundary verification, memory investigation, and GPU/GE debugging.
---

# PPSSPP as a runtime reference

Use when a guest function's behaviour is unknown, a function boundary needs confirming, P3P3DS and the original diverge, or a structure, memory layout or GE command needs observing. PPSSPP is supplementary evidence: it does not replace ELF and CFG analysis or code review, and its code is never copied. Do not use it to add speculative seeds, bypass errors or justify fake stubs.

## 1. Start from the P3P3DS frontier

Record PC, RA, SP, A0-A3, V0-V1, GP and the thread, the executed caller (not just RA-8), the pointed-to arguments, and how the caller uses the result (branch, error check, stored UID or pointer). Most of this comes from the native trace and the static code; use PPSSPP only where it adds missing evidence.

## 2. Observe in PPSSPP

1. Run the original ISO, open the CPU debugger (`Ctrl+D`), go to the frontier address and set an **execute** breakpoint (memory breakpoints only for read/write patterns of data).
2. At the hit, record the entry registers; Step Out and record the return PC (should equal RA), V0, V1, memory changed, and the guest code that uses the result.
3. Memory: note which offsets from a base pointer are read and written. Name nothing without evidence: "structure at 0x08E054F0 with fields at +0x00 and +0x04", not "EnemyManager".
4. GE debugger (only once CPU execution is right up to that point): display-list commands, framebuffer address and format, texture state (address, size, format, CLUT), VRAM writes.

## 3. Compare with P3P3DS

Must match: PC and RA at call and return boundaries, A0-A3, GP-relative state, V0/V1 and behaviour. May differ: SP, temporaries (t0-t9), heap addresses.

## 4. Rules for conclusions

- A function boundary needs runtime evidence **and** static evidence (prologue such as `addiu sp, sp, -N` + `sw ra, ...(sp)`, a correct return path, a consistent caller contract). PPSSPP reaching an address proves nothing alone.
- `[VERIFIED]` needs runtime observation plus one independent source (disassembly, CFG); one observation alone is `[INFERRED]`. Write what was seen ("returns a pointer in V0"), not an interpretation ("an allocator").
- Do not change `core/`, HLE modules, the code generator or generated units on a single PPSSPP observation.
- Never patch generated C++ to force execution onward.

Record a significant investigation in `docs/CURRENT_STATE.md` (or the issue): entry and return registers, the addresses involved, what is verified and what is inferred.

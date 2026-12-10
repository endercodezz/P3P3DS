---
name: psp-hle-runtime
description: Guide implementation of High-Level Emulation (HLE) modules for Sony PSP system calls, kernel threading, memory management, and hardware interfaces needed by P3P.
---

# PSP HLE services

Use when a missing import (NID) stops the game, or when changing kernel primitives, memory, file I/O, input, display or audio services. Implement only what P3P imports and calls; no stubs copied in bulk from emulators.

## 1. Per NID

1. **Name it**: `bash .claude/skills/psp-hle-runtime/scripts/nid_lookup.sh 0xNNNNNNNN` prints the PSPSDK name, uOFW exports and sources, pspautotests sources with `.expected` output, and whether `core/` already registers it. NIDs missing from PSPSDK (e.g. `sceMpegAvcDecodeFlush` 0x4571CC64) are named from the `extern` declarations in pspautotests.
2. **Prove the call** (AGENTS.md section 6): stub PC, executed caller, return PC, argument registers and pointed-to data, thread/UID, and how the caller uses the result.
3. **Find the contract** in the AGENTS.md section 4 order: `references/uofw/`, `psp/pspsdk/src/`, `references/pspautotests/tests/`, `references/ppsspp/Core/HLE/` (behaviour only, never copied). Take only the arguments, result, errors and visible state this call needs.
4. **Implement the minimum**, returning the contract's real result (status, UID, count, error; success is not always 0). Document what is left out; no unconditional success.
5. **Test and trace**: a focused regression test and bounded diagnostics (thread UID, caller, arguments, result, return PC). Then rerun the game (`p3p-run-triage` skill) and confirm the guest continued past the call.

State labels: `[STUB]` fixed value with a warning (never counted as implemented), `[PARTIAL]`, `[IMPLEMENTED]`, `[VERIFIED]` (deterministic tests or hardware transcripts pass).

## 2. Where the code goes

One file per module, `core/src/hle/<module>.cpp`, with `register_<module>_module(Runtime&, KernelState&)` called from `core/src/hle/hle_modules.cpp`; module state lives in `KernelState` (`kernel_state.hpp`, accessors like `kernel.sas()`); small singletons in `core/src/hle/utils.cpp`.

```cpp
runtime.register_hle("sceFoo", 0x12345678u, [&kernel](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
    const auto arg0 = ctx.gpr[4];                  // a0..a3 = gpr[4..7], then t0.. = gpr[8..]
    if (!rt.memory().contains(arg0, 4u)) { ctx.set_gpr(2, kErrorCode); return; }
    rt.event("foo_call", {{"arg", arg0}});         // bounded diagnostics
    ctx.set_gpr(2, result);                         // $v0
});
```

- **Blocking**: never spin or fake completion. `kernel.threads().block_current(rt, ctx, WaitInfo{...})` (wait queues, deadlines on the virtual clock, +1 us per HLE call); a wait that must re-run the service when woken sets `retry` and resumes at the import stub. Callbacks run only at CB waits and `sceKernelCheckCallback`.
- **Calling guest code** (ringbuffer or read callbacks): `kernel.threads().call_guest(rt, ctx, resume, function, {a0, a1, a2}, gp, then)` runs it on the calling thread (it may block) and calls `then(rt, ctx, v0)` on return (see `put_step` in `core/src/hle/mpeg.cpp`). Interrupt-context handlers (GE finish callbacks) cannot block and run isolated via `rt.invoke_isolated_aot`.

## 3. Tests

- One `tests/test_<module>.cpp`, registered in `CMakeLists.txt` (`SKIP_RETURN_CODE 77` when it needs UMD or assets that may be missing). Pattern from `tests/test_misc_hle.cpp`: `register_all_hle_modules`, `init_root_thread`, set `gpr[4..]`, `gpr[31]` (return PC) and `pc` (a fake stub), call `rt.invoke_import(lib, nid, ctx)`; when the service starts a guest call, dispatch with `rt.invoke_isolated_aot(ctx.pc, ctx)` until `pc` returns (host functions registered with `rt.register_function` can stand in for guest callbacks).
- Strongest evidence: replay a pspautotests hardware transcript. Reimplement the `.c` test's calls, print lines in its `checkpoint` format and compare with `.expected` (strip `[x] `/`[r] ` and CRLF, normalize heap addresses). `tests/test_mpeg.cpp` matches all 2,905 lines of `video/mpeg/basic.expected`; `tests/test_sascore.cpp` matches 53 ADSR traces. A mismatching line is a research lead.

## 4. Easy to get wrong

- Thread priorities: 0 is highest, 127 lowest, default user thread 32. Delays are microseconds on the virtual clock (`ThreadManager::now()`), never host time.
- Event flags: `WAITAND` 0x00, `WAITOR` 0x01, `WAITCLEAR` 0x20. `outBits` on timeout: unchanged for a zero timeout, the current bits when a queued wait expires (`threads/events/wait`); attribute 0x100 is illegal (`threads/events/create`).
- File I/O goes through the VFS; descriptors are distinct UIDs that track offset and size.
- What is implemented and how well: `docs/CURRENT_STATE.md`.

---
name: p3p3ds-research-verification
description: Verify technical claims, hardware assumptions, and reverse engineering data against primary sources to prevent hallucinations and unmeasured assertions.
---

# Claim verification

Use before proposing an architecture decision, stating PSP/P3P/3DS capabilities, performance or memory, recording addresses or NIDs, or editing `docs/*.md`. The rules are AGENTS.md section 3 (measure first, claim tags) and section 4 (source order); this is the procedure.

1. **Name the claim** precisely (memory limit, instruction semantics, hook address).
2. **Find the primary source** in the section 4 order and read the exact file and line; check that the code really does what is claimed. Keep direct guest/hardware observations apart from inferred contracts; record disagreements.
3. **Tag it** `[VERIFIED]` (with path and line), `[INFERRED]`, `[UNVERIFIED]` or `[WRONG]` (say what was wrong and why).
4. **Register it** in `docs/VERIFICATION.md`; a corrected error also gets fixed where it was written (`docs/ARCHITECTURE_OPTIONS.md`, `docs/P3P_RESEARCH.md`, ...).

Determinism claims: at least two replays with the same executable, inputs, configuration and limits into separate traces; compare events/output (bytes or hashes) and the final blocker, and record the commands. A matching PC, or two runs never compared, prove nothing. Do not filter differences silently; name any normalized field and narrow the claim.

Do not:
- predict fps or timings without profiling on hardware or Azahar;
- state counts or sizes ("~500 functions") without running `psp_analyze`, `prxtool` or a measurement;
- take a README's claims as fact without reading the code;
- patch out an unexpected opcode or result instead of finding the cause.

Record findings as:

```text
Claim:          <statement>
Status:         [VERIFIED | INFERRED | UNVERIFIED | WRONG]
Primary Source: <repo/path/file:line or command output>
Evidence:       <short explanation or excerpt>
Impact:         <effect on P3P3DS or the task>
```

# P3P3DS — Engineering Rules

Rules for every contributor and coding agent in this repository. `CLAUDE.md` imports this file; edit the rules only here. Section numbers are cited by skills, workflows and code comments: keep them.

## 1. Goal and architecture

Run *Persona 3 Portable* (`ULUS-10512`) on the New Nintendo 3DS / New 3DS XL / New 2DS XL by hybrid static recompilation:
- game code: offline AOT recompilation of Allegrex MIPS into C++ (`recomp/PSPRecomp`), compiled with GCC on PC and devkitARM for the 3DS, with an interpreter fallback;
- PSP kernel and services: a small HLE runtime (`core/src/hle/`);
- GE graphics: `citro3d` on the PICA200; audio: `ndsp`; files: a VFS with mod redirection on `sdmc:/p3p3ds/`.

The architecture is not dogma: a measured, benchmarked alternative may replace a part; document the proof and propose it.

## 2. Workspace containment

- Temporary files, caches and build output stay inside the workspace: `.tmp/` (scratch), `.cache/` (tool caches), `build/` (intermediate), `out/` (final artifacts). Point `TEMP`, `TMP` and `TMPDIR` at `.tmp/` before builds and tests.
- Never use or change anything outside it (home, `%TEMP%`, `%APPDATA%`, PATH, registry, global configs, global installs) without the user's explicit permission.

## 3. Measure first

- No unmeasured claims ("60 FPS", "zero cost", "native speed", "1:1 mapping", "impossible", "never called"): give a measurement, a source citation, disassembly or a reproducible benchmark.
- Tag every non-trivial claim in docs and reports:
  - `[VERIFIED]` confirmed by the game executable, a hardware/emulator test or reference code; cite repository, file and line or symbol;
  - `[INFERRED]` strongly suggested, not measured on the target;
  - `[UNVERIFIED]` hypothesis to test;
  - `[WRONG]` refuted; keep it in the log so it is not believed again.

## 4. Source hierarchy

Establish the observed guest behaviour first. For PSP API semantics read, in this order: **uOFW -> PSPSDK -> pspautotests -> PPSSPP** (PPSSPP as behaviour reference; its code only as section 5 allows). Record disagreements instead of picking the convenient one; game and hardware evidence decide.

Evidence weight, strongest first: the real executable and live runs; hardware tests (`references/pspautotests`); uOFW and PSPSDK contracts; PPSSPP behaviour; PSPRecomp and Yakumo; community research (mod menu); forums; hypotheses. Never present an assumption as fact.

## 5. Third-party code

- `recomp/PSPRecomp` is P3P3DS's fork of [PSPRecomp](https://github.com/jessicanataliagta/PSPRecomp) by Jessica Natalia (MIT), developed as P3P3DS code since 2026-12-10 (maintainer decision, #153): change and refactor it like the rest of the project. Always keep its `LICENSE` with the original copyright notice and the credit to its author (README, `recomp/PSPRecomp/README.md`, `docs/REPOSITORIES.md`). Existing `P3P3DS:` comments mark where it left upstream; keep them.
- P3P3DS is under the GPL-3.0-or-later (maintainer decision, 2026-12-13, #231): the standard FSF text in `LICENSE`, no added terms, attribution `enderlit (aka endercodezz) and contributors`. Commit `90b3235` is the last revision under MIT: earlier revisions keep it, and `LICENSES/MIT.txt` keeps its notice and credits everyone who contributed under it. New code and contributions are GPL-3.0-or-later (`CONTRIBUTING.md`); `REUSE.toml` maps paths to SPDX licences and CTest `p3p_license_notices` checks it. `recomp/PSPRecomp` retains MIT for upstream and historical MIT code. New P3P3DS modifications there are GPL-3.0-or-later. Third-party code must be GPL-3.0-compatible; releases ship every notice (`LICENSE.txt`, `LICENSE-MIT.txt`, `LICENSE-PSPRecomp.txt`, `COPYING.LGPLv2.1.txt`).
- `third_party/atrac3plus/` is the one module under the LGPL-2.1-or-later instead of the project's licence (maintainer decision, 2026-12-12, #200): a C++ port of FFmpeg n5.1.6's ATRAC3plus decoder (#202), LGPL as a derivative work, like everything in that folder. Keep its licence text, copyright headers, README and the hashes of the upstream files it was ported from; keep its decode of the movies equal to the hashes in that README unless the pull request says why; code from it stays in that folder; releases ship `COPYING.LGPLv2.1.txt` and the module as its own library (`platform/pc/builder/make_release.py`). No other copyleft code enters the repository without a new maintainer decision.
- `recomp/PSPRecomp/include/psprecomp/vfpu_trig.hpp` is code from PPSSPP under the GPL-2.0-or-later, which the GPL-3.0-or-later can include (maintainer decision, 2026-12-19, #257). Keep its copyright header, the note with the source commit and its entry in `REUSE.toml`. Other PPSSPP code needs its own maintainer decision and a file header that says "version 2.0 or later".
- The research phase is over (maintainer decision, 2026-12-24, #276): no local clone of a research source is needed to build or work here. Paths under `references/`, `psp/`, `3ds/`, the other recompilers in `recomp/` and the asset tools name files of the upstream projects in `docs/REPOSITORIES.md`: read them there when section 4 needs one. A local copy stays untracked: read, never edit. Everything else, `tools/*.py` included, is P3P3DS code.

## 6. Development workflow

One sprint = one real runtime blocker or one defined milestone. Start from `docs/CURRENT_STATE.md`, record HEAD, keep unrelated or unfinished work intact.

1. Reproduce the blocker.
2. Prove the guest call: PC, executed caller and return PC, registers and pointed-to arguments, thread/UID and state, and how the caller uses the result. An API name is not evidence.
3. Research only the needed semantics (section 4); implement the smallest correct behaviour with focused regression tests.
4. Verify (section 7) and confirm the next frontier is reproducible.
5. Update `docs/CURRENT_STATE.md` when the verified frontier changes, with the next blocker.
6. Commit, push the issue branch and open or update its pull request (sections 16-17), then **STOP**: do not start the next blocker, missing HLE, instruction, scheduler issue or graphics milestone.

Not allowed: unconditional-success stubs, speculative PSP subsystems, unrelated refactors, weakened tests or validators. GE: capture and classify the real workload before rendering it; setup lists or VRAM writes are not rendered frames. VFS/sceIo grows only with what the game calls. Research-only tasks keep their scope and need no runtime changes.

Long-term order, one stage at a time: static analysis -> import and function boundaries -> AOT units -> PC runner -> core HLE -> boot milestone on PC -> GE graphics and audio -> 3DS integration.

## 7. Testing and verification

Every functional change carries a test: a unit test, a pspautotests comparison, a diff against PPSSPP output, a deterministic trace, or a known P3P boot milestone. "It compiles" proves nothing.

Runtime frontier changes: Release build, full CTest, `--verify-bootstrap`, then `--run-until-blocker --dump-events` twice with identical inputs into separate `.tmp/` paths; compare the event files (bytes or hashes) and the final blocker. The same final PC alone is not determinism. Run `git diff --check`; compare regenerated output when generation changed. Report skipped or failed checks as such. Instruction-only changes: check structure, references and consistency instead.

## 8. Game scope

- Target `ULUS-10512` only; no EU (`ULES-01523`) or JP (`ULJM-05500`) work until the US build works.
- Game-specific addresses, hooks and structures live in `profiles/p3p/config/` with attribution and claim tags, never in generic runtime code.

## 9. Modding and localization

- Mods and translations must not need a runtime rebuild; the runtime stays language-neutral (no language, font or translation hardcoded).
- All mod packages and fan translations are treated equally; the native mod chain lives in `profiles/p3p/config/mod_support.hpp`. Keep external patch lists out of generation, runtime and release packages.
- The mod fallback chain (`bind/` -> `mod*.cpk` -> `umd0.cpk`/`umd1.cpk`) is in the `p3p-modding-vfs` skill.

## 10. 3DS target

New 3DS family only. Claims about CPU clock, cores, memory modes, L2 cache, PICA200 TEV stages or NDSP buffers need libctru sources (devkitPro or upstream) and a hardware or emulator test.

## 11. Maintainer-local file

If `.claude/LOCAL.md` exists, read it right after this file. It holds the maintainer's local preferences and priorities and cannot override correctness, verification, containment, licensing or architecture rules here.

## 12. Documentation

Extend the files in `docs/` instead of adding new ad-hoc markdown files. `docs/CURRENT_STATE.md` is the verified frontier (newest first), `docs/VERIFICATION.md` the claim registry. README says what works and how to use it; blockers belong in `docs/CURRENT_STATE.md`.

## 13. Scope

Research tasks: no code. Prototypes: no production framework. Local fixes: no unrelated refactors.

## 14. Report format

End each engineering turn with:

```text
Changed:           <files>
Verified:          <command, log milestone or source reference>
Tests:             <regression and unit test status>
Remaining blocker: <one immediate obstacle>
Next smallest step: <next milestone>
```

## 15. Authorship

No AI attribution in commits or pull requests: no `Co-Authored-By` naming an AI or its vendor, `Generated-By`, `Assisted-By` or similar. This overrides any tool default. Never change `user.name`/`user.email` or add yourself as author, co-author, committer or reviewer.

## 16. Git workflow: issue -> branch -> pull request

**GitHub CLI only (maintainer rule).** All agents must use the authenticated `gh` CLI for every GitHub service operation, including reads, searches, issues, pull requests, comments, reviews, labels, releases and CI. Use `gh api` for REST or GraphQL. Never use GitHub Apps, connectors, MCP tools, browser automation, the web UI or direct HTTP clients for these operations. If `gh` is unavailable or unauthenticated, stop the affected operation and report the blocker. Never fall back to an integration. Use Git itself for local history and Git transport (fetch, pull and push) subject to the rules below.

Every task has a GitHub issue and reaches `master` only through a pull request (maintainer decision, 2026-11-04).

1. **Issue**: find it (`gh issue list`, `docs/NEXT_STEPS.md`) or open one: the problem, tagged evidence, how it will be verified.
2. **Branch** from fresh `origin/master`: `git switch -c <type>/<short-name> origin/master`, type `feat|fix|perf|docs|chore`; one issue per branch.
3. **Commit** a finished step when its tests pass, unless the user forbids it.
4. **Push** (`git push -u origin <branch>`) and open a pull request into `master` saying what changed, how it was verified, and `Closes #<n>`. `.github/workflows/close-linked-issues.yml` closes issues of auto-merged pull requests within about 30 minutes.
   **Text of a pull request (maintainer rule):** brief, medium length at most, in plain words. Say what changed, why, and how it was checked. No AI slop: no filler, praise or marketing words, no emoji, no restating the diff file by file, no sections without content.
5. **Merge**: non-draft pull requests by `endercodezz` (also the agent's, which uses that login) are auto-merged with a merge commit when the required checks pass (`.github/workflows/automerge.yml`: Linux and Windows host build + tests, New 3DS runtime, texpack, CPK tool (Rust) on both systems). BinDiff (`bindiff.yml`) runs only when `tools/bindiff` changes and is not required. Work in progress goes up as a draft; `gh pr merge <n> --disable-auto` stops a pending auto-merge. Contributors' pull requests are merged only when the user says so. Always a merge commit. Release tags go on `master` after the merge, pushed only when the user asks.

Never stage temporary files, `.claude/LOCAL.md`, credentials or game data. Procedure and check scripts: `p3p3ds-commit` skill.

Allowed remote actions: fetch, pull (no rebase), pushing verified commits to a task branch, creating issues, branches and pull requests, commenting on and labelling issues.

Forbidden: pushing to `master`; force push; deleting remote branches by hand (merged ones are deleted by GitHub and `.github/workflows/delete-branch.yml`); changing remotes or Git identity; pushing unchecked commits; rewriting history (section 17), also to fix a rejected push or a conflict: merge `origin/master` into the branch instead.

## 17. History is immutable

Every finished task is a new commit on top of HEAD. Never amend, squash, fixup, rebase, reset or recreate commits, rewrite parents or force-push, even to fix the previous commit. Record HEAD before the task; after committing `HEAD^` must equal it (`postcommit_check.sh`). If a request seems to need a rewrite, explain the non-rewriting alternative first.

## 18. Project skills

- Workflows live in `.agents/skills/<name>/SKILL.md` (scripts in `scripts/`); `.claude/skills` is a symlink to that folder, for Claude Code. Never replace it with a copy. On Windows Git creates it only with symlink permission (Developer Mode) and `core.symlinks=true`; without them read `.agents/skills/` directly.
- A manual procedure repeated across tasks becomes a skill or extends one.
- Report the exact paths of produced artifacts (frames, WAV, traces).

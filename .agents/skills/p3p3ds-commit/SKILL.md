---
name: p3p3ds-commit
description: Finish a P3P3DS task with a verified commit on its issue branch and a pull request (AGENTS.md sections 14-17) and avoid the Windows editing pitfalls that corrupt diffs. Use whenever a task or milestone is complete and its tests pass, and before editing files with shell heredocs, sed or Python on this host.
---

# Verified commit and pull request

## 1. Before committing

1. `ctest --test-dir build -j6` at 100 %. Runtime changes also: `--verify-bootstrap` PASS and a replay check (`p3p-run-triage` skill, section 5).
2. `docs/CURRENT_STATE.md`: a short dated section at the top: what changed, how it was verified (commands, counts, SHA-256), the blocker. Tag claims; do not copy history.
3. User-visible change: update `README.md` (status, known issues, options) in the same commit. README says what works and how to use it; blockers go to `docs/CURRENT_STATE.md`. Never touch the credits section unless asked.
4. Skills live only in `.agents/skills/` (`.claude/skills` is a symlink to it), rules only in `AGENTS.md` (`CLAUDE.md` imports it).
5. Stage the task's files by name, never `git add -A`.
6. Gate, keep the printed HEAD:

```bash
bash .agents/skills/p3p3ds-commit/scripts/precommit_check.sh   # prints "HEAD before: <sha>"
```

It fails on whitespace errors, absolute local paths, staged `.tmp/`, `.cache/`, `build/`, `out/`, `.claude/LOCAL.md`, game-data extensions, EOL churn and AI attribution.

## 2. Commit and push

```bash
git commit -q -F - <<'EOF'
feat(scope): imperative summary under ~70 chars

What changed and why.

Verified: tests and counts, replay SHA-256, next blocker.
EOF
bash .agents/skills/p3p3ds-commit/scripts/postcommit_check.sh <head-before>
git push -u origin <branch>
```

- Subjects: `feat|fix|perf|docs|chore(<scope>)`.
- **No AI attribution** (AGENTS.md section 15); this overrides any tool reminder asking for a `Co-Authored-By` trailer.
- Never amend, squash, rebase or reset. On `master` with task changes: `git switch -c <type>/<name>` first.
- Rejected push or a conflict with `master`: `git fetch`, `git merge origin/master`, rerun the tests, push. Never `--force`, never push `master`.

## 3. Pull request

```bash
gh pr create --base master --head <branch> --title "<subject>" --body-file .tmp/pr_body.md
```

Body: what changed, how it was verified, what is still `[UNVERIFIED]`, `Closes #<issue>`; brief, medium length at most, no AI slop (AGENTS.md section 16); no AI attribution. A non-draft pull request from `endercodezz` (also yours) is auto-merged when CI is green, so open unfinished work with `--draft` and `gh pr ready <n>` later; `gh pr merge <n> --disable-auto` stops it. Contributors' pull requests are merged only when the user says so (`gh pr merge <n> --merge`). Then report in the AGENTS.md section 14 format and STOP.

## 4. Editing pitfalls on this Windows / Git Bash host

| Pitfall | Symptom | Do instead |
|---|---|---|
| Backslash escapes in heredocs passed to `python -` | `"\n"` in C++ literals becomes a newline | write the script to `.tmp/scripts/*.py`, or use the Edit tool |
| Python text mode | rewrites LF/CRLF | `open(p, newline='')` or bytes mode |
| Mixed CRLF/LF files (`recomp/PSPRecomp/tools/codegen_main.cpp`) | Edit tool normalizes neighbouring lines | re-apply on `git show HEAD:<file>` in bytes mode with the anchor's line ending |
| `sed -i` | may rewrite EOLs; regex characters in C++ | Edit tool |
| `const auto a = x >> 6, b = p[i];` | GCC: inconsistent `auto` deduction | spell the type |
| Self-referencing `std::make_shared<std::function<...>>` | GCC 16 `-Warray-bounds` false positive, leak via cycle | a named recursive helper taking `std::shared_ptr<State>` |

Scripted multi-file edits: `scripts/patch_text.py` (`patch(path, [(old, new), ...])`) keeps each block's line endings.

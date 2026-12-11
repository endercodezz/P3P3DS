#!/usr/bin/env python3
"""Linux console Builder update notice (#171), through the real executable.

Runs `P3P3DS-Builder --check-update` with P3P3DS_UPDATE_URL pointing at
file:// fixtures (no network): a newer release, the same release, a body that
is not a release, a missing file and a plain http URL (curl is limited to
https and file). Then checks that P3P3DS_NO_UPDATE_CHECK and
--no-update-check keep a normal run quiet.

Skipped (exit 77) on Windows, where the window does the check, and on hosts
without curl.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

failures = 0


def check(cond, what):
    global failures
    if not cond:
        failures += 1
        print(f"FAIL: {what}")


def run(builder, args, url, extra_env=None):
    env = {k: v for k, v in os.environ.items() if k not in ("P3P3DS_NO_UPDATE_CHECK", "P3P3DS_UPDATE_URL")}
    env["P3P3DS_UPDATE_URL"] = url
    env.update(extra_env or {})
    return subprocess.run([builder, *args], env=env, capture_output=True, text=True, timeout=30)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--builder", required=True)
    ap.add_argument("--version", required=True)
    ap.add_argument("--scratch", required=True)
    a = ap.parse_args()
    if os.name == "nt":
        print("SKIP: the Windows Builder checks for updates in its window")
        return 77
    if shutil.which("curl") is None:
        print("SKIP: no curl on PATH")
        return 77

    scratch = Path(a.scratch)
    shutil.rmtree(scratch, ignore_errors=True)
    scratch.mkdir(parents=True)
    fixtures = {
        "newer.json": '{"url": "x", "tag_name": "v99.0.0", "assets": [{"tag_name": "v0.0.1"}]}',
        "same.json": '{"tag_name": "v%s"}' % a.version,
        "broken.json": "<html>Service unavailable</html>",
    }
    for name, body in fixtures.items():
        (scratch / name).write_text(body)

    def url(name):
        return (scratch / name).resolve().as_uri()

    prefix = f"P3P3DS Builder {a.version}; latest release: "
    page = "https://github.com/endercodezz/P3P3DS/releases/tag/v99.0.0"
    cases = [
        ("newer", url("newer.json"), prefix + "v99.0.0; update available: " + page),
        ("same", url("same.json"), prefix + f"v{a.version}; no update"),
        ("broken", url("broken.json"), prefix + "unknown (no answer); no update"),
        ("missing file", url("missing.json"), prefix + "unknown (no answer); no update"),
        ("http refused", "http://127.0.0.1:9/latest", prefix + "unknown (no answer); no update"),
    ]
    for what, u, expected in cases:
        r = run(a.builder, ["--check-update"], u)
        check(r.returncode == 0, f"{what}: exit {r.returncode}")
        check(r.stdout.strip() == expected, f"{what}: got {r.stdout.strip()!r}, want {expected!r}")

    # Opt-out: a run that ends at once (no save folder) says nothing about updates.
    quiet = ["--import-save", str(scratch / "no-save"), "--sd", str(scratch / "sd")]
    for what, args, env in [
        ("P3P3DS_NO_UPDATE_CHECK=1", quiet, {"P3P3DS_NO_UPDATE_CHECK": "1"}),
        ("--no-update-check", ["--no-update-check", *quiet], None),
    ]:
        r = run(a.builder, args, url("newer.json"), env)
        check("Update:" not in r.stdout + r.stderr, f"{what}: notice printed: {r.stderr!r}")

    # --help names the options.
    r = run(a.builder, ["--help"], url("newer.json"))
    check("--check-update" in r.stdout + r.stderr and "--no-update-check" in r.stdout + r.stderr, "--help")

    if failures == 0:
        print("test_builder_update_notice: all checks passed")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())

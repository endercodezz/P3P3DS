#!/usr/bin/env python3
"""Build and test the BinDiff tool with cargo: Clippy, unit tests, release build, CLI tests.

The Rust version is pinned in rust-toolchain.toml (rustup installs it on first use);
the executable goes to build/bindiff/release/, temporary files to .tmp/bindiff.
"""
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools/bindiff"


def main():
    env = os.environ.copy()
    scratch = ROOT / ".tmp/bindiff"
    scratch.mkdir(parents=True, exist_ok=True)
    for key in ("TEMP", "TMP", "TMPDIR"):
        env[key] = str(scratch)

    def run(*command):
        print("+", *command, flush=True)
        subprocess.run(command, cwd=TOOL, env=env, check=True)

    run("cargo", "clippy", "--locked", "--all-targets", "--", "-D", "warnings")
    run("cargo", "test", "--locked")
    run("cargo", "build", "--release", "--locked")
    exe = ROOT / "build/bindiff/release" / ("p3p-bindiff.exe" if os.name == "nt" else "p3p-bindiff")
    run(sys.executable, str(TOOL / "test_cli.py"), "--exe", str(exe))


if __name__ == "__main__":
    main()

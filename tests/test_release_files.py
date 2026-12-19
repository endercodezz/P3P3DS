"""release_files.py on a fake set of packages, laid out as release.yml downloads them."""
import hashlib
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "platform/pc/launcher/release_files.py"
rc = (ROOT / "platform/pc/builder/builder.rc").read_text(encoding="utf-8")
VERSION = re.search(r'VALUE "FileVersion", "([^"]+)"', rc)[1]
APP = "P3P3DS.Launcher"
DOWNLOADS = {"win-x64": ["-Setup.exe", "-Portable.zip"], "linux-x64": [".AppImage"], "osx-arm64": ["-Setup.pkg", "-Portable.zip"]}


def packages(root):
    for rid, kinds in DOWNLOADS.items():
        folder = root / rid / VERSION
        folder.mkdir(parents=True)
        for name in [f"{APP}-{rid}{k}" for k in kinds] + [f"RELEASES-{rid}", f"assets.{rid}.json"]:
            (folder / name).write_text(name)
        assets = [{"Version": "0.0.1", "Type": "Full", "FileName": "older-full.nupkg", "Size": 1, "SHA256": "0"}]
        for kind in ("full", "delta"):
            package = folder / f"{APP}-{VERSION}-{rid}-{kind}.nupkg"
            package.write_text(package.name)
            assets.append({"Version": VERSION, "Type": kind.title(), "FileName": package.name,
                           "Size": package.stat().st_size, "SHA256": hashlib.sha256(package.read_bytes()).hexdigest().upper()})
        (folder / f"releases.{rid}.json").write_text(json.dumps({"Assets": assets}))


def run(*args):
    return subprocess.run([sys.executable, "-B", SCRIPT, *map(str, args)], capture_output=True, text=True)


def expect(condition, message):
    if not condition:
        sys.exit("FAIL: " + message)


with tempfile.TemporaryDirectory() as temp:
    temp = Path(temp)
    dist, out, text = temp / "dist", temp / "out", temp / "notes.md"
    packages(dist)
    result = run("--version", VERSION, "--packages", dist, "--output", out, "--notes", text)
    expect(result.returncode == 0, result.stderr)
    names = {p.name for p in out.iterdir()}
    expect(all(p.is_file() for p in out.iterdir()), "release folder is not flat")
    expect(len(names) == 5 + 3 * 3, f"files: {sorted(names)}")
    expect(not any(n.startswith(("RELEASES", "assets.", "older")) or "Builder" in n for n in names), f"extra files: {sorted(names)}")
    body = text.read_text(encoding="utf-8")
    links = re.findall(r"/releases/download/v([^/]+)/([^)]+)\)", body)
    expect(len(links) == 5 and all(v == VERSION and n in names for v, n in links), f"download links: {links}")

    def broken(change, what):
        copy = temp / "broken"
        shutil.rmtree(copy, ignore_errors=True)
        shutil.copytree(dist, copy)
        change(copy)
        expect(run("--version", VERSION, "--packages", copy).returncode != 0, f"accepted {what}")

    broken(lambda d: shutil.rmtree(d / "osx-arm64"), "a missing system")
    broken(lambda d: (d / "win-x64" / VERSION / f"{APP}-win-x64-Setup.exe").unlink(), "a missing installer")
    package = Path("linux-x64", VERSION, f"{APP}-{VERSION}-linux-x64-full.nupkg")
    broken(lambda d: (d / package).unlink(), "a missing update package")
    broken(lambda d: (d / package).write_text("x" * (dist / package).stat().st_size), "a damaged update package")
    expect(run("--version", "9.9.9").returncode != 0, "accepted a version without notes")
print("OK")

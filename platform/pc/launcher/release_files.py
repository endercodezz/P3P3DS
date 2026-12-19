"""Files and text of a GitHub release, from the launcher packages of the three systems.

release.yml hands over the downloaded package artifacts (<rid>/<version>/<file>). The script
checks that every download and every file named by an update feed is there with its size and
hash, and copies them into one flat folder, as a release holds them. Velopack also writes
RELEASES-<rid> (old Squirrel clients) and assets.<rid>.json (its own upload command); the
launcher reads neither, so they stay out.

The text is the version's section of docs/RELEASE_NOTES.md under a table of downloads; the
launcher shows it as "What's new". Without --packages only the text is checked.
"""
import argparse
import hashlib
import json
import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
APP = "P3P3DS.Launcher"
URL = "https://github.com/endercodezz/P3P3DS/releases/download"
DOWNLOADS = {
    "win-x64": ("Windows 10/11", [("Setup.exe", "Installer"), ("Portable.zip", "Portable")]),
    "linux-x64": ("Linux x86-64", [(".AppImage", "AppImage")]),
    "osx-arm64": ("macOS 13+, Apple silicon", [("Setup.pkg", "Installer"), ("Portable.zip", "Portable")]),
}


def asset(rid, kind):
    return f"{APP}-{rid}{kind}" if kind.startswith(".") else f"{APP}-{rid}-{kind}"


def section(text, version):
    """The body under '## <version>', up to the next version."""
    found = re.search(rf"^## {re.escape(version)}[ \t]*\n(.*?)(?=^## |\Z)", text.replace("\r\n", "\n"), re.M | re.S)
    if not found or not found[1].strip():
        sys.exit(f"docs/RELEASE_NOTES.md has no text for {version}")
    return found[1].strip()


def notes(version, text):
    lines = ["| System | Download |", "|---|---|"]
    for rid, (system, files) in DOWNLOADS.items():
        links = " or ".join(f"[{label}]({URL}/v{version}/{asset(rid, kind)})" for kind, label in files)
        lines.append(f"| {system} | {links} |")
    lines += ["", "The `.nupkg` and `.json` files below are for the launcher's own updates.", "", section(text, version), ""]
    return "\n".join(lines)


def collect(packages, version):
    """Every file the release needs; stops on a missing, damaged or foreign one."""
    files = []
    for rid, (_, downloads) in DOWNLOADS.items():
        folder = packages / rid / version
        feed = folder / f"releases.{rid}.json"
        wanted = [folder / asset(rid, kind) for kind, _ in downloads] + [feed]
        if feed.is_file():
            current = [a for a in json.loads(feed.read_text(encoding="utf-8-sig"))["Assets"] if a["Version"] == version]
            if not any(a["Type"] == "Full" for a in current):
                sys.exit(f"{feed}: no full package of {version}")
            for a in current:
                path = folder / a["FileName"]
                wanted.append(path)
                if path.is_file() and (path.stat().st_size != a["Size"] or
                                       hashlib.sha256(path.read_bytes()).hexdigest().upper() != a["SHA256"].upper()):
                    sys.exit(f"{path}: not the file its update feed describes")
        for path in wanted:
            if not path.is_file() or not path.stat().st_size:
                sys.exit(f"Missing from the release: {path}")
        files += wanted
    if len({f.name for f in files}) != len(files):
        sys.exit("Two release files share a name")
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--version", required=True)
    parser.add_argument("--packages", type=Path, help="folder with <rid>/<version>/<file>")
    parser.add_argument("--output", type=Path, help="empty folder for the release files")
    parser.add_argument("--notes", type=Path, help="file for the release text")
    args = parser.parse_args()
    body = notes(args.version, (ROOT / "docs/RELEASE_NOTES.md").read_text(encoding="utf-8"))
    if args.notes:
        args.notes.write_text(body, encoding="utf-8", newline="\n")
    if args.packages:
        files = collect(args.packages, args.version)
        if args.output:
            args.output.mkdir(parents=True, exist_ok=True)
            if any(args.output.iterdir()):
                sys.exit(f"{args.output} is not empty")
            for f in files:
                shutil.copy2(f, args.output)
        for f in files:
            print(f"{f.stat().st_size:>10} {f.name}")


if __name__ == "__main__":
    main()

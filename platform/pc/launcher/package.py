"""Bundle a fresh make_release.py directory with the launcher into one Velopack package.

The launcher is the product people download: Setup/Portable for the user, plus the update feed
(releases.<rid>.json and the .nupkg) that installed launchers read from the GitHub release. The
console Builder, sdk/ and tools/ ride inside the package, so one update replaces them all.
The channel is the runtime identifier, which keeps the three platforms' files apart in one release.
The launcher is published with Native AOT (#228); on Windows its linker needs vswhere.exe on PATH.
--previous adds a delta package against the last release, so installed launchers download only
the changes; the output then holds only this version's files and the merged release index.
"""
import argparse
from notices import write_notices
import os
import platform
import sysconfig
import shutil
import subprocess
import sys
from pathlib import Path
from xml.etree import ElementTree

PROJECT = Path(__file__).resolve().parent
ROOT = PROJECT.parents[2]
sys.path.insert(0, str(ROOT / "platform/pc/builder"))
from make_release import NOTICES  # noqa: E402  the licence files the Builder folder holds


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("builder", type=Path)
    parser.add_argument("--offline", action="store_true", help="use the vpk already in .cache/launcher-tools")
    parser.add_argument("--version", help="package version (default: the Builder's sdk/VERSION)")
    parser.add_argument("--output", type=Path, help="folder for the release files")
    parser.add_argument("--previous", help="'github' or a folder with the last release, for a delta package")
    args = parser.parse_args()
    package = args.builder.resolve()
    # Refuse a stale SDK even when wrapping a manually supplied Builder.
    if (package / "sdk/patches.txt").exists():
        sys.exit("Old SDK with a patch list. Rebuild the Builder package first.")
    version = args.version or (package / "sdk/VERSION").read_text(encoding="utf-8").split()[0]
    channel = {"win32": "win", "linux": "linux", "darwin": "osx"}[sys.platform]
    arch = "x64" if sysconfig.get_platform() == "win-amd64" else {"x86_64": "x64", "arm64": "arm64"}[platform.machine()]
    rid = f"{channel}-{arch}"
    ext = ".exe" if channel == "win" else ""
    icon = PROJECT / {"win": "icon.ico", "linux": "icon.png", "osx": "icon.icns"}[channel]
    app = "P3P3DS.Launcher"
    project = ElementTree.parse(PROJECT / f"{app}.csproj")
    tool_version = project.find(".//PackageReference[@Include='Velopack']").attrib["Version"]
    tools = ROOT / ".cache/launcher-tools"
    stage = ROOT / "build/launcher/stage" / rid / version
    output = args.output or ROOT / "out/launcher/packages" / rid / version
    vpk = tools / ("vpk" + ext)
    env = dict(os.environ)
    installer = Path(os.environ.get("ProgramFiles(x86)", "C:/Program Files (x86)")) / "Microsoft Visual Studio/Installer"
    if channel == "win" and not shutil.which("vswhere") and installer.exists():
        env["PATH"] += os.pathsep + str(installer)
    if stage.exists():
        shutil.rmtree(stage)
    stage.mkdir(parents=True)
    for name in ["P3P3DS-Builder" + ext, *NOTICES, "README.txt"]:
        shutil.copy2(package / name, stage)
    for name in ["sdk", "tools"]:
        shutil.copytree(package / name, stage / name)
    if not args.offline:
        subprocess.run(["dotnet", "tool", "install", "vpk", "--version", tool_version,
                        "--tool-path", tools, "--configfile", PROJECT / "NuGet.Config"], check=True)
    subprocess.run(["dotnet", "publish", PROJECT, "-c", "Release", "-r", rid,
                    "--self-contained", "true", "-p:DebugType=None", "-p:DebugSymbols=false",
                    f"-p:Version={version}", "--artifacts-path", ROOT / "build/launcher", "-o", stage],
                   check=True, env=env)  # restore stays on: AOT adds the ILCompiler packages
    write_notices(ROOT / "build/launcher/obj/P3P3DS.Launcher/project.assets.json", rid, stage)
    # Some native packages ship their .pdb files as publish assets: 105 MB that nobody runs.
    for pdb in stage.rglob("*.pdb"):
        pdb.unlink()
    # Clear only our own default folder; a chosen --output must be empty.
    if not args.output and output.exists():
        shutil.rmtree(output)
    output.mkdir(parents=True, exist_ok=True)
    if any(output.iterdir()):
        sys.exit(f"{output} is not empty")
    if args.previous == "github":
        url = project.find(".//RepositoryUrl").text
        token = ["--token", env["GITHUB_TOKEN"]] if env.get("GITHUB_TOKEN") else []
        # The first launcher release has no predecessor: then the package is full only.
        if subprocess.run([vpk, "download", "github", "--repoUrl", url, "--channel", rid,
                           "--outputDir", output, *token]).returncode:
            print("No previous launcher release: full package only")
    elif args.previous:
        for item in Path(args.previous).iterdir():
            if item.suffix == ".nupkg" and item.name.endswith("-full.nupkg") or item.name.startswith(("releases.", "RELEASES")):
                shutil.copy2(item, output)
    subprocess.run([vpk, "pack", "--packId", app, "--packVersion", version,
                    "--runtime", rid, "--channel", rid, "--mainExe", app + ext, "--icon", icon,
                    "--packDir", stage, "--outputDir", output], check=True)
    # Upload only this version: the older full package already sits in its own release.
    for item in output.iterdir():
        if item.suffix == ".nupkg" and f"-{version}-" not in item.name:
            item.unlink()


if __name__ == "__main__":
    main()

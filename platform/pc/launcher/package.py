"""Bundle a fresh make_release.py directory with the launcher into one Velopack package.

The launcher is the product people download: Setup/Portable for the user, plus the update feed
(releases.<rid>.json and the .nupkg) that installed launchers read from the GitHub release. The
console Builder, sdk/ and tools/ ride inside the package, so one update replaces them all.
The channel is the runtime identifier, which keeps the three platforms' files apart in one release.
"""
import argparse
import platform
import sysconfig
import shutil
import subprocess
import sys
from pathlib import Path
from xml.etree import ElementTree

PROJECT = Path(__file__).resolve().parent
ROOT = PROJECT.parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("builder", type=Path)
    parser.add_argument("--offline", action="store_true", help="use restored packages and local vpk")
    parser.add_argument("--version", help="package version (default: the Builder's sdk/VERSION)")
    parser.add_argument("--output", type=Path, help="folder for the release files")
    args = parser.parse_args()
    package = args.builder.resolve()
    version = args.version or (package / "sdk/VERSION").read_text(encoding="utf-8").split()[0]
    channel = {"win32": "win", "linux": "linux", "darwin": "osx"}[sys.platform]
    arch = "x64" if sysconfig.get_platform() == "win-amd64" else {"x86_64": "x64", "arm64": "arm64"}[platform.machine()]
    rid = f"{channel}-{arch}"
    ext = ".exe" if channel == "win" else ""
    app = "P3P3DS.Launcher"
    project = ElementTree.parse(PROJECT / f"{app}.csproj")
    tool_version = project.find(".//PackageReference[@Include='Velopack']").attrib["Version"]
    tools = ROOT / ".cache/launcher-tools"
    stage = ROOT / "build/launcher/stage" / rid / version
    output = args.output or ROOT / "out/launcher/packages" / rid / version
    if stage.exists():
        shutil.rmtree(stage)
    stage.mkdir(parents=True)
    for name in ["P3P3DS-Builder" + ext, "LICENSE.txt", "COPYING.LGPLv2.1.txt", "README.txt"]:
        shutil.copy2(package / name, stage)
    for name in ["sdk", "tools"]:
        shutil.copytree(package / name, stage / name)
    if not args.offline:
        subprocess.run(["dotnet", "tool", "install", "vpk", "--version", tool_version,
                        "--tool-path", tools, "--configfile", PROJECT / "NuGet.Config"], check=True)
    subprocess.run(["dotnet", "publish", PROJECT, "-c", "Release", "-r", rid,
                    "--self-contained", "true", "-p:DebugType=None", "-p:DebugSymbols=false",
                    f"-p:Version={version}", "--artifacts-path", ROOT / "build/launcher", "-o", stage,
                    *(["--no-restore"] if args.offline else [])], check=True)
    subprocess.run([tools / ("vpk" + ext), "pack", "--packId", app, "--packVersion", version,
                    "--runtime", rid, "--channel", rid, "--mainExe", app + ext,
                    "--packDir", stage, "--outputDir", output], check=True)


if __name__ == "__main__":
    main()

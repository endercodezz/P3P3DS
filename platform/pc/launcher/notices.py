"""Collect notices from the resolved Launcher packages, including Native AOT."""
import json
from pathlib import Path

SOURCES = Path(__file__).resolve().parents[3] / "LICENSES/launcher"
# These packages declare MIT in the nuspec but omit its text. Sources are
# pinned to their repository commits. Inter has a separate font licence.
UPSTREAM = {
    "Avalonia/12.2.1": "avalonia",
    "MicroCom.Runtime/0.11.7": "microcom.runtime",
    "Tmds.DBus.Protocol/0.94.1": "tmds.dbus.protocol",
    "Velopack/1.2.161": "velopack",
}


def write_notices(assets, rid, stage):
    graph = json.loads(assets.read_text(encoding="utf-8-sig"))
    roots = [Path(p) for p in graph["packageFolders"]]
    parts = []

    def include(title, path):
        text = path.read_text(encoding="utf-8-sig").strip()
        if not text:
            raise ValueError(f"Empty notice: {path}")
        parts.append(f"{title}\n{text}\n")

    def native(key, relative):
        folder = next(root / relative for root in roots if (root / relative).is_dir())
        files = {p.name.lower(): p for p in folder.iterdir()}
        include(key, files["license.txt"])
        include(key, files["third-party-notices.txt"])

    libraries = graph["libraries"]
    for key, name in UPSTREAM.items():
        if key not in libraries:
            raise ValueError(f"Review Launcher licences after changing {key}")
        include(key, SOURCES / (name + ".txt"))
    include("Inter font", SOURCES / "inter.txt")
    for key, entry in libraries.items():
        name, version = key.split("/")
        if name == "Microsoft.DotNet.ILCompiler":
            runtime = f"microsoft.netcore.app.runtime.nativeaot.{rid}/{version}"
            native(runtime, runtime)
        elif name == "Avalonia.Angle.Windows.Natives":
            include(key, next(root / entry["path"] / "LICENSE" for root in roots
                              if (root / entry["path"] / "LICENSE").is_file()))
        elif name.startswith(("SkiaSharp.NativeAssets.", "HarfBuzzSharp.NativeAssets.")):
            native(key, entry["path"])
        elif key in UPSTREAM or name.startswith(("Avalonia.", "runtime.")) or name in (
                "Microsoft.NET.ILLink.Tasks", "HarfBuzzSharp", "SkiaSharp"):
            continue
        else:
            raise ValueError(f"Review unrecognised Launcher dependency {key}")
    (stage / "THIRD-PARTY-NOTICES.txt").write_text("\n".join(parts), encoding="utf-8")

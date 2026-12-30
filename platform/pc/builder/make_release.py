#!/usr/bin/env python3
"""Assemble the P3P3DS Builder release package for the host platform.

Windows: out/P3P3DS-Builder-<version>/ + .zip. Linux: out/P3P3DS-Builder-<version>-linux/
+ .tar.gz (keeps the executable bits). macOS: out/P3P3DS-Builder-<version>-macos/ + .tar.gz.

Prerequisites (maintainer machine): the host build in build/ (P3P3DS-Builder,
psp_recomp), the New 3DS build in build/3ds/ (runtime objects) and the mod
tools: tools/texpack (`cargo build --release --locked`, build/texpack/release)
and tools/cpk (the same, build/cpk/release). Nothing derived
from the game goes into the package: sdk/ holds only the prebuilt P3P3DS
runtime for the 3DS, the code generator and its headers. The tools/ folder
holds the two mod tools (#125).

Usage: python platform/pc/builder/make_release.py [--version 0.1.0]
           [--texpack <p3p-texpack>] [--cpk <p3p-cpk>]
"""
import argparse
import shutil
import subprocess
import sys
import tarfile
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BUILD = ROOT / "build"
BUILD3DS = BUILD / "3ds"
WINDOWS = sys.platform == "win32"
MACOS = sys.platform == "darwin"
EXE = ".exe" if WINDOWS else ""

RUNTIME_OBJECTS = {
    "main.o": BUILD3DS / "CMakeFiles/p3p3ds_objects.dir/main.o",
    "gpu_renderer.o": BUILD3DS / "CMakeFiles/p3p3ds_objects.dir/gpu_renderer.o",
    "ge_shbin.o": BUILD3DS / "CMakeFiles/p3p_ge_shader_bin.dir/.dkp-generated/p3p_ge_shader_bin/ge_shbin.o",
    "libp3p3ds_core.a": BUILD3DS / "libp3p3ds_core.a",
    "libpsprecomp_runtime.a": BUILD3DS / "libpsprecomp_runtime.a",
    "libp3p_atrac3plus.a": BUILD3DS / "libp3p_atrac3plus.a",  # LGPL-2.1-or-later, COPYING.LGPLv2.1.txt
}

# Licence notices shipped beside the Builder (README.txt names each); the launcher package
# (platform/pc/launcher/package.py) carries the same files. CTest p3p_license_notices checks them.
NOTICES = {
    "LICENSE.txt": "LICENSE",  # GPL-3.0-or-later
    "LICENSE-MIT.txt": "LICENSES/MIT.txt",  # P3P3DS up to 90b3235 and its contributors
    "LICENSE-PSPRecomp.txt": "recomp/PSPRecomp/LICENSE",  # sdk/bin/psp_recomp, sdk/include/psprecomp
    "COPYING.LGPLv2.1.txt": "third_party/atrac3plus/COPYING.LGPLv2.1",  # libp3p_atrac3plus.a
}

README_WINDOWS = """P3P3DS Builder {version}
==========================

Builds P3P3DS (Persona 3 Portable for New Nintendo 3DS) from YOUR OWN copy of
the game. Nothing is downloaded and no game data is included here.

You need
  * Windows 10 or 11 (64-bit)
  * your Persona 3 Portable ISO, North American release ULUS-10512
  * devkitPro with the "3DS Development" component
    (https://devkitpro.org/wiki/Getting_Started - Windows installer)

How to use
  1. Run P3P3DS-Builder.exe.
  2. Choose your ISO and the devkitPro folder (found automatically when possible).
  3. Press Build. It takes about 5 to 15 minutes, depending on your CPU.
     An interrupted build continues where it stopped.
  4. Put on the SD card of your New 3DS (the builder can copy them for you):
       \\3ds\\p3p3ds.3dsx
       \\p3p3ds\\<your game>.iso
     and start P3P3DS from the Homebrew Launcher.

To move a save between a PSP or PPSSPP and P3P3DS, use the "Saves" tab.

Mods
  The "Mods" tab installs a texture pack made for PPSSPP (the folder with
  textures.ini), converted for the 3DS, into p3p3ds\\textures, and a mod (its
  folder with data inside, or its .cpk), compared with your ISO, into
  p3p3ds\\mods\\bind. "Install to" is your 3DS SD card, or any folder whose
  p3p3ds folder you copy to the root of the card later. An installed one is
  kept in a folder ending in .old.
  The tools behind it are in the tools folder and work from a command prompt:
    tools\\p3p-texpack.exe   inspect / keys / build / encode   (texture packs)
    tools\\p3p-cpk.exe       list / extract / diff / bind / patch  (CPK archives)
  Run either without arguments (p3p-cpk: --help) for its usage.

The resulting p3p3ds.3dsx contains code made from your copy of the game:
keep it to yourself, do not share it.

State of the port: see README.md on GitHub (sound and saves work, no
opening movie yet).

Licence
  P3P3DS {version}, Copyright (C) 2026-2027 enderlit (aka endercodezz) and
  contributors. It is free software: you can redistribute it and/or modify it
  under the terms of the GNU General Public License as published by the Free
  Software Foundation, either version 3 of the License, or (at your option)
  any later version (LICENSE.txt). It comes WITHOUT ANY WARRANTY.
  The game loads loose files from mods/bind, then mod.cpk and mod1.cpk
  through mod3.cpk in mods, then its original archives. No patch list is needed.
  Its complete source is at github.com/endercodezz/P3P3DS, tag v{version}.
  Parts keep their own licences, whose notices are in this folder:
    LICENSE-MIT.txt        the MIT notice of P3P3DS up to commit 90b3235 and
                           of the code contributed under it
    LICENSE-PSPRecomp.txt  upstream PSPRecomp by Jessica Natalia (MIT),
                           new P3P3DS changes GPL-3.0-or-later: sdk/bin,
                           sdk/include/psprecomp and its code in sdk/lib
    COPYING.LGPLv2.1.txt   the movie sound decoder, FFmpeg's ATRAC3plus decoder
                           by Maxim Poliakovski, under the GNU LGPL 2.1 or
                           later. It is linked into p3p3ds.3dsx from
                           sdk/lib/libp3p_atrac3plus.a; its source is in
                           third_party/atrac3plus, so you can rebuild it with
                           a changed decoder.
Persona 3 Portable is (c) ATLUS. This project is not affiliated with ATLUS or SEGA.
"""

README_LINUX = """P3P3DS Builder {version} (Linux x86-64)
========================================

Builds P3P3DS (Persona 3 Portable for New Nintendo 3DS) from YOUR OWN copy of
the game. Nothing is downloaded and no game data is included here.

You need
  * Linux x86-64 (the builder and its code generator are static binaries)
  * your Persona 3 Portable ISO, North American release ULUS-10512
  * devkitPro with the 3DS packages (https://devkitpro.org/wiki/devkitPro_pacman:
    `sudo dkp-pacman -S 3ds-dev`); found in $DEVKITPRO or /opt/devkitpro.
    NixOS: devkitPro's binaries need an FHS environment (see shell.nix, p3p-3ds).

How to use
  1. ./P3P3DS-Builder --iso "/path/to/Persona 3 Portable.iso"
     Options: --devkitpro <dir>, --out <file.3dsx>, --jobs <n>, --work <dir>.
  2. It takes about 5 to 15 minutes, depending on your CPU.
     An interrupted build continues where it stopped.
  3. Put on the SD card of your New 3DS:
       /3ds/p3p3ds.3dsx              (from output/)
       /p3p3ds/<your game>.iso
     and start P3P3DS from the Homebrew Launcher.

To continue a save from a PSP or PPSSPP:
  ./P3P3DS-Builder --import-save <save folder> --sd <SD card> [--replace]
To take a P3P3DS save back to a PSP or PPSSPP (it is encrypted as the PSP does):
  ./P3P3DS-Builder --export-save <SD card>/p3p3ds/ms0/PSP/SAVEDATA/ULUS10512DATA00 --to <memory stick or PPSSPP memstick> [--replace]

Mods (texture packs made for PPSSPP, mods as a folder with data/ or a .cpk):
  ./P3P3DS-Builder --install-texture-pack <pack folder> --sd <SD card or folder> [--replace]
      -> <SD card or folder>/p3p3ds/textures (converted for the 3DS)
  ./P3P3DS-Builder --install-mod <mod folder|mod.cpk> --iso <your ISO> --sd <SD card or folder> [--replace]
      -> <SD card or folder>/p3p3ds/mods/bind
  A folder that is not the SD card: copy its p3p3ds folder to the root of the card.
  An installed one is kept in a folder ending in .old. The tools themselves:
    tools/p3p-texpack   inspect / keys / build / encode   (texture packs)
    tools/p3p-cpk       list / extract / diff / bind / patch  (CPK archives)
  Run either without arguments (p3p-cpk: --help) for its usage.

The resulting p3p3ds.3dsx contains code made from your copy of the game:
keep it to yourself, do not share it.

State of the port: see README.md on GitHub (sound and saves work, no
opening movie yet).

Licence
  P3P3DS {version}, Copyright (C) 2026-2027 enderlit (aka endercodezz) and
  contributors. It is free software: you can redistribute it and/or modify it
  under the terms of the GNU General Public License as published by the Free
  Software Foundation, either version 3 of the License, or (at your option)
  any later version (LICENSE.txt). It comes WITHOUT ANY WARRANTY.
  The game loads loose files from mods/bind, then mod.cpk and mod1.cpk
  through mod3.cpk in mods, then its original archives. No patch list is needed.
  Its complete source is at github.com/endercodezz/P3P3DS, tag v{version}.
  Parts keep their own licences, whose notices are in this folder:
    LICENSE-MIT.txt        the MIT notice of P3P3DS up to commit 90b3235 and
                           of the code contributed under it
    LICENSE-PSPRecomp.txt  upstream PSPRecomp by Jessica Natalia (MIT),
                           new P3P3DS changes GPL-3.0-or-later: sdk/bin,
                           sdk/include/psprecomp and its code in sdk/lib
    COPYING.LGPLv2.1.txt   the movie sound decoder, FFmpeg's ATRAC3plus decoder
                           by Maxim Poliakovski, under the GNU LGPL 2.1 or
                           later. It is linked into p3p3ds.3dsx from
                           sdk/lib/libp3p_atrac3plus.a; its source is in
                           third_party/atrac3plus, so you can rebuild it with
                           a changed decoder.
Persona 3 Portable is (c) ATLUS. This project is not affiliated with ATLUS or SEGA.
"""

# macOS: the same console Builder as on Linux; only what differs is replaced.
README_MACOS = README_LINUX.replace(
    """P3P3DS Builder {version} (Linux x86-64)
========================================""",
    """P3P3DS Builder {version} (macOS, Apple silicon)
================================================""").replace(
    """  * Linux x86-64 (the builder and its code generator are static binaries)""",
    """  * a Mac with Apple silicon (M1 or later), macOS 13 or newer
  * macOS blocks programs downloaded from the internet that are not notarized.
    Once, in Terminal, in this folder:
      xattr -dr com.apple.quarantine .""").replace(
    """  * devkitPro with the 3DS packages (https://devkitpro.org/wiki/devkitPro_pacman:
    `sudo dkp-pacman -S 3ds-dev`); found in $DEVKITPRO or /opt/devkitpro.
    NixOS: devkitPro's binaries need an FHS environment (see shell.nix, p3p-3ds).""",
    """  * devkitPro with the 3DS packages (https://devkitpro.org/wiki/devkitPro_pacman:
    the macOS installer, then `sudo dkp-pacman -S 3ds-dev`); found in
    $DEVKITPRO or /opt/devkitpro.""")


def git_version() -> str:
    try:
        return subprocess.check_output(["git", "-C", str(ROOT), "rev-parse", "--short", "HEAD"], text=True).strip()
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


def package_native_profile(sdk: Path) -> None:
    config = ROOT / "profiles/p3p/config"
    shutil.copy2(config / "native_leaves.txt", sdk / "native_leaves.txt")
    # Only the generated code's dependencies, including transitive headers.
    for header in (
        "p3p_attack_motion.hpp",
        "p3p_battle_state.hpp",
        "p3p_field_walk.hpp",
        "p3p_keyframe_channels.hpp",
        "p3p_model_names.hpp",
        "p3p_native_libc.hpp",
        "p3p_native_matrix.hpp",
        "p3p_native_record_scan.hpp",
        "p3p_native_trig.hpp",
        "p3p_particle_vertices.hpp",
    ):
        shutil.copy2(config / header, sdk / "include" / header)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--version", default="0.1.0")
    parser.add_argument("--devkitpro", default="", help="devkitPro folder: strips debug info from the runtime objects")
    parser.add_argument("--texpack", type=Path, default=BUILD / "texpack/release" / f"p3p-texpack{EXE}",
                        help="p3p-texpack executable (release.yml: the static musl build on Linux)")
    parser.add_argument("--cpk", type=Path, default=BUILD / "cpk/release" / f"p3p-cpk{EXE}",
                        help="p3p-cpk executable (release.yml: the static musl build on Linux)")
    args = parser.parse_args()

    builder, recomp = f"P3P3DS-Builder{EXE}", f"psp_recomp{EXE}"
    tools = {f"p3p-texpack{EXE}": args.texpack, f"p3p-cpk{EXE}": args.cpk}
    required = {builder: BUILD / builder,
                recomp: BUILD / "recomp/PSPRecomp" / recomp,
                **RUNTIME_OBJECTS, **tools}
    missing = [name for name, path in required.items() if not path.exists()]
    if missing:
        print("missing build outputs: " + ", ".join(missing), file=sys.stderr)
        return 1

    name = f"P3P3DS-Builder-{args.version}" + ("" if WINDOWS else "-macos" if MACOS else "-linux")
    out = ROOT / "out" / name
    if out.exists():
        shutil.rmtree(out)
    sdk = out / "sdk"
    (sdk / "bin").mkdir(parents=True)
    (sdk / "lib").mkdir()
    shutil.copy2(required[builder], out / builder)
    (out / "tools").mkdir()
    for tool, path in tools.items():  # the Mods tab runs them from here (mod_tools.hpp)
        shutil.copy2(path, out / "tools" / tool)
    shutil.copy2(required[recomp], sdk / "bin" / recomp)
    strip = Path(args.devkitpro) / f"devkitARM/bin/arm-none-eabi-strip{EXE}" if args.devkitpro else None
    for obj, path in RUNTIME_OBJECTS.items():
        shutil.copy2(path, sdk / "lib" / obj)
        if strip and strip.exists():  # debug info is 95 % of the archives
            subprocess.check_call([str(strip), "--strip-debug", str(sdk / "lib" / obj)])
    shutil.copytree(ROOT / "recomp/PSPRecomp/include/psprecomp", sdk / "include" / "psprecomp")
    package_native_profile(sdk)
    (sdk / "VERSION").write_text(f"{args.version} {git_version()}\n", encoding="utf-8", newline="\n")
    for notice, source in NOTICES.items():
        shutil.copy2(ROOT / source, out / notice)
    readme = README_WINDOWS if WINDOWS else README_MACOS if MACOS else README_LINUX
    (out / "README.txt").write_text(readme.format(version=args.version), encoding="utf-8", newline="\r\n" if WINDOWS else "\n")

    if WINDOWS:
        archive = ROOT / "out" / f"{name}.zip"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
            for f in sorted(out.rglob("*")):
                if f.is_file():
                    z.write(f, Path(name) / f.relative_to(out))
    else:
        archive = ROOT / "out" / f"{name}.tar.gz"
        with tarfile.open(archive, "w:gz", compresslevel=9) as t:
            t.add(out, arcname=name)
    size = sum(f.stat().st_size for f in out.rglob("*") if f.is_file())
    print(f"{out} ({size / 1e6:.1f} MB), {archive} ({archive.stat().st_size / 1e6:.1f} MB)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

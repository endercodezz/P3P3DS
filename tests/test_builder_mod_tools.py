#!/usr/bin/env python3
"""Builder Mods tab back end (#125), end to end through the console options.

Lays out a release package in a scratch folder (P3P3DS-Builder + tools/ with
p3p-texpack and p3p-cpk, as make_release.py does), then runs
  --install-texture-pack <tools/texpack/tests/fixtures> --sd <fake SD or plain folder>
  --install-mod <mod folder> --iso <synthetic ULUS10512 image> --sd <fake SD>
and checks what lands on the SD card. Everything is synthetic: the image has a
PARAM.SFO with DISC_ID ULUS10512, an EBOOT.BIN placeholder and two tiny CPKs
made with the p3p-cpk test helpers, no game data.

A tool that is not built is skipped with a SKIP line (exit 77 when both are
missing); --require-all turns a missing tool into a failure (release.yml).
"""
import argparse
import importlib.util
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("cpk_test_cli", ROOT / "tools/cpk/test_cli.py")
cpk_cli = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cpk_cli)

failures = 0


def check(ok, what):
    global failures
    if not ok:
        print("FAIL:", what)
        failures += 1


def sfo(entries):
    """PARAM.SFO with UTF-8 string values."""
    keys, values, index = bytearray(), bytearray(), bytearray()
    for key, value in entries.items():
        data = value.encode() + b"\0"
        size = (len(data) + 3) & ~3
        index += struct.pack("<HHIII", len(keys), 0x0204, len(data), size, len(values))
        keys += key.encode() + b"\0"
        values += data.ljust(size, b"\0")
    keys += bytes(-len(keys) % 4)
    key_start = 20 + len(index)
    return b"\0PSF" + struct.pack("<IIII", 0x0101, key_start, key_start + len(keys), len(entries)) + index + keys + values


def iso(tree):
    """ISO9660 image of {"DIR/SUB/FILE": bytes}; one sector per directory."""
    sector = 2048
    dirs = {""}
    for path in tree:
        parts = path.split("/")
        for depth in range(1, len(parts)):
            dirs.add("/".join(parts[:depth]))
    order = sorted(dirs, key=lambda d: (d.count("/"), d))
    dir_sector = {d: 18 + i for i, d in enumerate(order)}
    next_sector = 18 + len(order)
    file_sector = {}
    for path in sorted(tree):
        file_sector[path] = next_sector
        next_sector += max(1, (len(tree[path]) + sector - 1) // sector)
    image = bytearray(next_sector * sector)
    descriptor = bytearray(sector)
    descriptor[0] = 1
    descriptor[1:6] = b"CD001"
    descriptor[156:156 + 34] = cpk_cli.iso_record(b"\0", dir_sector[""], sector, True)
    image[16 * sector:17 * sector] = descriptor
    record = cpk_cli.iso_record
    for d in order:
        parent = d.rsplit("/", 1)[0] if "/" in d else ""
        body = record(b"\0", dir_sector[d], sector, True) + record(b"\1", dir_sector[parent], sector, True)
        for child in sorted(x for x in dirs if x and (x.rsplit("/", 1)[0] if "/" in x else "") == d):
            body += record(child.rsplit("/", 1)[-1].encode(), dir_sector[child], sector, True)
        for path in sorted(p for p in tree if (p.rsplit("/", 1)[0] if "/" in p else "") == d):
            body += record(path.rsplit("/", 1)[-1].encode() + b";1", file_sector[path], len(tree[path]), False)
        start = dir_sector[d] * sector
        image[start:start + len(body)] = body
    for path, data in tree.items():
        start = file_sector[path] * sector
        image[start:start + len(data)] = data
    return bytes(image)


def run(builder, *args):
    result = subprocess.run([str(builder), *map(str, args)], capture_output=True, text=True, timeout=600)
    print(f"$ {builder.name} {' '.join(map(str, args))}  -> {result.returncode}\n{result.stdout}{result.stderr}", end="")
    return result


def test_texture_pack(builder, release, scratch):
    fixtures = ROOT / "tools/texpack/tests/fixtures"
    sd = scratch / "sd_tex"
    (sd / "p3p3ds").mkdir(parents=True)
    no_folder = run(builder, "--install-texture-pack", fixtures, "--sd", scratch / "missing")
    check(no_folder.returncode == 1 and "does not exist" in no_folder.stdout, "a folder that does not exist is refused")
    plain = scratch / "plain_folder"  # any folder: the console makes p3p3ds/ in it
    plain.mkdir()
    made = run(builder, "--install-texture-pack", fixtures, "--sd", plain)
    check(made.returncode == 0 and "Made the folder" in made.stdout and (plain / "p3p3ds/textures/index.bin").is_file(),
          "a folder without p3p3ds/ gets one")
    work = scratch / "custom work"
    first = run(builder, "--install-texture-pack", fixtures, "--sd", sd, "--work", work)
    check((work / "mods" / "texpack.log").is_file(), "mod work may live outside the package")
    target = sd / "p3p3ds/textures"
    check(first.returncode == 0, "texture pack installs")
    check((target / "index.bin").read_bytes()[:8] == b"P3TXPACK", "index.bin is a New 3DS pack")
    direct = scratch / "direct"
    subprocess.run([str(release / "tools" / texpack_name()), "build", str(fixtures), str(direct), "--max-size", "512"],
                   check=True, capture_output=True)
    for name in ("index.bin", "textures.bin"):
        check((target / name).read_bytes() == (direct / name).read_bytes(), f"{name} equals p3p-texpack build")
    again = run(builder, "--install-texture-pack", fixtures, "--sd", sd)
    check(again.returncode == 1 and "already a texture pack" in again.stdout, "an installed pack is not replaced silently")
    replaced = run(builder, "--install-texture-pack", fixtures, "--sd", sd, "--replace")
    check(replaced.returncode == 0 and (sd / "p3p3ds/textures.old/index.bin").is_file(), "--replace keeps the old pack in textures.old")
    not_pack = run(builder, "--install-texture-pack", sd, "--sd", sd, "--replace")
    check(not_pack.returncode == 1 and "textures.ini" in not_pack.stdout, "a folder without textures.ini is refused")


def test_mod(builder, scratch):
    plain = b"old plain"
    spr = b"\1\0\0\0not a pak"  # a container p3p-cpk cannot rebuild (as in its own tests)
    umd0 = cpk_cli.cpk([("data", "plain.bin", plain, len(plain)), ("data", "image.spr", spr, len(spr))])
    umd1 = cpk_cli.cpk([("data", "other.bin", b"other", 5)])
    image = scratch / "synthetic.iso"
    image.write_bytes(iso({
        "PSP_GAME/PARAM.SFO": sfo({"DISC_ID": "ULUS10512", "TITLE": "synthetic test image"}),
        "PSP_GAME/SYSDIR/EBOOT.BIN": b"~PSP placeholder",
        "PSP_GAME/USRDIR/UMD0.CPK": umd0,
        "PSP_GAME/USRDIR/UMD1.CPK": umd1,
    }))
    mod = scratch / "mod"
    (mod / "data").mkdir(parents=True)
    (mod / "data/plain.bin").write_bytes(b"new plain")
    (mod / "data/other.bin").write_bytes(b"OTHER")
    (mod / "data/image").mkdir()
    (mod / "data/image/a.tmx").write_bytes(b"tmx")  # inside data/image.spr: unresolved, p3p-cpk exits 1
    (mod / "data/new.bin").write_bytes(b"NEW")  # not in the game: written too (#127)
    (mod / "Package.xml").write_bytes(b"<x/>")  # mod manager data: ignored (#127)
    sd = scratch / "sd_mod"
    (sd / "p3p3ds").mkdir(parents=True)
    wrong = scratch / "wrong.iso"
    wrong.write_bytes(iso({"PSP_GAME/PARAM.SFO": sfo({"DISC_ID": "ULES01523"}), "PSP_GAME/SYSDIR/EBOOT.BIN": b"x"}))
    refused = run(builder, "--install-mod", mod, "--iso", wrong, "--sd", sd)
    check(refused.returncode == 1 and "ULES01523" in refused.stdout, "another disc is refused")
    first = run(builder, "--install-mod", mod, "--iso", image, "--sd", sd)
    target = sd / "p3p3ds/mods/bind"
    check(first.returncode == 0, "mod installs")
    check((target / "data/plain.bin").read_bytes() == b"new plain", "changed file of umd0.cpk is in bind/")
    check((target / "data/other.bin").read_bytes() == b"OTHER", "changed file of umd1.cpk is in bind/")
    check("unresolved data/image/a.tmx" in first.stdout, "an unplaceable file is reported")
    check((target / "data/new.bin").read_bytes() == b"NEW", "a file new to the game is in bind/")
    check("ignored Package.xml" in first.stdout and not (target / "Package.xml").exists(), "mod manager data is reported, not installed")
    again = run(builder, "--install-mod", mod, "--iso", image, "--sd", sd)
    check(again.returncode == 1 and "already a mod" in again.stdout, "an installed mod is not replaced silently")
    (mod / "data/plain.bin").write_bytes(b"newer plain")
    leftover = sd / "p3p3ds/mods/bind.new"  # an install killed while it copied (#241)
    leftover.mkdir()
    (leftover / "half.bin").write_bytes(b"half")
    replaced = run(builder, "--install-mod", mod, "--iso", image, "--sd", sd, "--replace")
    check(replaced.returncode == 0 and (target / "data/plain.bin").read_bytes() == b"newer plain", "--replace installs the new mod")
    check((sd / "p3p3ds/mods/bind.old/data/plain.bin").read_bytes() == b"new plain", "--replace keeps the old one in bind.old")
    check(not leftover.exists() and not (target / "half.bin").exists(), "a killed install leaves nothing behind")


def pak(entries):
    """The simple container of tools/cpk/src/pak.rs: a 252-byte name, the size, the data."""
    out = b""
    for name, data in entries:
        out += name.encode().ljust(252, b"\0") + struct.pack("<I", len(data)) + data + bytes(-len(data) % 64)
    return out + bytes(256)


def test_two_mods(builder, scratch):
    """#274: two mods that change files of one container, a shared file, and one file each."""
    base = pak([("a.bin", b"a0"), ("b.bin", b"b0"), ("c.bin", b"c0")])
    archive = cpk_cli.cpk([("data", "init.bin", base, len(base)), ("data", "one.bin", b"one0", 4), ("data", "two.bin", b"two0", 4)])
    image = scratch / "two.iso"
    image.write_bytes(iso({
        "PSP_GAME/PARAM.SFO": sfo({"DISC_ID": "ULUS10512"}), "PSP_GAME/SYSDIR/EBOOT.BIN": b"x",
        "PSP_GAME/USRDIR/UMD0.CPK": archive, "PSP_GAME/USRDIR/UMD1.CPK": cpk_cli.cpk([("data", "z.bin", b"z", 1)])}))
    for name, files in {"First": {"init/a.bin": b"a1", "init/c.bin": b"c1", "one.bin": b"one1"},
                        "Second": {"init/b.bin": b"b2", "init/c.bin": b"c2", "two.bin": b"two2"}}.items():
        for path, data in files.items():
            (scratch / name / "data" / path).parent.mkdir(parents=True, exist_ok=True)
            (scratch / name / "data" / path).write_bytes(data)
    sd = scratch / "sd_two"
    sd.mkdir()
    data = sd / "p3p3ds/mods/bind/data"

    def listed():
        lines = run(builder, "--list-mods", "--sd", sd).stdout.splitlines()
        return [tuple(line.split("  ", 1)) for line in lines]

    def holds(a, b, c, one, two, what):
        check((data / "init.bin").read_bytes() == pak([("a.bin", a), ("b.bin", b), ("c.bin", c)]), what + ": the container")
        for name, want in (("one.bin", one), ("two.bin", two)):
            check(((data / name).read_bytes() if (data / name).exists() else None) == want, f"{what}: {name}")

    for name in ("First", "Second"):
        check(run(builder, "--install-mod", scratch / name, "--iso", image, "--sd", sd).returncode == 0, f"{name} installs")
    mods = listed()
    check([name for _, name in mods] == ["First", "Second"], "both mods are listed, the lowest first")
    holds(b"a1", b"b2", b"c2", b"one1", b"two2", "the second mod on top")
    first, second = (i for i, _ in mods)
    check(run(builder, "--arrange-mods", f"{second},{first}", "--iso", image, "--sd", sd).returncode == 0, "the order changes")
    holds(b"a1", b"b2", b"c1", b"one1", b"two2", "the first mod on top")
    check(run(builder, "--arrange-mods", second, "--iso", image, "--sd", sd).returncode == 0, "the first mod is removed")
    holds(b"a0", b"b2", b"c2", None, b"two2", "the second mod alone")
    check(run(builder, "--arrange-mods", first, "--iso", image, "--sd", sd).returncode == 1, "a removed mod is unknown")
    check(run(builder, "--arrange-mods", second, "--sd", sd).returncode == 2, "the image is needed")
    check(run(builder, "--arrange-mods", "none", "--sd", sd).returncode == 0 and not data.parent.exists() and not listed(), "no mods")


def exe(name):
    return name + (".exe" if os.name == "nt" else "")


def texpack_name():
    return exe("p3p-texpack")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--builder", required=True, type=Path)
    parser.add_argument("--texpack", type=Path, help="p3p-texpack executable")
    parser.add_argument("--cpk", type=Path, help="p3p-cpk executable")
    parser.add_argument("--scratch", required=True, type=Path)
    parser.add_argument("--require-all", action="store_true")
    args = parser.parse_args()

    tools = {"p3p-texpack": args.texpack, "p3p-cpk": args.cpk}
    present = {name: path for name, path in tools.items() if path and path.is_file()}
    missing = sorted(set(tools) - set(present))
    if missing and args.require_all:
        print("FAIL: not built:", ", ".join(missing))
        return 1
    if not present:
        print("SKIP: neither p3p-texpack nor p3p-cpk is built")
        return 77

    shutil.rmtree(args.scratch, ignore_errors=True)
    release = args.scratch / "release"
    (release / "tools").mkdir(parents=True)
    builder = release / args.builder.name
    shutil.copy2(args.builder, builder)
    for name, path in present.items():
        shutil.copy2(path, release / "tools" / exe(name))

    if "p3p-texpack" in present:
        test_texture_pack(builder, release, args.scratch)
    else:
        print("SKIP: texture pack part (p3p-texpack not built)")
    if "p3p-cpk" in present:
        test_mod(builder, args.scratch)
        test_two_mods(builder, args.scratch)
    else:
        print("SKIP: mod part (p3p-cpk not built: python tools/cpk/check.py)")
    print("FAILED" if failures else "OK", f"({failures} failures)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())

"""Exercise the original game's CRI loader with a local disc, never a tracked asset."""
import csv
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/cpk"))
from test_cli import cpk, chunk, mask, DEFAULT, utf_table, ROW, U16, U32, U64, STRING  # noqa: E402


def archive(data, extra=0, masked=False):
    def block(tag, table):
        raw = chunk(tag, mask(table) if masked else table)
        return raw[:4] + bytes(4) + raw[8:] if masked else raw

    columns = [("DirName", STRING, ROW), ("FileName", STRING, ROW), ("FileSize", U32, ROW),
               ("ExtractSize", U32, ROW), ("FileOffset", U64, ROW)]
    start = 2048 if extra else 4096
    relative = start - 2048
    rows = [("data", "init.bin", len(data), len(data), relative)]
    rows.extend(("data", f"test{i:05}.bin", 1, 1, relative + len(data) + i) for i in range(extra))
    toc = block(b"TOC ", utf_table(columns, rows))
    payload = data + bytes(extra)
    # Exercise both common layouts, including a TOC larger than the old slot.
    offset = (start + len(payload) + 2047) & ~2047 if extra else 2048
    head = block(b"CPK ", utf_table([
        ("TocOffset", U64, ROW), ("TocSize", U64, ROW), ("ContentOffset", U64, ROW),
        ("ContentSize", U64, ROW), ("Files", U32, ROW), ("Align", U16, ROW),
        ("Version", U16, ROW), ("Revision", U16, ROW), ("FileSize", U64, DEFAULT, 0)],
        [(offset, len(toc), start, len(payload), len(rows), 2048, 7, 1)]))
    if extra:
        return (head.ljust(start, b"\0") + payload).ljust(offset, b"\0") + toc
    return head.ljust(offset, b"\0") + toc.ljust(2048, b"\0") + data


def synthetic(root, exe):
    good = archive(b"abc")
    (root / "ok.cpk").write_bytes(good)
    (root / "ok-masked.cpk").write_bytes(archive(b"abc", masked=True))
    (root / "bad-mask").write_bytes(good[:4] + bytes(4) + good[8:])
    for cut in (0, 2047, 2048, 2079, 4096, len(good) - 1):
        (root / f"cut-{cut}").write_bytes(good[:cut])
    # Corrupt each independently, retaining both magic strings and field names.
    for base in (0, 2048):
        for field, size in ((0, 4), (8, 8), (20, 4), (26, 2), (28, 4), (32, 4),
                            (36, 4), (40, 2), (42, 2), (44, 4), (48, 1), (49, 4)):
            bad = bytearray(good)
            pos = base + field
            bad[pos:pos + size] = b"\xff" * size
            (root / f"bad-{pos}").write_bytes(bad)
        row = base + 24 + int.from_bytes(good[base + 26:base + 28], "big")
        for field in (0, 4, 8, 12, 16, 20):
            bad = bytearray(good)
            bad[row + field:row + field + 4] = b"\xff" * 4
            (root / f"row-{row + field}").write_bytes(bad)
    mods = root / "mods"
    mods.mkdir()
    (mods / "mod.cpk").write_bytes(archive(b"abc", extra=26000))
    (mods / "mod1.cpk").write_bytes(good)
    (mods / "mod2.cpk").write_bytes(good[:2048])
    subprocess.run([exe, root], check=True, timeout=30)


def check(root, runner, tool, iso):
    subprocess.run([tool, "extract", iso, "/PSP_GAME/USRDIR/umd0.cpk", "data/init.bin", root], check=True)
    original = (root / "data/init.bin").read_bytes()
    mods = root / "mods"
    loose = mods / "bind/data/init.bin"
    loose.parent.mkdir(parents=True)
    loose.write_bytes(original)
    archives = ["mod.cpk", "mod1.cpk", "mod2.cpk", "mod3.cpk"]
    for name in archives:
        (mods / name).write_bytes(archive(original))

    def run(expected, large=False):
        trace = root / "reads.csv"
        proc = subprocess.run([runner, "--umd", iso, "--ms0", root / "ms0", "--mods", mods,
                               "--run-until-blocker", "--max-dispatches", "1500000" if large else "400000",
                               "--render-from", "999999", "--io-trace", trace],
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
        if b"Stop Reason: Dispatch limit reached" not in proc.stdout or b"Stable bootstrap: PASS" not in proc.stdout:
            raise AssertionError(proc.stdout[:2500])
        with trace.open(encoding="utf8") as f:
            rows = list(csv.DictReader(f))
        # Exclude CPK headers and TOCs. Verify the actual payload, not just an open.
        payload = [r for r in rows if r["path"].startswith("ms0:") and
                   ("/bind/" in r["path"] or
                    (2048 <= int(r["offset"]) < 2048 + len(original) if large else int(r["offset"]) >= 4096))]
        assert all(any(r["path"].endswith(f"umd{i}.cpk") for r in rows) for i in (0, 1))
        if expected:
            assert {r["path"] for r in payload} == {"ms0:/PSP/P3P/" + expected}, payload
            assert sum(int(r["size"]) for r in payload) == len(original), payload
        else:
            assert not payload
            assert any(r["path"].endswith("umd0.cpk") and int(r["offset"]) > 0x40000 for r in rows)
        print("PASS", expected or "base")

    (mods / "mod2.cpk").write_bytes(archive(original, masked=True))
    run("bind/data/init.bin")
    loose.unlink()
    for name in archives:
        run(name)
        (mods / name).unlink()
    run(None)
    (mods / "mod.cpk").write_bytes(archive(original, extra=26000))
    run("mod.cpk", large=True)
    (mods / "mod.cpk").write_bytes(archive(original)[:2048])
    run(None)
    # A partial CPK header without TocSize must not reach the guest parser.
    (mods / "mod.cpk").write_bytes(cpk([("data", "init.bin", original, len(original))]))
    run(None)
    (mods / "mod.cpk").write_bytes(b"x" * 2048)
    run(None)


if __name__ == "__main__":
    if len(sys.argv) == 2:
        (ROOT / ".tmp").mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / ".tmp") as folder:
            synthetic(Path(folder), sys.argv[1])
        sys.exit(0)
    images = list(ROOT.glob("*.iso"))
    runner, tool = map(Path, sys.argv[1:])
    if len(images) != 1 or not tool.is_file():
        print("Requires a local ULUS-10512 ISO and p3p-cpk")
        sys.exit(77)
    (ROOT / ".tmp").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / ".tmp") as folder:
        check(Path(folder), runner, tool, images[0])

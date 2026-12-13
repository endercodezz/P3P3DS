"""Exercise the original game's CRI loader with a local disc, never a tracked asset."""
import csv
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/cpk"))
from test_cli import cpk, chunk, utf_table, ROW, U16, U32, U64, STRING  # noqa: E402


def archive(data):
    """Single uncompressed member. The game reads a sector and requires TocSize."""
    toc = chunk(b"TOC ", utf_table([
        ("DirName", STRING, ROW), ("FileName", STRING, ROW), ("FileSize", U32, ROW),
        ("ExtractSize", U32, ROW), ("FileOffset", U64, ROW)],
        [("data", "init.bin", len(data), len(data), 2048)]))
    head = chunk(b"CPK ", utf_table([
        ("TocOffset", U64, ROW), ("TocSize", U64, ROW), ("ContentOffset", U64, ROW),
        ("ContentSize", U64, ROW), ("Files", U32, ROW), ("Align", U16, ROW),
        ("Version", U16, ROW), ("Revision", U16, ROW)],
        [(2048, len(toc), 4096, len(data), 1, 2048, 7, 1)]))
    return head.ljust(2048, b"\0") + toc.ljust(2048, b"\0") + data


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

    def run(expected):
        trace = root / "reads.csv"
        proc = subprocess.run([runner, "--umd", iso, "--ms0", root / "ms0", "--mods", mods,
                               "--run-until-blocker", "--max-dispatches", "400000",
                               "--render-from", "999999", "--io-trace", trace],
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
        if b"Stop Reason: Dispatch limit reached" not in proc.stdout or b"Stable bootstrap: PASS" not in proc.stdout:
            raise AssertionError(proc.stdout[:2500])
        with trace.open(encoding="utf8") as f:
            rows = list(csv.DictReader(f))
        # Exclude CPK headers and TOCs. Verify the actual payload, not just an open.
        payload = [r for r in rows if r["path"].startswith("ms0:") and
                   ("/bind/" in r["path"] or int(r["offset"]) >= 4096)]
        assert all(any(r["path"].endswith(f"umd{i}.cpk") for r in rows) for i in (0, 1))
        if expected:
            assert {r["path"] for r in payload} == {"ms0:/PSP/P3P/" + expected}, payload
            assert sum(int(r["size"]) for r in payload) == len(original), payload
        else:
            assert not payload
            assert any(r["path"].endswith("umd0.cpk") and int(r["offset"]) > 0x40000 for r in rows)
        print("PASS", expected or "base")

    run("bind/data/init.bin")
    loose.unlink()
    for name in archives:
        run(name)
        (mods / name).unlink()
    run(None)
    # A partial CPK header without TocSize must not reach the guest parser.
    (mods / "mod.cpk").write_bytes(cpk([("data", "init.bin", original, len(original))]))
    run(None)
    (mods / "mod.cpk").write_bytes(b"x" * 2048)
    run(None)


if __name__ == "__main__":
    images = list(ROOT.glob("*.iso"))
    runner, tool = map(Path, sys.argv[1:])
    if len(images) != 1 or not tool.is_file():
        print("Requires a local ULUS-10512 ISO and p3p-cpk")
        sys.exit(77)
    (ROOT / ".tmp").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / ".tmp") as folder:
        check(Path(folder), runner, tool, images[0])

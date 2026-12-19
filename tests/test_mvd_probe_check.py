#!/usr/bin/env python3
"""tools/mvd_probe_check.py (#198) on fabricated probe output: the luma in the
odd byte lane and every picture matching passes; a picture late (lag 1) and a
wrong picture fail and are reported."""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
failures = 0


def check(ok, what):
    global failures
    if not ok:
        print(f"FAIL: {what}")
        failures += 1


def write_case(folder, sums, ours, lane="luma_odd"):
    folder.mkdir(parents=True)
    ref = folder / "ref"
    ref.mkdir()
    lines = ["#tb 0: 1001/30000"] + [f"0, {i}, {i}, 1, 130560, 0x{v:08x}" for i, v in enumerate(sums)]
    (ref / "luma.framecrc").write_text("\n".join(lines) + "\n")
    probe = folder / "probe"
    probe.mkdir()
    rows = ["frame,nal,nal_type,process_status,render_status,process_us,render_us,luma_even,luma_odd"]
    for i, v in enumerate(ours):
        even, odd = (0x1234, v) if lane == "luma_odd" else (v, 0x1234)
        rows.append(f"{i},{i * 3},1,0x00017000,0x00017000,{9000 + i},{2000},0x{even:08x},0x{odd:08x}")
    (probe / "result.csv").write_text("\n".join(rows) + "\n")
    (probe / "summary.txt").write_text("mvdstdInit 0x00000000\nframes %d\n" % len(ours))
    return probe, ref


def run(probe, ref):
    out = subprocess.run([sys.executable, str(ROOT / "tools" / "mvd_probe_check.py"), str(probe), str(ref), "--ffmpeg", str(probe / "none")],
                         capture_output=True, text=True)
    return out.returncode, json.loads((probe / "check.json").read_text())


def main():
    sums = [0x1000 + i * 77 for i in range(40)]
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        code, r = run(*write_case(tmp / "good", sums, sums))
        check(code == 0 and r["ok"] and r["luma_lane"] == "luma_odd" and r["matching"] == 40, f"all match: {code} {r}")
        check(abs(r["ms_per_picture"]["mean"] - (9019.5 + 2000) / 1000) < 0.01 and r["ms_per_picture"]["over_budget"] == 0, "timing")
        code, r = run(*write_case(tmp / "late", sums, [0x9999] + sums[:-1], lane="luma_even"))
        check(code == 1 and r["lag"] == 1 and r["luma_lane"] == "luma_even" and r["matching"] == 39, f"one picture late: {r}")
        bad = list(sums)
        bad[17] = 0xDEAD
        code, r = run(*write_case(tmp / "bad", sums, bad))
        check(code == 1 and r["first_mismatch"] == 17 and r["matching"] == 39, f"one wrong picture: {r}")
    if failures == 0:
        print("test_mvd_probe_check: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())

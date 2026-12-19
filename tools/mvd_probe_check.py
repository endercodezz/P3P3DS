#!/usr/bin/env python3
"""Compare a p3p_mvd_probe run on a New 3DS with the FFmpeg reference (#198).

    python tools/mvd_probe_check.py <probe dir> <reference dir> [--ffmpeg DIR]

<probe dir>: sdmc:/p3p3ds/mvd_probe/ copied from the SD card (result.csv,
summary.txt, nal_status.csv, frame_*.yuyv). <reference dir>: the folder
tools/movie_reference.py wrote for the same movie (luma.framecrc).

Reports which byte lane of MVD's YUYV422 output is the luma, how many pictures
match FFmpeg's Y plane (also with MVD one or more pictures late), the decode
times against the 29.97 fps budget, and MVD's status per NAL unit type. With an
FFmpeg (PATH, --ffmpeg or P3P_FFMPEG) the saved pictures become PNG files next
to them. Writes check.json into <probe dir>. Exit 0 when every picture matches.
"""
import argparse
import csv
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

FRAME_BUDGET_MS = 1001 / 30  # 29.97 fps
EXE = ".exe" if os.name == "nt" else ""


def reference_luma(path):
    sums = []
    for line in open(path):
        if line.startswith("#") or not line.strip():
            continue
        sums.append(int(line.split(",")[-1].strip(), 16))
    return sums


def percentile(values, p):
    if not values:
        return 0.0
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(round(p / 100 * (len(ordered) - 1))))]


def best_alignment(ours, theirs):
    """(lag, matches): MVD's picture i compared with reference picture i - lag."""
    best = (0, -1)
    for lag in range(0, 4):
        matches = sum(1 for i, v in enumerate(ours) if 0 <= i - lag < len(theirs) and v == theirs[i - lag])
        if matches > best[1]:
            best = (lag, matches)
    return best


def main():
    a = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    a.add_argument("probe")
    a.add_argument("reference")
    a.add_argument("--ffmpeg", help="folder with ffmpeg, to turn frame_*.yuyv into PNG")
    args = a.parse_args()
    probe, reference = Path(args.probe), Path(args.reference)

    with open(probe / "result.csv", newline="") as f:
        rows = list(csv.DictReader(f))
    theirs = reference_luma(reference / "luma.framecrc")
    report = {"pictures": len(rows), "reference_pictures": len(theirs)}

    lanes = {}
    for lane in ("luma_even", "luma_odd"):
        ours = [int(r[lane], 16) for r in rows]
        lag, matches = best_alignment(ours, theirs)
        lanes[lane] = {"lag": lag, "matching": matches}
    lane = max(lanes, key=lambda k: lanes[k]["matching"])
    report["luma_lane"] = lane
    report["lag"] = lanes[lane]["lag"]
    report["matching"] = lanes[lane]["matching"]
    ours = [int(r[lane], 16) for r in rows]
    first_bad = next((i for i, v in enumerate(ours) if not (0 <= i - report["lag"] < len(theirs)) or v != theirs[i - report["lag"]]), None)
    report["first_mismatch"] = first_bad

    times = [(int(r["process_us"]) + int(r["render_us"])) / 1000 for r in rows]
    report["ms_per_picture"] = {
        "mean": round(sum(times) / len(times), 3) if times else 0,
        "p50": percentile(times, 50), "p95": percentile(times, 95), "p99": percentile(times, 99),
        "max": max(times) if times else 0,
        "over_budget": sum(1 for t in times if t > FRAME_BUDGET_MS), "budget": round(FRAME_BUDGET_MS, 3),
        "render_mean": round(sum(int(r["render_us"]) for r in rows) / 1000 / len(rows), 3) if rows else 0,
    }
    if (probe / "summary.txt").is_file():
        report["summary"] = dict(line.split(" ", 1) for line in (probe / "summary.txt").read_text().splitlines() if " " in line)
    if (probe / "nal_status.csv").is_file():
        with open(probe / "nal_status.csv", newline="") as f:
            report["nal_status"] = [dict(r) for r in csv.DictReader(f)]

    folder = args.ffmpeg or os.environ.get("P3P_FFMPEG")
    ffmpeg = next((str(c) for c in (Path(folder) / ("ffmpeg" + EXE), Path(folder) / "bin" / ("ffmpeg" + EXE)) if c.is_file()), None) \
        if folder else shutil.which("ffmpeg")
    if ffmpeg:
        for raw in sorted(probe.glob("frame_*.yuyv")):
            subprocess.run([ffmpeg, "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "yuyv422", "-s", "480x272", "-i", str(raw),
                            str(raw.with_suffix(".png"))], check=False)

    report["ok"] = bool(rows) and report["lag"] == 0 and report["matching"] == len(rows) == len(theirs)
    (probe / "check.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps(report, indent=2))
    return 0 if report["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())

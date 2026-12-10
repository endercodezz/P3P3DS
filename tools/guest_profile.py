#!/usr/bin/env python3
"""Guest-function profile from PC runner samples (#148, S0.4).

Attributes the `--sample` host addresses of a PC build to guest functions:
addr2line maps each address to a line of a generated_unit_*.cpp, the nearest
preceding `L_XXXXXXXX:` label or `diagnostic_pc = 0x...` marker on that line
gives the guest PC, and the function extents of tools/guest_abi_census.py give
the guest function. The runner must be built with line tables for the AOT
units, e.g. a production build configured with "-DP3P_AOT_OPT=-O2 -g1".

Usage:
  python tools/guest_profile.py <runner.exe> <samples>[,<samples>...] <generated dir> \
      [--addr2line PATH] [--elf PATH] [--functions CSV] [--top N]

Several sample files (runs of the same route) are added together; each keeps its
own module base. Sample counts are not a time measure: shares only.
"""
import argparse
import bisect
import collections
import csv
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guest_abi_census as census  # noqa: E402

LINK_BASE = 0x140000000  # PE image base of the MinGW runner
MARK = re.compile(r"diagnostic_pc = 0x([0-9A-F]{8})u|^L_([0-9A-F]{8}):")
UNIT_LINE = re.compile(r"(.*generated_unit_\d+\.cpp):(\d+)")


def read_samples(paths):
    """Executable-relative sample counts (as link addresses) and the total."""
    counts, total = collections.Counter(), 0
    for path in paths:
        modules, run = [], collections.Counter()
        for line in open(path):
            parts = line.split()
            if parts[0] == "module":
                modules.append((int(parts[1], 16), int(parts[2], 16), parts[3]))
            else:
                run[int(parts[0], 16)] += int(parts[1])
        exe = next(m for m in modules if m[2].lower().endswith(".exe"))
        total += sum(run.values())
        for address, n in run.items():
            if exe[0] <= address < exe[0] + exe[1]:
                counts[address - exe[0] + LINK_BASE] += n
    return counts, total


def guest_functions(elf, functions_csv):
    """Guest PC -> start of the function that contains it."""
    image, text = census.load_image(elf)
    seeds = {int(r["address"], 16): r["source"] for r in csv.DictReader(open(functions_csv))}
    census.JR_TABLES.update(census.jump_tables(image, text))
    starts = {s for s, src in seeds.items() if src in ("direct_jal_target", "elf_entry") and text[0] <= s < text[1]}
    owner = {}
    for s in sorted(starts):
        for pc in census.reach(image, text, s, starts, census.JR_TABLES):
            owner.setdefault(pc, s)
    for s in sorted(seeds):
        if s not in starts and text[0] <= s < text[1] and s not in owner:
            starts.add(s)
            for pc in census.reach(image, text, s, starts, census.JR_TABLES):
                owner.setdefault(pc, s)
    return owner


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("exe")
    ap.add_argument("samples")
    ap.add_argument("generated")
    ap.add_argument("--addr2line", default="addr2line")
    ap.add_argument("--elf", default="profiles/p3p/game/eboot.elf")
    ap.add_argument("--functions", default="experiments/p3p-analysis/p3p_report_function_seeds.csv")
    ap.add_argument("--top", type=int, default=40)
    a = ap.parse_args()

    counts, total = read_samples(a.samples.split(","))
    addresses = sorted(counts)
    lines = subprocess.run([a.addr2line, "-e", a.exe], input="\n".join(hex(x) for x in addresses),
                           capture_output=True, text=True, check=True).stdout.splitlines()
    owner = guest_functions(a.elf, a.functions)
    marks = {}

    def guest_pc(path, line):
        if path not in marks:
            marks[path] = [(i, int(m.group(1) or m.group(2), 16))
                           for i, text in enumerate(open(path, errors="replace"), 1) if (m := MARK.search(text))]
        k = bisect.bisect_right(marks[path], (line, 1 << 40)) - 1
        return marks[path][k][1] if k >= 0 else None

    kinds, per_function = collections.Counter(), collections.Counter()
    for address, where in zip(addresses, lines):
        n = counts[address]
        m = UNIT_LINE.match(where)
        if not m:
            kinds["host code (runtime, HLE, GE)"] += n
            continue
        path = m.group(1)
        if not os.path.exists(path):
            path = os.path.join(a.generated, os.path.basename(path))
        pc = guest_pc(path, int(m.group(2)))
        if pc is None:
            kinds["unit entry and dispatch"] += n
            continue
        kinds["guest code"] += n
        per_function[owner.get(pc, pc)] += n
    kinds["other modules (system DLLs)"] = total - sum(counts.values())

    print(f"samples {total}")
    for kind, n in kinds.most_common():
        print(f"  {kind:30} {n:7} {100 * n / total:5.1f} %")
    guest = kinds["guest code"] or 1
    running = 0
    print("guest functions (share of guest-code samples, cumulative):")
    for start, n in per_function.most_common(a.top):
        running += n
        print(f"  0x{start:08X} {n:7} {100 * n / guest:5.1f} %  {100 * running / guest:5.1f} %")
    for k in (10, 50, 100, 200):
        print(f"  top {k:3}: {100 * sum(n for _, n in per_function.most_common(k)) / guest:5.1f} % of guest code")
    print(f"  functions sampled: {len(per_function)}")


if __name__ == "__main__":
    main()

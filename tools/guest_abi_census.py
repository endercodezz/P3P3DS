#!/usr/bin/env python3
"""Static MIPS calling-convention census of the game's functions (#148, S0.2).

Answers, for a function-level code generator: which guest functions follow the
o32 rules a caller could rely on (callee-saved s0-s7/fp saved and restored,
$sp changed only by its own frame), which read their own return address, and
which leave through `jr` on a register other than $ra.

Functions: the entries of the function list
(experiments/p3p-analysis/p3p_report_function_seeds.csv, 21,965 for ULUS-10512)
are only candidates: it also lists jump-table cases, blocks reached through a
code pointer and pointers into data. A function here is what is reachable from
a `jal` target (or the ELF entry) inside .text by branches, `j` and recognized
jump tables, stopping at `jr $ra`, other `jr`, and `j` to another function (a
tail call). A listed pointer not reached that way starts a function of its own
(a callback). Code is read from the decrypted PRX (profiles/p3p/game/eboot.elf,
not in git) at the PSP user base 0x08804000; relocations do not touch register
fields, so they are applied by hand only where an address is needed.

Usage: python tools/guest_abi_census.py [--elf PATH] [--functions CSV] [--json OUT]
"""
import argparse
import collections
import csv
import json
import struct
import sys

BASE = 0x08804000
SAVED = set(range(16, 24)) | {30}  # s0-s7, fp (s8)
SP, RA = 29, 31


def load_image(path):
    """PT_LOAD segments at their runtime addresses, and the .text range."""
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF":
        sys.exit(f"{path}: not an ELF file")
    e_phoff, e_shoff = struct.unpack_from("<II", data, 0x1C)
    e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<5H", data, 0x2A)
    image = {}
    for i in range(e_phnum):
        p_type, p_offset, p_vaddr, _, p_filesz, _, _, _ = struct.unpack_from("<8I", data, e_phoff + i * e_phentsize)
        if p_type == 1 and p_filesz:
            image[BASE + p_vaddr] = data[p_offset:p_offset + p_filesz]
    names_off = struct.unpack_from("<I", data, e_shoff + e_shstrndx * e_shentsize + 16)[0]
    for i in range(e_shnum):
        name, _, _, addr, _, size = struct.unpack_from("<6I", data, e_shoff + i * e_shentsize)
        if data[names_off + name:].split(b"\0", 1)[0] == b".text":
            return image, (BASE + addr, BASE + addr + size)
    sys.exit(f"{path}: no .text section")


def word_at(image, addr):
    for start, blob in image.items():
        if start <= addr < start + len(blob) - 3:
            return struct.unpack_from("<I", blob, addr - start)[0]
    return None


def decode(w):
    """(destination GPRs, source GPRs, kind) of one Allegrex word; kind names
    the control flow that matters here."""
    op, rs, rt, rd = w >> 26, (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31
    fn = w & 63
    if w == 0:
        return (), (), None
    if op == 0:  # SPECIAL
        if fn == 0x08:
            return (), (rs,), "jr"
        if fn == 0x09:
            return (rd,), (rs,), "jalr"
        if fn in (0x0C, 0x0D, 0x0F):  # syscall, break, sync
            return (), (), None
        if fn in (0x10, 0x12):  # mfhi, mflo
            return (rd,), (), None
        if fn in (0x11, 0x13):  # mthi, mtlo
            return (), (rs,), None
        if fn in (0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x2E, 0x2F):  # mult/div, madd/msub
            return (), (rs, rt), None
        if fn in (0x00, 0x02, 0x03):  # sll, srl/rotr, sra
            return (rd,), (rt,), None
        if fn in (0x16, 0x17):  # clz, clo
            return (rd,), (rs,), None
        return (rd,), (rs, rt), None  # sllv, addu, or, slt, movz, max, ...
    if op == 1:  # REGIMM
        return ((RA,) if rt in (0x10, 0x11, 0x12, 0x13) else ()), (rs,), ("call" if rt in (0x10, 0x11, 0x12, 0x13) else None)
    if op == 2:
        return (), (), "j"
    if op == 3:
        return (RA,), (), "call"
    if op in (4, 5, 0x14, 0x15):  # beq, bne (likely)
        return (), (rs, rt), None
    if op in (6, 7, 0x16, 0x17):  # blez, bgtz (likely)
        return (), (rs,), None
    if 8 <= op <= 14:  # addi..xori
        return (rt,), (rs,), None
    if op == 15:  # lui
        return (rt,), (), None
    if op == 0x10 and rs in (0, 2):  # mfc0/cfc0 (kernel only)
        return (rt,), (), None
    if op == 0x11:  # COP1
        if rs in (0, 2):  # mfc1, cfc1
            return (rt,), (), None
        if rs in (4, 6):  # mtc1, ctc1
            return (), (rt,), None
        return (), (), None
    if op == 0x12 and rs in (3,):  # VFPU mfv/mfvc
        return (rt,), (), None
    if op == 0x12 and rs in (7,):  # mtv/mtvc
        return (), (rt,), None
    if op == 0x1F:  # SPECIAL3: ext, ins, bshfl (seb, seh, wsbh, bitrev)
        if fn in (0x00, 0x04):
            return (rt,), (rs, rt) if fn == 4 else (rs,), None
        if fn == 0x20:
            return (rd,), (rt,), None
        return (), (), None
    if 0x20 <= op <= 0x26 or op == 0x30:  # loads, ll
        return (rt,), (rs,) + ((rt,) if op in (0x22, 0x26) else ()), "load"
    if 0x28 <= op <= 0x2E:  # stores
        return (), (rs, rt), "store"
    if op == 0x38:  # sc
        return (rt,), (rs, rt), "store"
    return (), ((rs,) if op in (0x31, 0x35, 0x39, 0x3D, 0x32, 0x36, 0x3A, 0x3E) else ()), None  # FPU/VFPU memory


def jump_tables(image, text):
    """jr site -> case targets of the compiler jump table it reads. Pattern
    before `jr rX`: `sltiu rC, rI, N` (N cases), `lui rT, hi` + `addiu rT, rT,
    lo` (table address) and `lw rX`. Without the sltiu (bound tested earlier)
    the table runs while its entries point within 64 KiB of the jr. lui/addiu and the table words are read
    unrelocated: the PRX relocations add the load base to both (R_MIPS_HI16/
    LO16, R_MIPS_32)."""
    tables = {}
    for pc in range(text[0], text[1], 4):
        w = word_at(image, pc)
        if w is None or w >> 26 != 0 or w & 63 != 0x08 or (w >> 21) & 31 == RA:
            continue
        count = hi = lo = None
        for back in range(1, 16):
            v = word_at(image, pc - 4 * back)
            if v is None:
                break
            op, rs, rt, imm = v >> 26, (v >> 21) & 31, (v >> 16) & 31, v & 0xFFFF
            if op == 0x0B and count is None:  # sltiu
                count = imm
            elif op == 0x0F and hi is None:  # lui
                hi = imm
            elif op == 0x09 and rs == rt and lo is None:  # addiu rT, rT, lo
                lo = imm - 0x10000 if imm & 0x8000 else imm
        if hi is None or lo is None or (count is not None and not 0 < count <= 1024):
            continue
        table = ((hi << 16) + lo + BASE) & 0xFFFFFFFF
        near = lambda t: text[0] <= t < text[1] and abs(t - pc) < 0x10000
        if count is None:
            # Bound checked by an earlier branch: take the entries that point
            # near the jr, as compiler jump tables do.
            targets = []
            while len(targets) < 1024:
                e = word_at(image, table + 4 * len(targets))
                if e is None or not near((e + BASE) & 0xFFFFFFFF):
                    break
                targets.append((e + BASE) & 0xFFFFFFFF)
            if targets:
                tables[pc] = targets
            continue
        entries = [word_at(image, table + 4 * i) for i in range(count)]
        targets = [(e + BASE) & 0xFFFFFFFF for e in entries if e is not None]
        if len(targets) == count and all(text[0] <= t < text[1] for t in targets):
            tables[pc] = targets
    return tables


def jump_target(pc, w):
    return ((pc + 4) & 0xF0000000) | ((((w & 0x03FFFFFF) + (BASE >> 2)) & 0x03FFFFFF) << 2)


def reach(image, text, start, starts, tables):
    """Instructions of the function at `start` (see the module docstring)."""
    seen, work = set(), [start]
    def add(t):
        if text[0] <= t < text[1] and t not in seen and (t == start or t not in starts):
            work.append(t)
    while work:
        pc = work.pop()
        while text[0] <= pc < text[1] and pc not in seen and (pc == start or pc not in starts):
            seen.add(pc)
            w = word_at(image, pc)
            op, rs, rt = w >> 26, (w >> 21) & 31, (w >> 16) & 31
            simm = (w & 0xFFFF) - 0x10000 if w & 0x8000 else w & 0xFFFF
            branch = op in (4, 5, 6, 7, 0x14, 0x15, 0x16, 0x17) or (op == 1 and rt in (0, 1, 2, 3))
            if branch:
                seen.add(pc + 4)
                add(pc + 4 + 4 * simm)
                if op in (4, 0x14) and rs == 0 and rt == 0:  # b (beq $0,$0): unconditional
                    break
                pc += 8
                continue
            if op == 2:  # j: inside the function, or a tail call
                seen.add(pc + 4)
                add(jump_target(pc, w))
                break
            if op == 0 and w & 63 == 0x08:  # jr
                seen.add(pc + 4)
                for t in tables.get(pc, ()):
                    add(t)
                break
            pc += 4
    return seen


def analyse(image, pcs, start):
    f = collections.Counter()
    written, saved, restored = set(), set(), set()
    calls = 0
    f["frame"] = 0
    for pc in sorted(pcs):
        w = word_at(image, pc)
        f["instructions"] += 1
        dst, src, kind = decode(w)
        op, rs, rt, imm = w >> 26, (w >> 21) & 31, (w >> 16) & 31, w & 0xFFFF
        simm = imm - 0x10000 if imm & 0x8000 else imm
        if kind in ("call", "jalr"):
            calls += 1
        if op == 9 and rs == SP and rt == SP:  # addiu sp, sp, imm: the frame
            if simm < 0 and pc - start < 32:
                f["frame"] = -simm
        elif SP in dst:
            f["sp_other_write"] += 1
        if kind == "store" and op == 0x2B and rs == SP and rt in SAVED | {RA}:
            saved.add(rt)
        elif kind == "load" and op == 0x23 and rs == SP and rt in SAVED | {RA}:
            restored.add(rt)
        written.update(d for d in dst if d in SAVED)
        if kind == "jr":
            f["jr_ra" if rs == RA else "jr_other"] += 1
            if rs != RA and pc not in JR_TABLES:
                f["jr_unknown"] += 1
        elif RA in src and not (kind == "store" and op == 0x2B and rs == SP):
            f["reads_ra"] += 1  # $ra used as data (not jr $ra, not its save)
    f["leaf"] = int(calls == 0)
    bad = sorted(r for r in written if r not in saved or r not in restored)
    f["writes_saved_unsaved"] = int(bool(bad))
    f["calls_without_ra_save"] = int(calls > 0 and RA not in saved)
    return f, bad


JR_TABLES = {}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--elf", default="profiles/p3p/game/eboot.elf")
    ap.add_argument("--functions", default="experiments/p3p-analysis/p3p_report_function_seeds.csv")
    ap.add_argument("--json", help="write per-function results here")
    a = ap.parse_args()
    image, text = load_image(a.elf)
    seeds = {int(r["address"], 16): r["source"] for r in csv.DictReader(open(a.functions))}
    JR_TABLES.update(jump_tables(image, text))
    starts = {s for s, src in seeds.items() if src in ("direct_jal_target", "elf_entry") and text[0] <= s < text[1]}
    covered, functions = set(), {}
    for s in sorted(starts):
        functions[s] = reach(image, text, s, starts, JR_TABLES)
        covered |= functions[s]
    # Listed code pointers no function reaches start functions of their own
    # (callbacks, vtable entries); the rest are blocks of a function or data.
    pointers = sorted(s for s, src in seeds.items() if s not in starts)
    outside = sum(not text[0] <= s < text[1] for s in pointers)
    for s in pointers:
        if text[0] <= s < text[1] and s not in covered:
            starts.add(s)
            functions[s] = reach(image, text, s, starts, JR_TABLES)
            covered |= functions[s]
    print(f".text 0x{text[0]:08X}-0x{text[1]:08X} ({(text[1] - text[0]) // 4} words); jump tables {len(JR_TABLES)}")
    print(f"function list {len(seeds)}: {len(functions)} functions, {len(seeds) - len(functions) - outside} listed "
          f"entries are blocks of another function, {outside} point outside .text")
    rows, total, weight = [], collections.Counter(), collections.Counter()
    for s in sorted(functions):
        f, bad = analyse(image, functions[s], s)
        n = f["instructions"]
        conformant = not (f["writes_saved_unsaved"] or f["calls_without_ra_save"] or f["sp_other_write"] or f["reads_ra"])
        flags = {"leaf": f["leaf"], "conformant": conformant, "writes_saved_unsaved": f["writes_saved_unsaved"],
                 "calls_without_ra_save": f["calls_without_ra_save"], "sp_other_write": f["sp_other_write"] > 0,
                 "reads_ra": f["reads_ra"] > 0, "jr_other": f["jr_other"] > 0, "jr_unknown": f["jr_unknown"] > 0}
        for k, v in flags.items():
            total[k] += bool(v)
            weight[k] += n * bool(v)
        total["instructions"] += n
        rows.append({"address": f"0x{s:08X}", "source": seeds.get(s, "?"), "instructions": n, "frame": f["frame"],
                     "unsaved_written": bad, **{k: bool(v) for k, v in flags.items()}})
    n, ins = len(functions), total["instructions"]
    print(f"functions {n}, instructions {ins} ({100 * ins * 4 / (text[1] - text[0]):.1f} % of .text reached)")
    labels = [("leaf", "leaf (no jal/jalr/bltzal)"),
              ("conformant", "o32-conformant (all four checks below pass)"),
              ("writes_saved_unsaved", "writes s0-s7/fp without saving and restoring it"),
              ("calls_without_ra_save", "calls out without saving $ra on the stack"),
              ("sp_other_write", "writes $sp other than addiu $sp,$sp,imm"),
              ("reads_ra", "reads $ra as data"),
              ("jr_other", "jr on a register other than $ra"),
              ("jr_unknown", "... of those, not a recognized jump table")]
    for key, label in labels:
        print(f"  {label:50} {total[key]:6} ({100 * total[key] / n:5.1f} % of functions, {100 * weight[key] / ins:5.1f} % of instructions)")
    if a.json:
        json.dump(rows, open(a.json, "w"), indent=0)


if __name__ == "__main__":
    main()

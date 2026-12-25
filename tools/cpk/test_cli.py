#!/usr/bin/env python3
"""Synthetic, game-independent end-to-end fixtures for p3p-cpk."""
import argparse
import os
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile
import time
import unittest

EXE = None
U16, U32, U64, STRING = 2, 4, 6, 10
ROW = 0x50
DEFAULT = 0x30


def utf_table(columns, rows):
    """columns: (name, kind, storage[, default]); rows: value per ROW column."""
    strings = bytearray(b"<NULL>\0")

    def text(value):
        offset = len(strings)
        strings.extend(value.encode("latin-1") + b"\0")
        return offset

    def packed(kind, value):
        if kind == STRING:
            return struct.pack(">I", text(value))
        return struct.pack({U16: ">H", U32: ">I", U64: ">Q"}[kind], value)

    schema = bytearray()
    row_columns = []
    for column in columns:
        name, kind, storage = column[:3]
        schema.append(storage | kind)
        schema += struct.pack(">I", text(name))
        if storage == DEFAULT:
            schema += packed(kind, column[3])
        else:
            row_columns.append(kind)
    data = b"".join(packed(kind, value) for row in rows for kind, value in zip(row_columns, row))
    row_size = len(data) // len(rows) if rows else 0
    rows_offset = 0x20 + len(schema)
    strings_offset = rows_offset + len(data)
    size = strings_offset + len(strings)
    header = b"@UTF" + struct.pack(">IHHIIIHHI", size - 8, 1, rows_offset - 8, strings_offset - 8, size - 8, 0, len(columns), row_size, len(rows))
    return header + bytes(schema) + data + bytes(strings)


def chunk(magic, table):
    return magic + b"\xFF\0\0\0" + struct.pack("<Q", len(table)) + table


def mask(table):
    out = bytearray(table)
    value = 0x5F
    for index, byte in enumerate(out):
        out[index] = byte ^ value
        value = value * 0x15 & 0xFF
    return bytes(out)


def layla(data):
    """CRILAYLA with literals, plus one copy block when the data repeats."""
    prefix, body = data[:0x100], data[0x100:]
    bits = []

    def put(value, width):
        bits.extend((value >> shift) & 1 for shift in range(width - 1, -1, -1))

    position = len(body)
    while position > 0:
        if position >= 8 and position + 3 <= len(body) and body[position - 3:position] == body[position:position + 3]:
            put(1, 1)
            put(0, 13)  # distance 3
            put(0, 2)  # length 3
            position -= 3
        else:
            position -= 1
            put(0, 1)
            put(body[position], 8)
    bits.extend([0] * (-len(bits) % 8))
    stream = bytearray(len(bits) // 8)
    for index, bit in enumerate(bits):
        stream[len(stream) - 1 - index // 8] |= bit << (7 - index % 8)
    return b"CRILAYLA" + struct.pack("<II", len(body), len(stream)) + bytes(stream) + prefix


def cpk(entries, encrypted=False):
    """entries: (dir, name, stored bytes, extract size). Layout: CPK, TOC, content."""
    columns = [("DirName", STRING, ROW), ("FileName", STRING, ROW), ("FileSize", U32, ROW), ("ExtractSize", U32, ROW), ("FileOffset", U64, ROW)]

    def build(content_offset, toc_offset):
        # With the TOC before the content, file offsets count from the TOC.
        position, rows = content_offset - toc_offset, []
        for directory, name, stored, extract in entries:
            rows.append((directory, name, len(stored), extract, position))
            position += len(stored)
        toc = utf_table(columns, rows)
        header = utf_table([("TocOffset", U64, ROW), ("ContentOffset", U64, ROW), ("Files", U32, DEFAULT, len(entries))], [(toc_offset, content_offset)])
        if encrypted:
            toc, header = mask(toc), mask(header)
        return chunk(b"CPK ", header), chunk(b"TOC ", toc)

    head, toc = build(0, 0)
    toc_offset = (len(head) + 0xFF) & ~0xFF
    content_offset = (toc_offset + len(toc) + 0xFF) & ~0xFF
    head, toc = build(content_offset, toc_offset)
    image = bytearray(content_offset)
    image[:len(head)] = head
    image[toc_offset:toc_offset + len(toc)] = toc
    return bytes(image) + b"".join(entry[2] for entry in entries)


def iso_record(name, sector, size, directory):
    body = bytearray(33 + len(name) + (len(name) + 1) % 2)
    body[0] = len(body)
    body[2:10] = struct.pack("<I", sector) + struct.pack(">I", sector)
    body[10:18] = struct.pack("<I", size) + struct.pack(">I", size)
    body[25] = 2 if directory else 0
    body[32] = len(name)
    body[33:33 + len(name)] = name
    return bytes(body)


def iso(cpk_bytes):
    """Image with /PSP_GAME/GAME.CPK;1."""
    sector = 2048
    root, game, data = 18, 19, 20
    image = bytearray(data * sector + cpk_bytes.__len__())
    descriptor = bytearray(sector)
    descriptor[0] = 1
    descriptor[1:6] = b"CD001"
    descriptor[156:156 + 34] = iso_record(b"\0", root, sector, True)
    image[16 * sector:17 * sector] = descriptor
    root_dir = iso_record(b"\0", root, sector, True) + iso_record(b"\1", root, sector, True) + iso_record(b"PSP_GAME", game, sector, True)
    game_dir = iso_record(b"\0", game, sector, True) + iso_record(b"\1", root, sector, True) + iso_record(b"GAME.CPK;1", data, len(cpk_bytes), False)
    image[root * sector:root * sector + len(root_dir)] = root_dir
    image[game * sector:game * sector + len(game_dir)] = game_dir
    image[data * sector:] = cpk_bytes
    return bytes(image)


def fnv(data):
    value = 0xCBF29CE484222325
    for byte in data:
        value = ((value ^ byte) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return value


def varint(value):
    out = [value & 0x7F]
    value >>= 7
    while value:
        out.insert(0, 0x80 | (value & 0x7F))
        value >>= 7
    return bytes(out)


def adler32(data):
    a, b = 1, 0
    for byte in data:
        a = (a + byte) % 65521
        b = (b + a) % 65521
    return b << 16 | a


def vcdiff_window(source_size, target, data, instructions, addresses, checksum=None):
    body = varint(len(target)) + b"\0" + varint(len(data)) + varint(len(instructions)) + varint(len(addresses))
    body += struct.pack(">I", adler32(target) if checksum is None else checksum) + data + instructions + addresses
    return bytes([1 | 4]) + varint(source_size) + varint(0) + varint(len(body)) + body


def vcdiff(*windows, header=4):
    app = b"new//old/"
    return b"\xD6\xC3\xC4\0" + bytes([header]) + varint(len(app)) + app + b"".join(windows)


def run(*args):
    # Names are printed as stored, and damaged ones are not valid text.
    return subprocess.run([EXE, *map(str, args)], capture_output=True, encoding="utf-8", errors="replace")


PLAIN = bytes(range(256)) * 3
ORIGINAL = bytes(random.Random(1).randrange(256) for _ in range(0x100)) + b"abcabcabcabc" * 40
COMPRESSED = layla(ORIGINAL)
ENTRIES = [("data/a", "plain.bin", PLAIN, len(PLAIN)), ("data/b", "packed.bin", COMPRESSED, len(ORIGINAL)), ("", "root.txt", b"hello", 5), ("data/a", "empty.bin", b"", 0)]


class Cli(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.dir = Path(self.temp.name)
        self.cpk = self.dir / "mod.cpk"
        self.cpk.write_bytes(cpk(ENTRIES))

    def assert_clean_error(self, result):
        self.assertEqual(result.returncode, 2, (result.returncode, result.stdout, result.stderr))
        self.assertTrue(result.stderr.startswith("p3p-cpk: "), result.stderr)

    def test_list_loose(self):
        result = run("list", self.cpk)
        self.assertEqual(result.returncode, 0, result.stderr)
        lines = result.stdout.splitlines()
        self.assertEqual(len(lines), 4)
        self.assertRegex(lines[0], r"^data/a/plain\.bin offset=0x[0-9A-F]+ size=0x300 extract=0x300 compressed=0$")
        self.assertRegex(lines[1], rf"^data/b/packed\.bin .* extract=0x{len(ORIGINAL):X} compressed=1$")
        self.assertTrue(lines[2].startswith("/root.txt "))

    def test_list_reads_no_file_data(self):
        data = bytearray(self.cpk.read_bytes())
        first = int(run("list", self.cpk, "plain").stdout.split("offset=0x")[1].split()[0], 16)
        data[first:] = bytes([0xEE]) * (len(data) - first)
        self.cpk.write_bytes(data)
        self.assertEqual(sum("compressed=1" in line for line in run("list", self.cpk).stdout.splitlines()), 1)

    def many_files(self):
        path = self.dir / "many.cpk"
        path.write_bytes(cpk([("some/long/directory/name", f"file_{index:05}.bin", b"x", 1) for index in range(3000)]))
        return path

    def test_output_larger_than_a_pipe_buffer(self):
        result = run("list", self.many_files())
        self.assertEqual(result.returncode, 0, result.stderr[-400:])
        self.assertEqual(len(result.stdout.splitlines()), 3000)

    @unittest.skipUnless(os.name == "nt", "Windows pipes")
    def test_output_to_a_full_asynchronous_pipe(self):
        # Git Bash gives programs pipes like this one; the pipes of subprocess are synchronous.
        import ctypes
        from ctypes import wintypes
        import msvcrt

        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.CreateNamedPipeW.restype = wintypes.HANDLE
        kernel32.CreateFileW.restype = wintypes.HANDLE
        name = rf"\\.\pipe\p3p-cpk-test-{os.getpid()}"
        inbound, overlapped, generic_write, open_existing = 1, 0x40000000, 0x40000000, 3
        server = kernel32.CreateNamedPipeW(name, inbound, 0, 1, 4096, 4096, 0, None)
        client = kernel32.CreateFileW(name, generic_write, 0, None, open_existing, overlapped, None)
        self.assertNotIn(wintypes.HANDLE(-1).value, (server, client))
        descriptor = msvcrt.open_osfhandle(client, 0)
        process = subprocess.Popen([EXE, "list", self.many_files()], stdout=descriptor, stderr=subprocess.PIPE, text=True)
        os.close(descriptor)
        received = bytearray()
        chunk_buffer = ctypes.create_string_buffer(65536)
        count = wintypes.DWORD()
        while kernel32.ReadFile(wintypes.HANDLE(server), chunk_buffer, len(chunk_buffer), ctypes.byref(count), None):
            received += chunk_buffer.raw[:count.value]
        kernel32.CloseHandle(wintypes.HANDLE(server))
        stderr = process.communicate()[1]
        self.assertEqual(process.returncode, 0, stderr[-400:])
        self.assertEqual(received.count(b"\n"), 3000)

    def test_filter_spans_directory_and_name(self):
        self.assertEqual(len(run("list", self.cpk, "A/PLAIN").stdout.splitlines()), 1)
        self.assertEqual(run("list", self.cpk, "missing").stdout, "")

    def test_extract_loose(self):
        out = self.dir / "out"
        result = run("extract", self.cpk, out)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((out / "data/a/plain.bin").read_bytes(), PLAIN)
        self.assertEqual((out / "data/b/packed.bin").read_bytes(), ORIGINAL)
        self.assertEqual((out / "root.txt").read_bytes(), b"hello")
        self.assertEqual((out / "data/a/empty.bin").read_bytes(), b"")

    def test_extract_refuses_names_that_land_on_one_file(self):
        # #127: the second file overwrote the first on Windows; data/x then data/x/y
        # failed halfway. Nothing is written now.
        cases = {
            "case": [("data", "A.bin", b"upper", 5), ("data", "a.bin", b"lower", 5)],
            "percent": [("", "%83.bin", b"ascii", 5), ("", "\x83.bin", b"sjis", 4)],
            "folder": [("data", "x", b"file", 4), ("data/x", "y", b"inner", 5)],
        }
        for name, entries in cases.items():
            with self.subTest(name):
                archive = self.diff_fixture(entries, f"{name}.cpk")
                out = self.dir / f"out_{name}"
                result = run("extract", archive, out)
                self.assert_clean_error(result)
                self.assertIn("PathCollision", result.stderr)
                self.assertIn("collision ", result.stdout)
                self.assertFalse(out.exists(), "nothing is written")

    def test_toc_of_empty_rows_is_refused(self):
        # #127: rows of 0 bytes passed the size check; 134 M of them took 35 s.
        columns = [("DirName", STRING, DEFAULT, "d"), ("FileName", STRING, DEFAULT, "f"),
                   ("FileSize", U32, DEFAULT, 0), ("FileOffset", U64, DEFAULT, 0)]
        toc = bytearray(utf_table(columns, [()]))
        toc[0x1C:0x20] = struct.pack(">I", 0xFFFFFFFF)
        header = utf_table([("TocOffset", U64, ROW), ("ContentOffset", U64, ROW), ("Files", U32, DEFAULT, 1)], [(0x800, 0x800)])
        image = bytearray(0x800)
        head = chunk(b"CPK ", header)
        image[:len(head)] = head
        self.cpk.write_bytes(bytes(image) + chunk(b"TOC ", bytes(toc)))
        start = time.monotonic()
        self.assert_clean_error(run("list", self.cpk))
        self.assertLess(time.monotonic() - start, 10)

    def test_extract_filtered(self):
        out = self.dir / "out"
        self.assertEqual(run("extract", self.cpk, "packed", out).returncode, 0)
        self.assertEqual([p.name for p in out.rglob("*") if p.is_file()], ["packed.bin"])

    def test_masked_tables(self):
        path = self.dir / "masked.cpk"
        path.write_bytes(cpk(ENTRIES, encrypted=True))
        self.assertEqual(run("list", path).stdout, run("list", self.cpk).stdout)

    def test_cpk_inside_iso(self):
        image = self.dir / "game.iso"
        image.write_bytes(iso(cpk(ENTRIES)))
        result = run("list", image, "/psp_game/game.cpk", "packed")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, run("list", self.cpk, "packed").stdout)
        out = self.dir / "out"
        self.assertEqual(run("extract", image, "/PSP_GAME/GAME.CPK", out).returncode, 0)
        self.assertEqual((out / "data/b/packed.bin").read_bytes(), ORIGINAL)
        self.assert_clean_error(run("list", image, "/PSP_GAME/NOPE.CPK"))
        self.assert_clean_error(run("list", image, "/PSP_GAME"))
        self.assert_clean_error(run("list", image))

    def test_traversal_writes_nothing(self):
        for directory, name in [("..", "evil"), ("a/../..", "evil"), ("/abs", "evil"), ("C:", "evil"), ("a\\..\\..", "evil"), ("", "../evil"), ("", "NUL")]:
            with self.subTest(directory=directory, name=name):
                path = self.dir / "bad.cpk"
                path.write_bytes(cpk([("safe", "first.bin", b"x", 1), (directory, name, b"y", 1)]))
                out = self.dir / "sandbox" / "out"
                self.assert_clean_error(run("extract", path, out))
                self.assertFalse((self.dir / "sandbox").exists())
                self.assertFalse((self.dir / "evil").exists())

    def test_truncated_input_is_an_error(self):
        data = self.cpk.read_bytes()
        path = self.dir / "cut.cpk"
        for size in list(range(4, 0x60, 7)) + [len(data) // 2, len(data) - 1]:
            with self.subTest(size=size):
                path.write_bytes(data[:size])
                self.assert_clean_error(run("list", path))

    def test_mutated_input_never_crashes(self):
        data = self.cpk.read_bytes()
        rng = random.Random(65)
        path = self.dir / "mutated.cpk"
        out = self.dir / "out"
        for round_number in range(250):
            mutated = bytearray(data)
            for _ in range(rng.randrange(1, 9)):
                mutated[rng.randrange(4, len(mutated))] = rng.choice((0, 1, 0x7F, 0x80, 0xFF, rng.randrange(256)))
            path.write_bytes(mutated)
            for args in (("list", path), ("extract", path, out)):
                result = run(*args)
                self.assertIn(result.returncode, (0, 2), (round_number, args[0], result.stderr[-400:]))

    def test_corrupt_stream_is_an_error(self):
        stream = bytearray(COMPRESSED)
        stream[12:16] = struct.pack("<I", 0x7FFFFFF0)
        path = self.dir / "stream.cpk"
        path.write_bytes(cpk([("d", "f.bin", bytes(stream), 1)]))
        self.assert_clean_error(run("extract", path, self.dir / "out"))

    def test_garbage_and_usage(self):
        garbage = self.dir / "garbage.bin"
        garbage.write_bytes(b"\xAB" * 40000)
        self.assert_clean_error(run("list", garbage, "/x.cpk"))
        self.assert_clean_error(run("list"))
        self.assert_clean_error(run("nope"))
        self.assert_clean_error(run("list", self.dir / "missing.cpk"))
        self.assert_clean_error(run("list", self.cpk, "a", "b"))
        self.assertEqual(run("--help").returncode, 0)
        self.assertIn("0.1.0", run("--version").stdout)

    def diff_fixture(self, entries, name="mod.cpk"):
        path = self.dir / name
        path.write_bytes(cpk(entries))
        return path

    def test_diff_kinds(self):
        base = self.diff_fixture(ENTRIES, "base.cpk")
        changed = PLAIN[:-1] + b"X"
        mod = self.diff_fixture([
            ("data/a", "plain.bin", changed, len(changed)),  # same size, other bytes
            ("data/a", "root2.txt", b"new", 3),
            ("", "root.txt", b"hello!", 6),  # size differs: no need to read
            ("data/b", "packed.bin", ORIGINAL, len(ORIGINAL)),  # stored copy of a compressed file
        ])
        result = run("diff", mod, base)
        self.assertEqual(result.returncode, 1, result.stderr)
        lines = result.stdout.splitlines()
        self.assertEqual(lines[0], "changed data/a/plain.bin extract=0x300 -> 0x300")
        self.assertEqual(lines[1], "added data/a/root2.txt extract=0x3")
        self.assertEqual(lines[2], "changed /root.txt extract=0x5 -> 0x6")
        self.assertEqual(lines[3], "same data/b/packed.bin")
        self.assertEqual(lines[4], "mod files=4 added=1 in_container=0 changed=2 same=1 case_differs=0 base files=4")

    def mod_directory(self, files):
        root = self.dir / "bind"
        for path, data in files.items():
            (root / path).parent.mkdir(parents=True, exist_ok=True)
            (root / path).write_bytes(data)
        return root

    def test_diff_directory(self):
        base = self.diff_fixture(ENTRIES, "base.cpk")
        root = self.mod_directory({
            "data/a/plain.bin": PLAIN,
            "data/b/packed.bin": COMPRESSED,  # a compressed loose file is compared by content
            "root.txt": b"HELLO",
            "data/a/plain/inner/tex.tmx": b"inside plain.bin",
            "data/new/file.bin": b"new",
        })
        result = run("diff", root, base)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(result.stdout.splitlines(), [
            "same data/a/plain.bin",
            "in-container data/a/plain/inner/tex.tmx container=data/a/plain.bin",
            "same data/b/packed.bin",
            f"added data/new/file.bin extract=0x3",
            "changed /root.txt extract=0x5 -> 0x5",
            "mod files=5 added=1 in_container=1 changed=1 same=2 case_differs=0 base files=4",
        ])

    def test_diff_directory_without_changes(self):
        base = self.diff_fixture(ENTRIES, "base.cpk")
        result = run("diff", self.mod_directory({"data/a/plain.bin": PLAIN}), base)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_diff_empty_directory(self):
        base = self.diff_fixture(ENTRIES, "base.cpk")
        (self.dir / "empty").mkdir()
        result = run("diff", self.dir / "empty", base)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("mod files=0", result.stdout)

    def test_diff_in_container_from_a_cpk_counts_as_a_difference(self):
        base = self.diff_fixture(ENTRIES, "base.cpk")
        mod = self.diff_fixture([("DATA/A/PLAIN", "x.bin", b"x", 1)])
        result = run("diff", mod, base)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn("in-container DATA/A/PLAIN/x.bin container=data/a/plain.bin", result.stdout)

    def test_diff_nothing_changed(self):
        base = self.diff_fixture(ENTRIES, "base.cpk")
        mod = self.diff_fixture([("data/b", "packed.bin", COMPRESSED, len(ORIGINAL))])
        result = run("diff", mod, base)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_diff_case_is_marked(self):
        base = self.diff_fixture(ENTRIES, "base.cpk")
        mod = self.diff_fixture([("DATA/a", "PLAIN.bin", PLAIN, len(PLAIN))])
        result = run("diff", mod, base)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("same DATA/a/PLAIN.bin case-differs", result.stdout)
        self.assertIn("case_differs=1", result.stdout)

    def test_diff_against_an_image_with_several_archives(self):
        image = self.dir / "game.iso"
        image.write_bytes(iso(cpk(ENTRIES)))
        mod = self.diff_fixture([("data/a", "plain.bin", PLAIN, len(PLAIN))])
        result = run("diff", mod, image, "/PSP_GAME/GAME.CPK", "/PSP_GAME/GAME.CPK")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("base files=4", result.stdout)

    def test_diff_usage(self):
        base = self.diff_fixture(ENTRIES, "base.cpk")
        image = self.dir / "game.iso"
        image.write_bytes(iso(cpk(ENTRIES)))
        self.assert_clean_error(run("diff", base))
        self.assert_clean_error(run("diff", image, base))
        self.assert_clean_error(run("diff", base, base, "/x"))
        self.assert_clean_error(run("diff", base, image))
        self.assert_clean_error(run("diff", base, image, "/PSP_GAME/NOPE.CPK"))

    def test_diff_mutated_mod_never_crashes(self):
        base = self.diff_fixture(ENTRIES, "base.cpk")
        data = cpk(ENTRIES)
        rng = random.Random(66)
        path = self.dir / "mutated.cpk"
        for round_number in range(150):
            mutated = bytearray(data)
            for _ in range(rng.randrange(1, 9)):
                mutated[rng.randrange(4, len(mutated))] = rng.choice((0, 1, 0x7F, 0x80, 0xFF, rng.randrange(256)))
            path.write_bytes(mutated)
            result = run("diff", path, base)
            self.assertIn(result.returncode, (0, 1, 2), (round_number, result.stderr[-400:]))

    def patch_fixture(self):
        source = b"0123456789"
        # ADD "ab" (size in the opcode), COPY 4 from address 2 (mode 0, size 4),
        # RUN 3 of "z", ADD+COPY pair: ADD "!" then COPY 4 from HERE-5, overlapping the output.
        target = b"ab" + b"2345" + b"zzz" + b"!"
        target += (bytes(source) + target)[len(source) + len(target) - 5:][:4]
        instructions = bytes([3, 19 + 1, 0, 3, 163])
        data = b"ab" + b"z" + b"!"
        addresses = varint(2) + varint(0)
        return source, target, data, instructions, addresses

    def test_patch(self):
        source, target, data, instructions, addresses = self.patch_fixture()
        # The pair uses mode 0 here: an absolute address in source + target.
        addresses = varint(2) + varint(len(source) + 5)
        target = b"ab2345zzz!" + (source + b"ab2345zzz!")[len(source) + 5:][:4]
        (self.dir / "source").write_bytes(source)
        (self.dir / "patch").write_bytes(vcdiff(vcdiff_window(len(source), target, data, instructions, addresses)))
        result = run("patch", self.dir / "source", self.dir / "patch", self.dir / "out")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.dir / "out").read_bytes(), target)
        self.assertIn("1 windows", result.stdout)

    def test_patch_refuses_bad_input(self):
        source, target, data, instructions, addresses = self.patch_fixture()
        addresses = varint(2) + varint(len(source) + 5)
        target = b"ab2345zzz!" + (source + b"ab2345zzz!")[len(source) + 5:][:4]
        window = vcdiff_window(len(source), target, data, instructions, addresses)
        (self.dir / "source").write_bytes(source)
        good = vcdiff(window)
        cases = {
            "checksum": vcdiff(vcdiff_window(len(source), target, data, instructions, addresses, checksum=1)),
            "secondary": vcdiff(window, header=5),
            "not vcdiff": b"nope" + good[4:],
            "truncated": good[:-3],
            "address past here": vcdiff(vcdiff_window(len(source), target, data, instructions, varint(2) + varint(500))),
            "segment past source": vcdiff(vcdiff_window(len(source) + 1, target, data, instructions, addresses)),
        }
        for name, patch in cases.items():
            with self.subTest(name):
                (self.dir / "patch").write_bytes(patch)
                self.assert_clean_error(run("patch", self.dir / "source", self.dir / "patch", self.dir / "out"))
        self.assert_clean_error(run("patch", self.dir / "source"))

    def test_patch_mutated_never_crashes(self):
        source, target, data, instructions, addresses = self.patch_fixture()
        addresses = varint(2) + varint(len(source) + 5)
        target = b"ab2345zzz!" + (source + b"ab2345zzz!")[len(source) + 5:][:4]
        good = vcdiff(vcdiff_window(len(source), target, data, instructions, addresses))
        (self.dir / "source").write_bytes(source)
        rng = random.Random(81)
        for round_number in range(150):
            mutated = bytearray(good)
            for _ in range(rng.randrange(1, 5)):
                mutated[rng.randrange(4, len(mutated))] = rng.randrange(256)
            (self.dir / "patch").write_bytes(mutated)
            result = run("patch", self.dir / "source", self.dir / "patch", self.dir / "out")
            self.assertIn(result.returncode, (0, 2), (round_number, result.stderr[-400:]))

    def pak_entry(self, name, data):
        padded = data + bytes(-(256 + len(data)) % 64)
        return name.encode().ljust(252, b"\0") + struct.pack("<I", len(data)) + padded

    def bind_fixture(self):
        inner = struct.pack("<I", 2) + b"x.bmd".ljust(32, b"\0") + struct.pack("<I", 2) + b"xx" + b"y.bmd".ljust(32, b"\0") + struct.pack("<I", 2) + b"yy"
        container = self.pak_entry("a.bf", b"first") + self.pak_entry("panel.bin", inner) + bytes(256)
        base = self.diff_fixture([("data", "pack.bin", container, len(container)), ("data", "plain.bin", b"old", 3), ("data", "image.spr", b"\1\0\0\0not a pak", 12)], "base.cpk")
        return base, container

    def test_bind(self):
        base, container = self.bind_fixture()
        root = self.mod_directory({
            "data/plain.bin": b"new",
            "data/pack/a.bf": b"first, translated",
            "data/pack/panel/y.bmd": b"yy translated",
            "Package.xml": b"<x/>",
        })
        out = self.dir / "out"
        result = run("bind", out, root, base)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("bind files=1 containers=1 unresolved=0", result.stdout)
        self.assertEqual((out / "data/plain.bin").read_bytes(), b"new")
        built = (out / "data/pack.bin").read_bytes()
        self.assertIn(b"first, translated", built)
        self.assertIn(b"yy translated", built)
        self.assertIn(b"xx", built)
        self.assertEqual(sorted(p.name for p in out.rglob("*") if p.is_file()), ["pack.bin", "plain.bin"])

    def test_bind_puts_a_second_mod_on_top(self):
        base, _ = self.bind_fixture()
        out = self.dir / "out"
        for number, files in enumerate((
            {"data/plain.bin": b"one", "data/pack/a.bf": b"a, one", "data/pack/panel/x.bmd": b"x, one"},
            {"data/plain.bin": b"two", "data/pack/panel/x.bmd": b"x, two", "data/pack/panel/y.bmd": b"y, two"},
        )):
            root = self.dir / f"mod{number}"
            for name, data in files.items():
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                (root / name).write_bytes(data)
            self.assertEqual(run("bind", out, root, base).returncode, 0)
        self.assertEqual((out / "data/plain.bin").read_bytes(), b"two")
        built = (out / "data/pack.bin").read_bytes()
        for wanted, count in ((b"a, one", 1), (b"x, two", 1), (b"y, two", 1), (b"x, one", 0)):
            self.assertEqual(built.count(wanted), count, wanted)

    def test_bind_with_the_same_data_rebuilds_the_same_container(self):
        base, container = self.bind_fixture()
        root = self.mod_directory({"data/pack/a.bf": b"first", "data/pack/panel/x.bmd": b"xx"})
        out = self.dir / "out"
        self.assertEqual(run("bind", out, root, base).returncode, 0)
        self.assertEqual((out / "data/pack.bin").read_bytes(), container)

    def test_bind_keeps_padding_that_is_not_zero(self):
        container = bytearray(self.pak_entry("a.bf", b"first") + self.pak_entry("b.bf", b"second"))
        container[256 + 5:320] = b"\xAB" * (320 - 256 - 5)
        base = self.diff_fixture([("data", "pack.bin", bytes(container), len(container))], "base.cpk")
        out = self.dir / "out"
        self.assertEqual(run("bind", out, self.mod_directory({"data/pack/a.bf": b"FIRST"}), base).returncode, 0)
        container[256:261] = b"FIRST"
        self.assertEqual((out / "data/pack.bin").read_bytes(), bytes(container))

    def test_bind_finds_the_file_among_containers_of_the_same_name(self):
        fpc = self.pak_entry("model.gmo", b"model")
        pac = self.pak_entry("script.bf", b"script")
        base = self.diff_fixture([("data", "f021.fpc", fpc, len(fpc)), ("data", "f021.pac", pac, len(pac))], "base.cpk")
        out = self.dir / "out"
        result = run("bind", out, self.mod_directory({"data/f021/script.bf": b"translated"}), base)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(b"translated", (out / "data/f021.pac").read_bytes())
        self.assertFalse((out / "data/f021.fpc").exists())

    def test_bind_names_what_it_cannot_put_in(self):
        base, _ = self.bind_fixture()
        root = self.mod_directory({"data/image/a.tmx": b"tmx", "data/pack/missing.bf": b"x"})
        result = run("bind", self.dir / "out", root, base)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn("unresolved data/image/a.tmx container=data/image.spr", result.stdout)
        self.assertIn("unresolved data/pack/missing.bf container=data/pack.bin", result.stdout)
        self.assertIn("unresolved=2", result.stdout)

    def test_bind_writes_files_new_to_the_game(self):
        # #127: files the base archives do not have were dropped without a word.
        base, _ = self.bind_fixture()
        root = self.mod_directory({
            "data/plain.bin": b"new",
            "data/fonts/extra.fnt": b"new font",
            "Package.xml": b"<x/>",
            "Preview.png": b"png",
        })
        out = self.dir / "out"
        result = run("bind", out, root, base)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("bind files=1 containers=0 unresolved=0 added=1 ignored=2", result.stdout)
        self.assertIn("ignored Package.xml", result.stdout)
        self.assertEqual((out / "data/fonts/extra.fnt").read_bytes(), b"new font")
        self.assertEqual(sorted(p.name for p in out.rglob("*") if p.is_file()), ["extra.fnt", "plain.bin"])

    def test_bind_of_a_mod_cpk_writes_its_new_files(self):
        base, _ = self.bind_fixture()
        mod = self.diff_fixture([("", "readme.txt", b"top", 3), ("data/new", "a.bin", b"aa", 2)])
        out = self.dir / "out"
        result = run("bind", out, mod, base)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("added=2 ignored=0", result.stdout)
        self.assertEqual((out / "readme.txt").read_bytes(), b"top")
        self.assertEqual((out / "data/new/a.bin").read_bytes(), b"aa")

    def test_bind_mutated_container_never_crashes(self):
        _, container = self.bind_fixture()
        root = self.mod_directory({"data/pack/panel/y.bmd": b"new"})
        rng = random.Random(84)
        for round_number in range(150):
            mutated = bytearray(container)
            for _ in range(rng.randrange(1, 6)):
                mutated[rng.randrange(len(mutated))] = rng.choice((0, 0x7F, 0x80, 0xFF, rng.randrange(256)))
            base = self.diff_fixture([("data", "pack.bin", bytes(mutated), len(mutated))], "base.cpk")
            result = run("bind", self.dir / "out", root, base)
            self.assertIn(result.returncode, (0, 1, 2), (round_number, result.stderr[-400:]))

    def trace(self, rows):
        path = self.dir / "trace.csv"
        path.write_text("path,offset,size,fnv1a64,time_us\n" + "".join(f"{p},{o},{s},0x{h:016X},0\n" for p, o, s, h in rows))
        return path

    def check_fixture(self):
        image = self.dir / "game.iso"
        data = cpk(ENTRIES)
        image.write_bytes(iso(data))
        first = int(run("list", self.cpk, "plain").stdout.split("offset=0x")[1].split()[0], 16)
        return image, data, first

    def test_check_trace_pass(self):
        image, data, first = self.check_fixture()
        path = "disc0:/PSP_GAME/GAME.CPK"
        trace = self.trace([
            (path, 0, 16, fnv(data[:16])),
            (path, first + 8, 100, fnv(data[first + 8:first + 108])),
            ("disc0:/PSP_GAME/OTHER.BIN", 0, 4, 0),
        ])
        result = run("check-trace", image, trace)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("cpk reads=2 header/toc=1 file_matched=1 mismatched=0 unclassified=0 non_cpk=1", result.stdout)
        self.assertIn("read 1x data/a/plain.bin", result.stdout)

    def test_check_trace_mismatch_and_unclassified(self):
        image, data, first = self.check_fixture()
        path = "disc0:/PSP_GAME/GAME.CPK"
        trace = self.trace([(path, first, 16, 1), (path, first - 4, 16, 1)])
        result = run("check-trace", image, trace)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("MISMATCH data/a/plain.bin", result.stdout)
        self.assertIn("UNCLASSIFIED", result.stdout)
        self.assertIn("file_matched=0 mismatched=1 unclassified=1", result.stdout)

    def test_check_trace_host_map(self):
        image, data, first = self.check_fixture()
        trace = self.trace([("ms0:/PSP/P3P/mod.cpk", first, 16, fnv(data[first:first + 16]))])
        result = run("check-trace", image, trace, f"ms0:/PSP/P3P={self.dir}")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("file_matched=1", result.stdout)

    def test_check_trace_bad_line(self):
        image, _, _ = self.check_fixture()
        path = self.dir / "trace.csv"
        path.write_text("path,offset,size,fnv1a64,time_us\ndisc0:/a.cpk,zero,1,0x0,0\n")
        self.assert_clean_error(run("check-trace", image, path))


def main():
    global EXE
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True)
    args, rest = parser.parse_known_args()
    EXE = os.fspath(Path(args.exe).resolve())
    unittest.main(argv=[sys.argv[0], *rest], verbosity=1)


if __name__ == "__main__":
    main()

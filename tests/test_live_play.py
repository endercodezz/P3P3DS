#!/usr/bin/env python3
"""tools/live_play.py against a simulated app that follows platform/3ds/main.cpp's live protocol."""
import io
import json
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import live_play  # noqa: E402

FAKE_APP = r'''
import struct, sys, time
from pathlib import Path
live = Path("user/sdmc/p3p3ds/autotest/live")
def state(seq, vblank, error=""):
    row = bytes([1, 2, 3, 4, 5, 6]) + b"\0\0"  # two BGR pixels
    head = b"BM" + struct.pack("<III", 54 + 16, 0, 54) + struct.pack("<IiiHHIIiiII", 40, 2, 2, 1, 24, 0, 16, 0, 0, 0, 0)
    (live / "frame.bmp").write_bytes(head + row + bytes(8))
    text = f"seq {seq}\nvblank {vblank}\nbattle 0\nframe 1\nmarks seg0@0/0\n" + (f"error {error}\n" if error else "")
    (live / "state.txt").write_text(text)          # seen half written: no "end" yet
    time.sleep(0.05)
    (live / "state.txt").write_text(text + "end\n")
seq, vblank = 0, 31
state(seq, vblank)
deadline = time.time() + 60
while time.time() < deadline:
    command = live / f"cmd_{seq + 1}.txt"
    if not command.exists():
        time.sleep(0.01)
        continue
    text, seq = command.read_text(), seq + 1
    if text.startswith("@stop"):
        Path("user/sdmc/p3p3ds/report.txt").write_text("status : stopped\n")
        break
    if "BAD" in text:
        state(seq, vblank, "unknown button")
        continue
    vblank += max([int(l.split()[0]) for l in text.splitlines() if l[0].isdigit()] or [0]) + 31
    state(seq, vblank)
time.sleep(60)
'''


class StepText(unittest.TestCase):
    def test_taps_and_waits(self):
        self.assertEqual(live_play.step_text("cross"), "@idle 0 align 1\n0 CROSS 6\n36 -\n")
        self.assertEqual(live_play.step_text("L+UP", 4, 10, 120, 2), "@idle 120 align 1\n0 L+UP 4\n14 L+UP 4\n")
        self.assertEqual(live_play.step_text("-", wait=600), "@idle 0 align 1\n570 -\n")

    def test_rejects_bad_input(self):
        for args in (("JUMP",), ("CROSS", 0), ("CROSS", 6, -1), ("CROSS", 6, 1, 0, 0)):
            with self.assertRaises(live_play.LiveError):
                live_play.step_text(*args)

    def test_unfinished_state(self):
        self.assertIsNone(live_play.parse_state(""))
        self.assertIsNone(live_play.parse_state("seq 1\nvblank 5\n"))
        self.assertEqual(live_play.parse_state("seq 1\nmarks btl@9\nend\n")["marks"], "btl@9")


class LiveSession(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.dir = Path(folder.name)
        self.sd = self.dir / "azahar/user/sdmc/p3p3ds"
        (self.sd / "autotest").mkdir(parents=True)
        (self.sd / "autotest/input.txt").write_text("mine")
        self.exe = self.dir / "azahar/azahar.exe"
        self.exe.write_bytes(b"")
        self.app = self.dir / "app.3dsx"
        self.app.write_bytes(b"")
        self.session = live_play.Session(self.dir / "work")
        popen = subprocess.Popen
        self.process = None
        self.addCleanup(lambda: self.process and self.process.wait())  # after stop below

        def fake_popen(command, **options):
            if command[0] == str(self.exe.resolve()):
                self.process = popen([sys.executable, "-c", FAKE_APP], **options)
                return self.process
            return popen(command, **options)

        for target, name, value in ((live_play.subprocess, "Popen", fake_popen), (live_play, "azahar_running", lambda: False)):
            patch = mock.patch.object(target, name, value)
            patch.start()
            self.addCleanup(patch.stop)
        self.addCleanup(lambda: self.session.file.exists() and self.session.stop())

    def call(self, *messages):
        sink = io.BytesIO()
        live_play.serve(self.session, [json.dumps(m).encode() for m in messages], sink)
        return [json.loads(line) for line in sink.getvalue().splitlines()]

    def tool(self, name, **args):
        reply, = self.call({"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": name, "arguments": args}})
        return reply["result"]

    def test_session_over_mcp(self):
        hello = self.call({"jsonrpc": "2.0", "id": 0, "method": "initialize", "params": {"protocolVersion": "2025-06-18"}},
                          {"jsonrpc": "2.0", "method": "notifications/initialized"},
                          {"jsonrpc": "2.0", "id": 1, "method": "tools/list"})
        self.assertEqual([r["id"] for r in hello], [0, 1])
        self.assertEqual({t["name"] for t in hello[1]["result"]["tools"]}, {"start", "press", "play", "state", "stop"})

        started = self.tool("start", app=str(self.app), azahar=str(self.exe), savedata=1)
        self.assertNotIn("isError", started, started)
        self.assertEqual((self.sd / "autotest/savedata.txt").read_text(), "1")
        self.assertEqual(json.loads(started["content"][0]["text"])["vblank"], 31)
        self.assertEqual(started["content"][1]["mimeType"], "image/png")

        self.assertEqual(json.loads(self.tool("press", buttons="CROSS")["content"][0]["text"])["vblank"], 98)
        self.assertTrue(self.tool("play", text="@idle 0\n0 BAD 4")["isError"])
        self.assertTrue(self.tool("play", text="5 CROSS 4")["isError"])
        self.assertNotIn("isError", self.tool("press", buttons="DOWN", idle=120))
        self.assertTrue(self.tool("start", app=str(self.app), azahar=str(self.exe))["isError"])

        route = self.dir / "route.txt"
        self.assertNotIn("isError", self.tool("stop", save=str(route)))
        # The refused pieces are not in the route.
        self.assertEqual(route.read_bytes().decode(), live_play.step_text("CROSS") + live_play.step_text("DOWN", idle=120))
        self.assertEqual((self.sd / "autotest/input.txt").read_text(), "mine")
        self.assertFalse((self.sd / "autotest/live").exists())
        self.assertFalse(self.session.file.exists())
        self.assertIsNotNone(self.process.wait(10))

    def test_failed_start_restores(self):
        with mock.patch.object(live_play.Session, "_wait", side_effect=live_play.LiveError("no answer")):
            with self.assertRaises(live_play.LiveError):
                self.session.start(str(self.app), str(self.exe))
        self.assertEqual((self.sd / "autotest/input.txt").read_text(), "mine")
        self.assertFalse(self.session.file.exists())

    def test_needs_portable_azahar(self):
        other = self.dir / "other"
        other.mkdir()
        (other / "azahar.exe").write_bytes(b"")
        with self.assertRaises(live_play.LiveError):
            self.session.start(str(self.app), str(other / "azahar.exe"))

    def test_png(self):
        self.session.start(str(self.app), str(self.exe))
        png = self.session.frame()
        self.assertEqual(struct.unpack(">II", png[16:24]), (2, 2))
        length = struct.unpack(">I", png[33:37])[0]
        # The BMP's bottom row comes last, as RGB.
        self.assertEqual(zlib.decompress(png[41:41 + length]), bytes(7) + bytes([0, 3, 2, 1, 6, 5, 4]))


if __name__ == "__main__":
    unittest.main()

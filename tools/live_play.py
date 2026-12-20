#!/usr/bin/env python3
"""Play the 3DS build in Azahar one step at a time and record the route.

The app's autotest live mode (platform/3ds/main.cpp, "Live mode") pauses the
game between commands. Each step presses buttons, lets the game run, pauses it
again and returns the top screen, the vblank and the report marks. The steps
joined in order are an autotest input.txt that replays the session.

Two front ends over the same session, kept in .tmp/live/:
  MCP server (stdio):  python tools/live_play.py mcp
                       off by default; for one session:
                       claude --mcp-config tools/live_play.mcp.json
  command line:        python tools/live_play.py start --app build/3ds/p3p3ds.3dsx
                       python tools/live_play.py press CROSS --wait 60
                       python tools/live_play.py stop --save .tmp/route.txt

Only a portable Azahar is used (a "user" folder beside azahar.exe), so the
player's own profile is never touched: --azahar, P3P3DS_AZAHAR, or
.tmp/repro/azahar/azahar.exe. Its autotest folder is set aside while a session
runs and put back by stop. Standard library only.
"""
from __future__ import annotations

import argparse
import base64
import json
import os
import shutil
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUTTONS = {"SELECT", "START", "UP", "RIGHT", "DOWN", "LEFT", "L", "R", "TRIANGLE", "CIRCLE", "CROSS", "SQUARE"}
# Vblanks the app runs after the last event of a segment (main.cpp: last_time + 30).
SEGMENT_TAIL = 30


class LiveError(RuntimeError):
    pass


def step_text(buttons: str, hold: int = 6, wait: int = 60, idle: int = 0, repeat: int = 1) -> str:
    """One route piece: wait for loads, tap `buttons` `repeat` times, `wait` vblanks after each tap."""
    names = buttons.upper().replace(" ", "")
    if names not in ("", "-") and not set(names.split("+")) <= BUTTONS:
        raise LiveError(f"unknown button in '{buttons}'; use {', '.join(sorted(BUTTONS))}, joined by +")
    if hold < 1 or wait < 0 or idle < 0 or repeat < 1:
        raise LiveError("hold and repeat must be at least 1, wait and idle at least 0")
    # align 1: taps fall on the same game frames whatever the host speed.
    lines, t = [f"@idle {idle} align 1"], 0
    if names not in ("", "-"):
        for _ in range(repeat):
            lines.append(f"{t} {names} {hold}")
            t += hold + wait
    else:
        t = wait * repeat
    if t > SEGMENT_TAIL:
        lines.append(f"{t - SEGMENT_TAIL} -")
    return "\n".join(lines) + "\n"


def parse_state(text: str) -> dict | None:
    """state.txt of the app; None while it is being written."""
    lines = text.splitlines()
    if not lines or lines[-1] != "end":
        return None
    state: dict = {"error": ""}
    for line in lines[:-1]:
        key, _, value = line.partition(" ")
        state[key] = int(value) if key in ("seq", "vblank", "battle", "frame") else value
    return state


def bmp_to_png(data: bytes) -> bytes:
    """The app's 24-bit bottom-up BMP as PNG."""
    if data[:2] != b"BM" or struct.unpack_from("<H", data, 28)[0] != 24:
        raise LiveError("unexpected frame format")
    offset = struct.unpack_from("<I", data, 10)[0]
    width, height = struct.unpack_from("<ii", data, 18)
    row = (width * 3 + 3) & ~3
    if len(data) < offset + row * height:
        raise LiveError("frame is truncated")
    raw = bytearray()
    for y in range(height - 1, -1, -1):
        line = bytearray(data[offset + y * row: offset + y * row + width * 3])
        line[0::3], line[2::3] = line[2::3], line[0::3]
        raw += b"\0" + line

    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b""))


def process_alive(pid: int) -> bool:
    if os.name == "nt":
        out = subprocess.run(["tasklist", "/FI", f"PID eq {pid}", "/FO", "CSV", "/NH"],
                             capture_output=True, text=True, errors="replace").stdout
        return f'"{pid}"' in out
    try:
        if os.waitpid(pid, os.WNOHANG)[0] == pid:  # our own child has ended
            return False
    except ChildProcessError:
        pass
    try:
        os.kill(pid, 0)
        return True
    except OSError:
        return False


def azahar_running() -> bool:
    if os.name == "nt":
        out = subprocess.run(["tasklist", "/FI", "IMAGENAME eq azahar.exe", "/NH"],
                             capture_output=True, text=True, errors="replace").stdout
        return "azahar.exe" in out.lower()
    return subprocess.run(["pgrep", "-x", "azahar"], capture_output=True).returncode == 0


class Session:
    """State in work/session.json, so every command line call can continue it."""

    def __init__(self, work: Path = ROOT / ".tmp/live"):
        self.work = work
        self.file = work / "session.json"

    def load(self) -> dict:
        if not self.file.exists():
            raise LiveError("no session is running; use start")
        return json.loads(self.file.read_text(encoding="utf-8"))

    def start(self, app: str, azahar: str = "", ms0: str = "", savedata: int = 0, timeout: float = 120.0) -> dict:
        if self.file.exists():
            raise LiveError("a session is already open; use stop first")
        exe = Path(azahar or os.environ.get("P3P3DS_AZAHAR", "") or ROOT / ".tmp/repro/azahar/azahar.exe").resolve()
        app_path = Path(app).resolve()
        if not app_path.is_file():
            raise LiveError(f"no such app: {app_path}")
        if not exe.is_file() or not (exe.parent / "user").is_dir():
            raise LiveError("a portable Azahar is needed (a 'user' folder beside azahar.exe): --azahar or P3P3DS_AZAHAR")
        if azahar_running():
            raise LiveError("another Azahar is running; close it first")
        ms0_path = Path(ms0).resolve() if ms0 else None
        if ms0_path and not ms0_path.is_dir():
            raise LiveError(f"no such memory stick folder: {ms0_path}")
        sd = exe.parent / "user/sdmc/p3p3ds"
        autotest, saved = sd / "autotest", sd / "autotest.live-saved"
        if saved.exists():
            raise LiveError(f"{saved} is left from an earlier session; put it back as 'autotest' first")
        self.work.mkdir(parents=True, exist_ok=True)
        had_autotest = autotest.exists()
        if had_autotest:
            autotest.rename(saved)
        session = {"sd": str(sd), "had_autotest": had_autotest, "pid": 0, "seq": 0}
        self.file.write_text(json.dumps(session), encoding="utf-8")
        (self.work / "route.txt").write_bytes(b"")
        try:
            (autotest / "live").mkdir(parents=True)
            (autotest / "savedata.txt").write_text(str(savedata))
            if ms0_path:
                shutil.copytree(ms0_path, autotest / "ms0")
            # Its own process group and no pipes: it outlives a command line call.
            flags = subprocess.CREATE_NEW_PROCESS_GROUP | subprocess.DETACHED_PROCESS if os.name == "nt" else 0
            with open(self.work / "azahar.log", "wb") as log:
                process = subprocess.Popen([str(exe), str(app_path)], cwd=exe.parent, stdin=subprocess.DEVNULL,
                                           stdout=log, stderr=log, creationflags=flags,
                                           start_new_session=os.name != "nt")
            session["pid"] = process.pid
            self.file.write_text(json.dumps(session), encoding="utf-8")
            return self._wait(session, 0, timeout)
        except BaseException:
            self.stop()
            raise

    def _wait(self, session: dict, seq: int, timeout: float) -> dict:
        path = Path(session["sd"]) / "autotest/live/state.txt"
        deadline, next_check = time.monotonic() + timeout, time.monotonic() + 2.0
        while True:
            try:
                state = parse_state(path.read_text(encoding="utf-8", errors="replace"))
            except OSError:
                state = None
            if state and state["seq"] == seq:
                return state
            now = time.monotonic()
            if now > deadline:
                raise LiveError(f"the app did not answer step {seq} within {timeout:.0f} s; use state to look again")
            if now > next_check:
                if not process_alive(session["pid"]):
                    raise LiveError("the emulator is no longer running; use stop, then start")
                next_check = now + 2.0
            time.sleep(0.02)

    def play(self, text: str, timeout: float = 0.0) -> dict:
        """Sends one route piece ("@idle" segments) and waits until the app pauses after it."""
        text = text.replace("\r\n", "\n").strip() + "\n"
        if not text.startswith("@idle"):
            raise LiveError("a route piece must begin with @idle")
        session = self.load()
        self._wait(session, session["seq"], 1.0)  # paused, nothing pending
        live = Path(session["sd"]) / "autotest/live"
        seq = session["seq"] + 1
        (live / "cmd.tmp").write_bytes(text.encode())
        os.replace(live / "cmd.tmp", live / f"cmd_{seq}.txt")
        session["seq"] = seq
        self.file.write_text(json.dumps(session), encoding="utf-8")
        if timeout <= 0.0:  # a quarter of real time plus a minute for loads
            vblanks = sum(int(w[0]) for w in map(str.split, text.splitlines()) if w and w[0].isdigit())
            vblanks = min(vblanks, 60_000)
            timeout = 60.0 + vblanks / 15.0
        with open(self.work / "route.txt", "ab") as route:
            route.write(text.encode())
        state = self._wait(session, seq, timeout)
        if state["error"]:  # the app took none of it
            route_path = self.work / "route.txt"
            route_path.write_bytes(route_path.read_bytes()[: -len(text.encode())])
            raise LiveError(f"the app refused the step: {state['error']}")
        return state

    def press(self, buttons: str, hold: int = 6, wait: int = 60, idle: int = 0, repeat: int = 1) -> dict:
        return self.play(step_text(buttons, hold, wait, idle, repeat))

    def state(self) -> dict:
        session = self.load()
        return self._wait(session, session["seq"], 1.0)

    def frame(self) -> bytes:
        """The paused top screen as PNG, also written to work/frame.png."""
        session = self.load()
        png = bmp_to_png((Path(session["sd"]) / "autotest/live/frame.bmp").read_bytes())
        (self.work / "frame.png").write_bytes(png)
        return png

    def stop(self, save: str = "") -> str:
        session = self.load()
        sd = Path(session["sd"])
        live = sd / "autotest/live"
        pid = session["pid"]
        if pid and process_alive(pid):
            if live.is_dir():
                (live / "cmd.tmp").write_bytes(b"@stop\n")
                os.replace(live / "cmd.tmp", live / f"cmd_{session['seq'] + 1}.txt")
                report, deadline = sd / "report.txt", time.monotonic() + 15.0
                while time.monotonic() < deadline:
                    if report.exists() and "status : stopped" in report.read_text(errors="replace"):
                        break
                    time.sleep(0.2)
            if os.name == "nt":  # only the process this session started
                subprocess.run(["taskkill", "/PID", str(pid), "/F"], capture_output=True)
            else:
                os.kill(pid, 15)
            for _ in range(100):
                if not process_alive(pid):
                    break
                time.sleep(0.1)
        route = self.work / "route.txt"
        saved_to = ""
        if save:
            target = Path(save).resolve()
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(route, target)
            saved_to = str(target)
        shutil.rmtree(sd / "autotest", ignore_errors=True)
        if session["had_autotest"]:
            (sd / "autotest.live-saved").rename(sd / "autotest")
        self.file.unlink()
        return saved_to or str(route)


INT = {"type": "integer"}
TOOLS = [
    {"name": "start", "description": "Start the 3DS build in a portable Azahar, paused at boot. Returns the state.",
     "inputSchema": {"type": "object", "required": ["app"], "properties": {
         "app": {"type": "string", "description": "Path of p3p3ds.3dsx"},
         "azahar": {"type": "string", "description": "Path of a portable azahar.exe (default: P3P3DS_AZAHAR)"},
         "ms0": {"type": "string", "description": "Memory stick folder with the saves; it is copied"},
         "savedata": {**INT, "description": "Slot index taken in every save and load list (default 0)"}}}},
    {"name": "press", "description": "Tap buttons, run the game, pause it. Returns the screen, vblank and battle flag. "
     "One vblank is 1/60 s. The game runs at 30 fps: hold at least 4.",
     "inputSchema": {"type": "object", "required": ["buttons"], "properties": {
         "buttons": {"type": "string", "description": "Like CROSS or L+UP; '-' presses nothing and only runs the game"},
         "hold": {**INT, "description": "Vblanks held (default 6)"},
         "wait": {**INT, "description": "Vblanks to run after each tap (default 60)"},
         "idle": {**INT, "description": "First wait until loading has been quiet for this many vblanks (after a load: 120)"},
         "repeat": {**INT, "description": "Number of taps (default 1)"}}}},
    {"name": "play", "description": "Play a route piece in the autotest input.txt format; it must begin with '@idle N align 1'.",
     "inputSchema": {"type": "object", "required": ["text"], "properties": {"text": {"type": "string"}}}},
    {"name": "state", "description": "The paused screen and state again, without running the game.",
     "inputSchema": {"type": "object", "properties": {}}},
    {"name": "stop", "description": "End the session, restore the emulator's autotest folder, save the recorded route.",
     "inputSchema": {"type": "object", "properties": {
         "save": {"type": "string", "description": "File for the route (default: it stays in .tmp/live/route.txt)"}}}},
]


def call_tool(session: Session, name: str, args: dict) -> list[dict]:
    if name == "stop":
        return [{"type": "text", "text": f"stopped; route: {session.stop(**args)}"}]
    actions = {"start": session.start, "press": session.press, "play": session.play, "state": session.state}
    if name not in actions:
        raise LiveError(f"unknown tool {name}")
    state = actions[name](**args)
    content = [{"type": "text", "text": json.dumps(state)}]
    if state["frame"]:
        content.append({"type": "image", "mimeType": "image/png", "data": base64.b64encode(session.frame()).decode()})
    return content


def mcp_reply(session: Session, message: dict) -> dict | None:
    """One JSON-RPC message; None for notifications."""
    if "id" not in message:
        return None
    method, params = message.get("method"), message.get("params") or {}
    reply: dict = {"jsonrpc": "2.0", "id": message["id"]}
    if method == "initialize":
        reply["result"] = {"protocolVersion": params.get("protocolVersion", "2025-06-18"), "capabilities": {"tools": {}},
                           "serverInfo": {"name": "p3p3ds-live", "version": "1"}}
    elif method == "ping":
        reply["result"] = {}
    elif method == "tools/list":
        reply["result"] = {"tools": TOOLS}
    elif method == "tools/call":
        try:
            reply["result"] = {"content": call_tool(session, params.get("name", ""), params.get("arguments") or {})}
        except (LiveError, OSError, TypeError, ValueError) as error:
            reply["result"] = {"content": [{"type": "text", "text": str(error)}], "isError": True}
    else:
        reply["error"] = {"code": -32601, "message": f"unknown method {method}"}
    return reply


def serve(session: Session, source, sink) -> None:
    for line in source:
        if not line.strip():
            continue
        try:
            reply = mcp_reply(session, json.loads(line))
        except json.JSONDecodeError:
            reply = {"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": "parse error"}}
        if reply is not None:
            sink.write(json.dumps(reply).encode() + b"\n")
            sink.flush()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("mcp", help="MCP server on stdin/stdout")
    p = commands.add_parser("start")
    p.add_argument("--app", required=True)
    p.add_argument("--azahar", default="")
    p.add_argument("--ms0", default="")
    p.add_argument("--savedata", type=int, default=0)
    p = commands.add_parser("press")
    p.add_argument("buttons")
    for name, default in (("hold", 6), ("wait", 60), ("idle", 0), ("repeat", 1)):
        p.add_argument(f"--{name}", type=int, default=default)
    p = commands.add_parser("play")
    p.add_argument("file", help="route piece, or - for stdin")
    commands.add_parser("state")
    p = commands.add_parser("stop")
    p.add_argument("--save", default="")
    args = vars(parser.parse_args())
    command, session = args.pop("command"), Session()
    if command == "mcp":
        serve(session, sys.stdin.buffer, sys.stdout.buffer)
        return 0
    if command == "play":
        source = args.pop("file")
        args["text"] = sys.stdin.read() if source == "-" else Path(source).read_text(encoding="utf-8")
    try:
        content = call_tool(session, command, args)
    except (LiveError, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    print(content[0]["text"])
    if len(content) > 1:
        print(session.work / "frame.png")
    return 0


if __name__ == "__main__":
    sys.exit(main())

"""End-to-end Velopack self-update of the launcher through a local feed (#228). Windows only.

Usage: python tests/launcher/update_e2e.py <folder> <old> <new>
<folder> holds feed-<old> and feed-<new> from platform/pc/launcher/package.py (--output, and
--previous feed-<old> for a delta). The portable <old> is unpacked to <folder>/app unless it is
already there; the launcher starts with P3P3DS_UPDATE_FEED, downloads <new> in the background,
gets WM_CLOSE like a closed window, and must come back as <new> that records itself as updated.
Opens the launcher window twice; touches nothing outside <folder> except Velopack's own log.
"""
import ctypes, json, os, subprocess, sys, time, zipfile
from pathlib import Path

root = Path(sys.argv[1]).resolve()          # .tmp/aotupd
old, new = sys.argv[2], sys.argv[3]         # 0.4.3 0.4.4
app, data = root / "app", root / "data"
env = dict(os.environ, P3P3DS_UPDATE_FEED=str(root / f"feed-{new}"), P3P3DS_LAUNCHER_DATA=str(data))
exe = app / "current" / "P3P3DS.Launcher.exe"

def wait(what, check, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if check(): print(f"ok: {what}"); return
        time.sleep(0.5)
    sys.exit(f"FAIL: {what}")

def version(): return (app / "current" / "sq.version").read_text(encoding="utf-8") if (app / "current" / "sq.version").exists() else ""
def close(p):
    subprocess.run(["taskkill", "/PID", str(p.pid)], capture_output=True)   # WM_CLOSE, like the window's X
    p.wait(30)

if not exe.exists():
    with zipfile.ZipFile(root / f"feed-{old}" / "P3P3DS.Launcher-win-x64-Portable.zip") as z: z.extractall(app)
print("installed:", version().split("<version>")[-1].split("<")[0], "| files in current:", len(list((app / "current").iterdir())))
updater = app / "Update.exe"
def hidden(path): return bool(ctypes.windll.kernel32.GetFileAttributesW(str(path)) & 2)
ctypes.windll.kernel32.SetFileAttributesW(str(updater), 0x80)
with updater.open("ab") as f: f.write(b"old")                       # an update must replace it although it is hidden
marked = updater.stat().st_size
first = subprocess.Popen([exe], env=env)
packages = app / "packages"
wait(f"{new} downloaded in the background", lambda: any(f"-{new}-" in f.name and f.name.endswith("-full.nupkg") for f in packages.glob("*.nupkg")) if packages.exists() else False, 90)
print("packages:", sorted(f.name for f in packages.iterdir()))
time.sleep(1)
close(first)
print("first exit code:", first.returncode)
wait(f"update applied on exit (sq.version = {new})", lambda: new in version(), 90)
def updater_running():
    out = subprocess.run(["tasklist", "/FI", "IMAGENAME eq Update.exe", "/FO", "CSV", "/NH"], capture_output=True, text=True).stdout
    return "Update.exe" in out
wait("Update.exe finished", lambda: not updater_running(), 90)
settings = json.loads((data / "launcher.json").read_text(encoding="utf-8"))
print("after first run Seen =", settings.get("Seen"))
second = subprocess.Popen([exe], env=env)
wait(f"{new} started and recorded itself", lambda: json.loads((data / "launcher.json").read_text(encoding="utf-8")).get("Seen") == new, 30)
time.sleep(2)
alive = second.poll() is None
close(second)
print("second run alive after start:", alive, "| exit code:", second.returncode)
if updater.stat().st_size == marked: sys.exit("FAIL: the update left the old Update.exe")
if not all(hidden(app / n) for n in ("Update.exe", ".portable", "packages")): sys.exit("FAIL: Velopack's files are not hidden")
print("ok: Update.exe replaced and hidden; in sight:", sorted(f.name for f in app.iterdir() if not hidden(f)))
print("final:", version().split("<version>")[-1].split("<")[0])

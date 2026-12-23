#!/usr/bin/env python3
"""Builder --progress-json (#173) through the real executable.

Runs every console mode that needs no game data and no devkitPro, with
--progress-json, and checks the protocol: each stdout line is one JSON object,
the first is `start` (protocol 1, this Builder's version, the mode), the last
is `done`, `ok` matches the exit code, and human text went to stderr.

  build                 an ISO that does not exist: done ok=false
  list-translations     the catalog as `translation` events; a build with half of the
                        translation options (reason "usage")
  import-save           a missing save folder; missing --sd (reason "usage")
  export-save           a missing save folder; missing --to (reason "usage")
  install-texture-pack  tools/texpack/tests/fixtures into a folder, then again
                        (reason "occupied"); only when p3p-texpack is built
  check-update          an unreachable URL; on POSIX with curl also file://
                        fixtures for a newer and the same release
  option error          POSIX only (the Windows --cli ignores unknown options)
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
failures = 0


def check(ok, what):
    global failures
    if not ok:
        failures += 1
        print("FAIL:", what)


def run(builder, args, version, mode, url="http://127.0.0.1:9/latest"):
    env = {k: v for k, v in os.environ.items() if k not in ("P3P3DS_NO_UPDATE_CHECK", "P3P3DS_UPDATE_URL")}
    env["P3P3DS_UPDATE_URL"] = url
    r = subprocess.run([str(builder), "--progress-json", *map(str, args)], env=env, capture_output=True, timeout=120)
    what = f"{mode} {' '.join(map(str, args))}"
    events = []
    for line in r.stdout.decode("utf-8").splitlines():
        try:
            event = json.loads(line)
        except ValueError:
            check(False, f"{what}: stdout line is not JSON: {line!r}")
            continue
        check(isinstance(event, dict) and isinstance(event.get("event"), str), f"{what}: not an event: {line!r}")
        events.append(event)
    check(len(events) >= 2, f"{what}: {len(events)} events")
    if len(events) < 2:
        return r.returncode, events, r.stderr.decode("utf-8", "replace")
    start, done = events[0], events[-1]
    check(start == {"event": "start", "protocol": 1, "builder": version, "mode": mode}, f"{what}: start {start}")
    check(done.get("event") == "done", f"{what}: last event {done}")
    check(sum(e["event"] in ("start", "done") for e in events) == 2, f"{what}: start/done not once each")
    check(done.get("ok") is (r.returncode == 0), f"{what}: ok={done.get('ok')} exit={r.returncode}")
    if done.get("ok") is False:
        check(isinstance(done.get("error"), str) and done["error"], f"{what}: no error text")
    return r.returncode, events, r.stderr.decode("utf-8", "replace")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--builder", required=True, type=Path)
    ap.add_argument("--version", required=True)
    ap.add_argument("--texpack", type=Path)
    ap.add_argument("--scratch", required=True, type=Path)
    a = ap.parse_args()

    scratch = a.scratch
    shutil.rmtree(scratch, ignore_errors=True)
    release = scratch / "release"
    (release / "tools").mkdir(parents=True)
    builder = release / a.builder.name
    shutil.copy2(a.builder, builder)
    have_texpack = a.texpack is not None and a.texpack.is_file()
    if have_texpack:
        shutil.copy2(a.texpack, release / "tools" / a.texpack.name)
    v = a.version

    # build: the ISO check fails before any tool runs.
    code, events, err = run(builder, ["--iso", scratch / "missing.iso", "--devkitpro", scratch / "no-dkp",
                                      "--work", scratch / "work", "--out", scratch / "out.3dsx"], v, "build")
    check(code == 1 and events and events[-1].get("ok") is False, f"build: exit {code}")
    check("FAILED" in err, "build: human text not on stderr")

    # list-translations
    code, events, err = run(builder, ["--list-translations"], v, "list-translations")
    listed = events[1:-1]
    check(code == 0 and listed and all(set(e) == {"event", "id", "language", "team", "version", "page"} and
          e["event"] == "translation" and all(e.values()) for e in listed), f"list-translations: {code} {events}")
    check(len({e["id"] for e in listed}) == len(listed), f"list-translations: ids {listed}")
    for half in (["--translation", listed[0]["id"]] if listed else [], ["--translation-package", scratch]):
        code, events, err = run(builder, ["--iso", scratch / "missing.iso", *half], v, "build")
        check(not half or code == 2 and events and events[-1].get("reason") == "usage", f"half a translation: {code} {events[-1:]}")

    # import-save
    code, events, err = run(builder, ["--import-save", scratch / "no-save", "--sd", scratch / "sd"], v, "import-save")
    check(code == 1 and events and events[-1].get("ok") is False, f"import-save: exit {code}")
    code, events, err = run(builder, ["--import-save", scratch / "no-save"], v, "import-save")
    check(code == 2 and events and events[-1].get("reason") == "usage", f"import-save usage: exit {code} {events[-1:]}")

    # export-save
    code, events, err = run(builder, ["--export-save", scratch / "no-save", "--to", scratch / "stick"], v, "export-save")
    check(code == 1 and events and events[-1].get("ok") is False, f"export-save: exit {code}")
    code, events, err = run(builder, ["--export-save", scratch / "no-save"], v, "export-save")
    check(code == 2 and events and events[-1].get("reason") == "usage", f"export-save usage: exit {code} {events[-1:]}")

    # install-texture-pack
    if have_texpack:
        fixtures = ROOT / "tools/texpack/tests/fixtures"
        target = scratch / "sd-plain"
        target.mkdir()
        code, events, err = run(builder, ["--install-texture-pack", fixtures, "--sd", target], v, "install-texture-pack")
        done = events[-1] if events else {}
        check(code == 0 and done.get("ok") is True and done.get("replaced") is False, f"texture pack: {code} {done}")
        check(isinstance(done.get("output"), str) and Path(done["output"]).is_dir(), f"texture pack output: {done}")
        check(isinstance(done.get("summary"), str) and done["summary"], f"texture pack summary: {done}")
        check("Installed in" in err, "texture pack: human text not on stderr")
        code, events, err = run(builder, ["--install-texture-pack", fixtures, "--sd", target], v, "install-texture-pack")
        check(code == 1 and events and events[-1].get("reason") == "occupied", f"texture pack again: {code} {events[-1:]}")
    else:
        print("SKIP: install-texture-pack (p3p-texpack not built)")

    # check-update
    code, events, err = run(builder, ["--check-update"], v, "check-update")
    check(code == 0 and [e["event"] for e in events] == ["start", "done"], f"check-update offline: {events}")
    check("latest" not in (events[-1] if events else {}), "check-update offline: latest reported")
    check("no update" in err, "check-update: human line not on stderr")
    if os.name != "nt" and shutil.which("curl"):
        (scratch / "newer.json").write_text('{"tag_name": "v99.0.0"}')
        (scratch / "same.json").write_text('{"tag_name": "v%s"}' % v)
        code, events, err = run(builder, ["--check-update"], v, "check-update", (scratch / "newer.json").resolve().as_uri())
        page = "https://github.com/endercodezz/P3P3DS/releases/tag/v99.0.0"
        check([e["event"] for e in events] == ["start", "update", "done"], f"check-update newer: {events}")
        check(len(events) == 3 and events[1] == {"event": "update", "version": "99.0.0", "page": page}, f"update: {events}")
        check(len(events) == 3 and events[2].get("latest") == "v99.0.0", f"check-update newer done: {events}")
        code, events, err = run(builder, ["--check-update"], v, "check-update", (scratch / "same.json").resolve().as_uri())
        check([e["event"] for e in events] == ["start", "done"] and events[-1].get("latest") == "v" + v,
              f"check-update same: {events}")
    else:
        print("SKIP: check-update file:// fixtures (Windows or no curl)")

    # option errors still give start and done (POSIX parser).
    if os.name != "nt":
        code, events, err = run(builder, ["--bogus"], v, "none")
        check(code == 2 and events and events[-1].get("reason") == "usage", f"option error: {code} {events}")

    if failures == 0:
        print("test_builder_progress_json: all checks passed")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())

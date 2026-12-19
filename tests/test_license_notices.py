#!/usr/bin/env python3
"""CTest p3p_license_notices: the licence texts, REUSE.toml and the notices a release ships (#231).

- LICENSE is the GNU GPL v3 text from gnu.org, unchanged (no added terms).
- LICENSES/MIT.txt keeps the MIT notice the project used before the move.
- LICENSES/MIT.txt names the last MIT commit and credits the authors who contributed under it.
- REUSE.toml: GPL-3.0-or-later by default, PSPRecomp GPL with MIT upstream, the ATRAC3plus module LGPL,
  the VFPU sine from PPSSPP GPL-2.0-or-later with its header kept.
- make_release.py ships every notice, the launcher package carries the same list, and the
  Cargo manifests say GPL-3.0-or-later.
"""
import hashlib
import re
import sys
import tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "platform/pc/builder"))
import make_release  # noqa: E402

# sha256 of https://www.gnu.org/licenses/gpl-3.0.txt (LF line endings).
GPL3_SHA256 = "3972dc9744f6499f0f9b2dbf76696f2ae7ad8af9b23dde66d6af86c9dfb36986"
failures = []


def check(ok, message):
    if not ok:
        failures.append(message)


def text(path):
    return (ROOT / path).read_bytes().replace(b"\r\n", b"\n")


check(hashlib.sha256(text("LICENSE")).hexdigest() == GPL3_SHA256, "LICENSE is not the unchanged GPLv3 text")
mit = text("LICENSES/MIT.txt").decode()
check("Copyright (c) 2026 endercodezz and contributors" in mit and "Permission is hereby granted" in mit,
      "LICENSES/MIT.txt lost the MIT notice")

reuse = tomllib.loads(text("REUSE.toml").decode())
annotations = {a["SPDX-License-Identifier"]: a for a in reuse["annotations"]}
check(annotations.get("GPL-3.0-or-later", {}).get("path") == "**", "REUSE.toml: no GPL-3.0-or-later default")
check(any(a["path"] == "recomp/PSPRecomp/LICENSE" and a["SPDX-License-Identifier"] == "MIT"
          for a in reuse["annotations"]), "upstream licence lost")
check(annotations.get("GPL-3.0-or-later AND MIT", {}).get("path") == "recomp/PSPRecomp/**",
      "fork must preserve MIT alongside GPL changes")
check(annotations.get("LGPL-2.1-or-later", {}).get("path") == "third_party/atrac3plus/**",
      "REUSE.toml: ATRAC3plus is not LGPL-2.1-or-later")
trig = "recomp/PSPRecomp/include/psprecomp/vfpu_trig.hpp"
check(annotations.get("GPL-3.0-or-later AND GPL-2.0-or-later", {}).get("path") == trig,
      "REUSE.toml: the code from PPSSPP is not marked GPL-2.0-or-later")
header = text(trig).decode()
check("PPSSPP Project" in header and "version 2.0 or later versions" in header,
      f"{trig}: lost PPSSPP's copyright header")
check(set(annotations) == {"OFL-1.1", "GPL-3.0-or-later", "GPL-3.0-or-later AND MIT", "MIT", "LGPL-2.1-or-later",
                           "GPL-3.0-or-later AND GPL-2.0-or-later"},
      f"REUSE.toml: unexpected licences {sorted(annotations)}")
check("90b3235ec3d091d8455cf574ac102310686b0b45" in mit, "LICENSES/MIT.txt does not name the last MIT commit")
for author in ["enderlit", "Dmitri Shimanski", "jaidynemma", "CosmoKnot-Billy"]:
    check(author in mit, f"LICENSES/MIT.txt does not credit {author}")

for notice, source in make_release.NOTICES.items():
    check((ROOT / source).is_file(), f"release notice {notice}: {source} is missing")
    for readme in (make_release.README_WINDOWS, make_release.README_LINUX, make_release.README_MACOS):
        check(notice in readme, f"a release README.txt does not name {notice}")
check(make_release.NOTICES.get("LICENSE.txt") == "LICENSE", "the release does not ship LICENSE as LICENSE.txt")
package = (ROOT / "platform/pc/launcher/package.py").read_text(encoding="utf-8")
check("*NOTICES" in package, "the launcher package does not carry make_release.NOTICES")

sys.path.insert(0, str(ROOT / "platform/pc/launcher"))
import notices  # noqa: E402

check("write_notices(" in package, "Launcher dependencies missing from package")
for name in [*notices.UPSTREAM.values(), "inter"]:
    notice = text(f"LICENSES/launcher/{name}.txt")
    check(b"Copyright" in notice and (b"Permission is hereby granted" in notice or
          b"SIL OPEN FONT LICENSE" in notice), f"incomplete notice for {name}")

# Keep the unlicensed inputs out of the source and all release paths.
for retired in ("p3p/p3p-patches", "profiles/p3p/config/cwcheat_patches.txt", "tools/cwcheat_patches.py"):
    check(not (ROOT / retired).exists(), f"retired mod dependency restored: {retired}")
for path in ("CMakeLists.txt", "platform/3ds/CMakeLists.txt", "platform/pc/builder/pipeline.cpp",
             "platform/pc/builder/make_release.py", "tools/build_mac.sh", ".github/workflows/release.yml",
             "platform/pc/main.cpp", "platform/3ds/main.cpp"):
    contents = text(path)
    for marker in (b"p3p-patches", b"cwcheat_patches", b"patches.txt", b"apply_generated_patches"):
        check(marker not in contents, f"{path}: retired mod input {marker!r}")
check(b"GPL-3.0-or-later" in text("profiles/p3p/config/mod_support.hpp"), "mod loader licence missing")

for manifest in sorted((ROOT / "tools").glob("*/Cargo.toml")):
    licence = tomllib.loads(manifest.read_text(encoding="utf-8"))["package"].get("license")
    check(licence == "GPL-3.0-or-later", f"{manifest.relative_to(ROOT)}: license = {licence!r}")
csproj = (ROOT / "platform/pc/launcher/P3P3DS.Launcher.csproj").read_text(encoding="utf-8")
check(re.search(r"<PackageLicenseExpression>GPL-3\.0-or-later<", csproj), "launcher csproj: no GPL licence")
rc = (ROOT / "platform/pc/builder/builder.rc").read_text(encoding="utf-8")
check("GPL-3.0-or-later" in rc, "builder.rc: LegalCopyright does not name the GPL")

for failure in failures:
    print("FAIL:", failure)
print(f"{len(failures)} failure(s)")
sys.exit(1 if failures else 0)

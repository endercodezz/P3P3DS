"""Check the release SDK's native AOT dependencies without a game or devkitPro."""
import re
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "platform/pc/builder"))
from make_release import package_native_profile


def check_profile(sdk: Path) -> None:
    config = ROOT / "profiles/p3p/config"
    include = sdk / "include"
    include.mkdir()
    package_native_profile(sdk)
    profile = sdk / "native_leaves.txt"
    assert profile.read_bytes() == (config / profile.name).read_bytes()

    # Follow the manifest and local includes independently of the release
    # allowlist. In particular, attack motion also needs the battle state.
    needed = set()
    pending = []
    for line in profile.read_text(encoding="utf-8").splitlines():
        fields = line.partition("#")[0].split()
        if fields and fields[0] != "stack-range":
            pending.append(fields[5 if fields[0] == "block" else 4])
    while pending:
        name = pending.pop()
        if name in needed:
            continue
        needed.add(name)
        header = include / name
        assert header.read_bytes() == (config / name).read_bytes(), name
        for dep in re.findall(r'^\s*#include\s+"([^"]+)"', header.read_text(encoding="utf-8"), re.M):
            if not dep.startswith("psprecomp/"):
                pending.append(dep)
    assert {"p3p_field_walk.hpp", "p3p_attack_motion.hpp", "p3p_battle_state.hpp"} <= needed
    assert {h.name for h in include.iterdir()} == needed


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as scratch:
        check_profile(Path(scratch))

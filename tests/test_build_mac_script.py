"""Check tools/build_mac.sh against the CMake builds it mirrors, without a Mac.

The script compiles the Builder and sdk/ without CMake, so its 3DS defines,
architecture flags and Builder sources are copies. The defines change the
layout of Runtime: a copy that drifts builds without error and crashes on the
console. The Builder's own kCompileFlags is checked against CMake too.
"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def read(path: str) -> str:
    return (ROOT / path).read_text(encoding="utf-8")


def cmake_call(text: str, head: str) -> list[str]:
    """Arguments of the first `head ...)` call, comments removed."""
    rest = text[text.index(head) + len(head):]
    code = "\n".join(line.partition("#")[0] for line in rest.splitlines())  # comments may hold ")"
    return code[:code.index(")")].split()


def defines(flags: str) -> set[str]:
    return set(re.findall(r"-D(\S+)", flags))


script = read("tools/build_mac.sh")
cmake_3ds = read("platform/3ds/CMakeLists.txt")
cmake_root = read("CMakeLists.txt")
pipeline = read("platform/pc/builder/pipeline.cpp")

# 3DS defines: CMake's add_compile_definitions plus what the toolchain and the
# Release build type add.
want = set(cmake_call(cmake_3ds, "add_compile_definitions(")) | {"__3DS__", "NDEBUG"}
flags_match = re.search(r'^FLAGS="([^"]*)"', script, re.M)
assert flags_match, "build_mac.sh: no FLAGS"
script_flags = flags_match.group(1)
builder_flags = "".join(re.findall(r'"([^"]*)"', pipeline.split("kCompileFlags =", 1)[1].split(";", 1)[0]))
assert defines(script_flags) == want, f"build_mac.sh FLAGS defines {sorted(defines(script_flags) ^ want)}"
assert defines(builder_flags) == want, f"pipeline.cpp kCompileFlags defines {sorted(defines(builder_flags) ^ want)}"

window = cmake_call(cmake_3ds, "target_compile_definitions(psprecomp_runtime PRIVATE")
assert all(f"-D{d}" in script for d in window), f"build_mac.sh lacks {window} for the runtime"

arch_match = re.search(r'^ARCH="([^"]*)"', script, re.M)
assert arch_match, "build_mac.sh: no ARCH"
script_code_flags = set(arch_match.group(1).split()) | set(script_flags.split())
builder_code_flags = {f for f in builder_flags.split() if f.startswith(("-m", "-f"))}
assert builder_code_flags <= script_code_flags, f"build_mac.sh lacks {sorted(builder_code_flags - script_code_flags)}"

# Builder sources: p3p3ds_builder_core and the non-Windows p3p3ds_builder.
core = cmake_call(cmake_root, "add_library(p3p3ds_builder_core STATIC")
exe_heads = [m.start() for m in re.finditer(r"add_executable\(p3p3ds_builder ", cmake_root)]
exe = [a for a in cmake_call(cmake_root[exe_heads[-1]:], "add_executable(p3p3ds_builder") if a != "WIN32"]
want_sources = {Path(p).stem for p in core + exe if p.endswith(".cpp")}
listed = re.search(r"platform/pc/builder/\{([^}]*)\}\.cpp", script)
assert listed, "build_mac.sh: no Builder source list"
assert set(listed.group(1).split(",")) == want_sources, \
    f"build_mac.sh Builder sources {sorted(set(listed.group(1).split(',')) ^ want_sources)}"

# Every @NAME@ of aot_layout.hpp.in must be a one-line set() the script's
# cmake_value reads (the hot unit list is read as a list).
layout = read("profiles/p3p/config/aot_layout.cmake")
for name in sorted(set(re.findall(r"@([A-Z0-9_]+)@", read("profiles/p3p/config/aot_layout.hpp.in")))):
    if name == "P3P_AOT_HOT_UNITS":
        assert re.search(r"^set\(P3P_AOT_HOT_UNITS$", layout, re.M), name
        continue
    value = re.search(rf'^set\({name} "*([^")]*)"*\)$', layout, re.M)
    assert value and value.group(1), f"aot_layout.cmake: {name} is not a one-line set()"

# sdk/ gets the native profile from the release code, not a copy of its list.
assert "package_native_profile" in script

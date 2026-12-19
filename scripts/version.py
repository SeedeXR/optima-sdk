#!/usr/bin/env python3
"""VERSION is the one place that states the version. Builds, packages, exported files and releases read
it. This script takes care of the files that cannot.

    scripts/version.py          check that every file agrees with VERSION (part of scripts/verify.sh)
    scripts/version.py 0.2.0    change the version everywhere
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
FULL = r"\d+\.\d+\.\d+"

new = sys.argv[1] if len(sys.argv) > 1 else None
version = new or (ROOT / "VERSION").read_text().strip()
if len(sys.argv) > 2 or not re.fullmatch(r"(0|[1-9]\d*)(\.(0|[1-9]\d*)){2}", version):
    sys.exit(f"not a version (expected for example 0.2.0): {version}")
major, minor, patch = version.split(".")

# File, text before the version, the version as it is written there, the version that belongs there.
PLACES = [
    ("VERSION", r"^", FULL, version),
    ("include/optima/optima.h", r'return "', FULL, version),
    ("include/optima/optima.h", r"OPTIMA_VERSION_MAJOR ", r"\d+", major),
    ("include/optima/optima.h", r"OPTIMA_VERSION_MINOR ", r"\d+", minor),
    ("include/optima/optima.h", r"OPTIMA_VERSION_PATCH ", r"\d+", patch),
    ("core/lakefile.lean", r'version := v!"', FULL, version),
    ("proofs/lakefile.lean", r'version := v!"', FULL, version),
    ("examples/blender/optima_addon.py", r'"version": \(', r"\d+, \d+, \d+", f"{major}, {minor}, {patch}"),
    ("plugins/unity/com.seedexr.optima/package.json", r'"version": "', FULL, version),
    ("docs/installation.md", r"dist[/\\]optima-", FULL, version),
    ("docs/installation.md", r"find_package\(optima ", r"\d+\.\d+", f"{major}.{minor}"),
    ("tests/consumer/CMakeLists.txt", r"find_package\(optima ", r"\d+\.\d+", f"{major}.{minor}"),
]

problems = []
for name, before, pattern, wanted in PLACES:
    path = ROOT / name
    text = path.read_bytes().decode()
    stated = re.findall(f"(?:{before})({pattern})", text)
    if not stated:
        problems.append(f"{name}: no version found after {before!r}; update PLACES in scripts/version.py")
    elif set(stated) != {wanted}:
        if new:
            path.write_bytes(re.sub(f"({before}){pattern}", lambda m: m[1] + wanted, text).encode())
            print(f"updated {name}")
        else:
            problems.append(f"{name} says {', '.join(sorted(set(stated)))}, VERSION says {wanted}: "
                            f"run scripts/version.py {version}")
changelog = ROOT / "CHANGELOG.md"
if not re.search(rf"^## {re.escape(version)} \(", changelog.read_text(), re.M):
    if new:
        changelog.write_text(re.sub(r"^## ", f"## {version} (unreleased)\n\n## ", changelog.read_text(), count=1, flags=re.M))
        print("added a section to CHANGELOG.md")
    else:
        problems.append(f"CHANGELOG.md has no section for {version}: run scripts/version.py {version}")
if problems:
    sys.exit("\n".join(problems))
print(f"version {version} everywhere")

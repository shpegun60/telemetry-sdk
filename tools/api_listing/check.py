#!/usr/bin/env python3
"""Regenerate api/listing.txt and hold it to the committed copy and to the base branch.

The listing is the frozen surface: the headers each of the 38 components installs (outside
detail/, vendored boost and magic_enum left out), the ESM exports with the lines of their
committed .d.ts, and the numbers of Status and ValueStatus. The headers are read from the
staging tree one CMake configure builds, with a stand-in for Qt so no Qt is needed.
A pull request may add lines; a removed or changed line needs a higher major VERSION and a
changed doc/ReleaseNotes.md in the same pull request, unless a pattern of the base's
api/unfrozen.txt covers it: that is what may still change. A line the base has frozen cannot
be covered later; taking a pattern out freezes its lines. The same shape as the UX library's
tools/api_listing/check.py.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import argparse
import difflib
import fnmatch
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
LISTING = ROOT / "api/listing.txt"
NOTES = "doc/ReleaseNotes.md"


def headers(cmake, build):
    """The component names, then 'header telemetry-<component>/<path>' for every staged header."""
    text = (ROOT / "cmake/Modules.cmake").read_text(encoding="utf-8")
    modules = re.search(r"set\(_telemetry_modules ([^)]*)\)", text).group(1).split()
    stand_in = build / "stand-in"
    (stand_in / "cobs/src/cobs").mkdir(parents=True, exist_ok=True)
    for name in ("Cobs.h", "Encoder.cpp", "Decoder.cpp"):
        (stand_in / "cobs/src/cobs" / name).write_text("", encoding="utf-8")
    (stand_in / "cobs/LICENSE").write_text("", encoding="utf-8")
    (stand_in / "Qt6Config.cmake").write_text(
        "foreach(t Core Network SerialPort)\n  if(NOT TARGET Qt6::${t})\n    add_library(Qt6::${t} INTERFACE IMPORTED)\n  endif()\nendforeach()\n"
        "set(Qt6_FOUND TRUE)\n", encoding="utf-8")
    (stand_in / "Qt6ConfigVersion.cmake").write_text(
        'set(PACKAGE_VERSION 6.12.0)\nset(PACKAGE_VERSION_COMPATIBLE TRUE)\n', encoding="utf-8")
    generator = ["-G", "Ninja"] if shutil.which("ninja") else []
    subprocess.run([cmake, "-S", str(ROOT), "-B", str(build / "tree"), *generator,
                    "-DTELEMETRY_COMPONENTS=" + ";".join(modules), "-DCMAKE_PREFIX_PATH=" + str(stand_in),
                    "-DCOBS_ROOT=" + str(stand_in / "cobs"), "-Wno-dev"], check=True, stdout=subprocess.DEVNULL)
    lines = ["component " + name for name in modules]
    for name in modules:
        stage = build / "tree/module-headers" / name
        found = [path for path in stage.rglob("*") if path.is_file()] if stage.is_dir() else []
        for relative in sorted(path.relative_to(stage).as_posix() for path in found):
            if "detail/" not in relative and not relative.startswith("boost/") \
                    and relative != "magic_enum.hpp":
                lines.append("header telemetry-" + name + "/" + relative)
    return lines


def esm():
    package = json.loads((ROOT / "package.json").read_text(encoding="utf-8"))
    lines = []
    for name, target in package["exports"].items():
        lines.append("export " + name + " " + target["default"] + " " + target["types"])
        declaration = (ROOT / target["types"]).read_text(encoding="utf-8")
        declaration = re.sub(r"/\*.*?\*/", "", declaration, flags=re.S)
        scope = []  # the enclosing opening lines: a member is listed with the types around it
        for line in declaration.splitlines():
            line = re.sub(r"\s+", " ", re.sub(r"//.*", "", line)).strip()
            if not line:
                continue
            net = line.count("{") - line.count("}")
            if net < 0:
                del scope[net:]
            if re.sub(r"[}>);,\s]", "", line):
                lines.append("dts " + target["types"] + " " + " > ".join(scope + [line]))
            if net > 0:
                scope.extend([line] * net)
    return lines


def numbers():
    text = (ROOT / "lib/client/ClientResult.hpp").read_text(encoding="utf-8")
    lines = []
    for name in ("Status", "ValueStatus"):
        body = re.search(r"enum class " + name + r"\b[^{]*\{(.*?)\}", text, re.S).group(1)
        value = -1
        for item in re.sub(r"//[^\n]*", "", body).split(","):
            if item.strip():
                member, _, explicit = item.partition("=")
                value = int(explicit, 0) if explicit.strip() else value + 1
                lines.append("number " + name + "::" + member.strip() + " = " + str(value))
    return lines


def git(*args):
    return subprocess.run(["git", *args], cwd=ROOT, text=True, capture_output=True)


def unfrozen(text):
    """The patterns of an api/unfrozen.txt: one a line; "#" begins a line of comment."""
    lines = (line.strip() for line in text.splitlines())
    return [line for line in lines if line and not line.startswith("#")]


def covered(lines, patterns):
    """Those of the lines that may still change."""
    return {line for line in lines if any(fnmatch.fnmatchcase(line, pattern) for pattern in patterns)}


def judge(new, base):
    """The listing with its api/unfrozen.txt, and against the base's when there is one: 0, or 1 with what is wrong."""
    path = ROOT / "api/unfrozen.txt"
    patterns = unfrozen(path.read_text(encoding="utf-8")) if path.is_file() else []
    idle = [pattern for pattern in patterns if not covered(new, [pattern])]
    if idle:
        print("api/unfrozen.txt: these patterns cover no line of the listing, correct them or take them out:")
        print("\n".join("  - " + pattern for pattern in idle))
        return 1
    loose = covered(new, patterns)
    count = str(len(new)) + " lines, " + str(len(loose)) + " of them may still change"
    if not base:
        print("api listing current, " + count + "; no base to compare with")
        return 0
    before = git("show", base + ":api/listing.txt")
    if before.returncode:
        print("the base has no api/listing.txt: nothing to compare, " + count)
        return 0
    before = before.stdout.splitlines()
    # The base's patterns say what may go, not this change's own: a change cannot loosen what it then takes.
    could = covered(before, unfrozen(git("show", base + ":api/unfrozen.txt").stdout))
    current = set(new)
    gone = [line for line in before if line not in current]
    allowed = [line for line in gone if line in could]
    removed = [line for line in gone if line not in could]
    thawed = [line for line in before if line in loose and line not in could]
    if allowed:
        print("allowed:", len(allowed), "line(s) that might still change, removed or changed against", base + ":")
        print("\n".join("  - " + line for line in allowed[:60]))
    if not removed and not thawed:
        print("api listing current, " + count + "; nothing frozen removed or changed against", base)
        return 0
    for lines, what in ((removed, "frozen line(s) removed or changed against"),
                        (thawed, "frozen line(s) that api/unfrozen.txt now covers, against")):
        if lines:
            print(len(lines), what, base + ":")
            print("\n".join("  - " + line for line in lines[:60]))
    major = lambda value: int(value.strip().split(".")[0])
    raised = major((ROOT / "VERSION").read_text(encoding="utf-8")) > major(git("show", base + ":VERSION").stdout)
    noted = NOTES in git("diff", "--name-only", base, "HEAD").stdout.splitlines()
    if raised and noted:
        print("allowed: the major version rose and " + NOTES + " changed")
        return 0
    print("not allowed: removing, changing or thawing a frozen line needs a higher major VERSION and a "
          + NOTES + " change in the same pull request")
    return 1


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cmake", default="cmake")
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--base", help="a ref to compare with; default: origin/$GITHUB_BASE_REF on a pull request")
    parser.add_argument("--write", action="store_true", help="write api/listing.txt instead of checking it")
    args = parser.parse_args()
    build = args.build_dir or Path(tempfile.mkdtemp(prefix="api-listing-"))
    shutil.rmtree(build, ignore_errors=True)
    new = headers(args.cmake, build) + esm() + numbers()
    text = "\n".join(new) + "\n"
    if args.write:
        LISTING.parent.mkdir(exist_ok=True)
        LISTING.write_text(text, encoding="utf-8", newline="\n")
        print("wrote", LISTING, len(new), "lines")
        return 0
    if not LISTING.is_file() or LISTING.read_text(encoding="utf-8") != text:
        committed = LISTING.read_text(encoding="utf-8").splitlines() if LISTING.is_file() else []
        print("api/listing.txt is stale: run tools/api_listing/check.py --write and commit it")
        print("\n".join(list(difflib.unified_diff(committed, new, "committed", "regenerated", lineterm=""))[:40]))
        return 1
    base = args.base
    if not base and os.environ.get("GITHUB_EVENT_NAME") == "pull_request":
        base = "origin/" + os.environ["GITHUB_BASE_REF"]
        subprocess.run(["git", "fetch", "--no-tags", "origin", os.environ["GITHUB_BASE_REF"]], cwd=ROOT, check=True)
    return judge(new, base)


if __name__ == "__main__":
    sys.exit(main())

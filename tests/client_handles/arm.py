#!/usr/bin/env python3
"""The generated (Static) client by path, linked for a Cortex-M7, within budgets.

A client on another microcontroller uses the generated client. This compiles
Arm.cpp - a read, a write, a Command and a Service by path, with their
completions - for a Cortex-M7 at -Os and -O2, links it with no start files and
no heap, and holds each image to its rules: no allocation, no path text in the
loaded bytes, the typed client's code (.text and .rodata) and its largest
stack frame within the budgets below. The client is generated from the
group-tree descriptor tests/structured/descriptor/tree.hex, so no native Model,
Node or TypeScript is needed. Offline object checks: nothing runs on a target.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent

# The budgets, in bytes. Measured on 13 December 2026: ARM GCC 13.2 (the CI's,
# with Ubuntu's newlib) linked 6264 bytes of code at -Os and 8444 at -O2, GCC
# 14.3 (STM32CubeIDE's) 3540 and 5684; the largest frame, the entry's with the
# generated Device on its stack, was 512 bytes at -Os and 376-384 at -O2. About
# a quarter of room for ordinary growth. A change that goes past one is a
# decision, not noise: raise the budget in the same change and say why.
BUDGETS = {
    "Os": {"code": 8000, "frame": 640},
    "O2": {"code": 11000, "frame": 512},
}
PATHS = (b"adc/channel1/Gain", b"adc/Reset", b"adc/Calibrate")
ALLOCATION = re.compile(r"\b(malloc|calloc|realloc|free|operator new|operator delete)\b")


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--arm-cxx", required=True, help="ARM GCC (arm-none-eabi-g++)")
    args = parser.parse_args()
    build = args.build_dir.resolve()
    if build == ROOT or ROOT in build.parents and "build" not in build.relative_to(ROOT).parts[:1]:
        parser.error("use an external build directory or one under the ignored build/")
    build.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.arm_cxx) or args.arm_cxx)
    tools = {}
    for name in ("size", "nm", "objcopy"):
        tool = compiler.with_name(compiler.name.replace("g++", name))
        found = shutil.which(str(tool)) or (str(tool) if tool.is_file() else shutil.which("arm-none-eabi-" + name))
        if not found:
            parser.error("arm-none-eabi-" + name + " not found beside the compiler or on PATH")
        tools[name] = found
    report = dict(started_utc=datetime.now(timezone.utc).isoformat(), commands=[], images={},
                  budgets=BUDGETS, passed=False)

    def run(command, name):
        command = list(map(str, command))
        result = subprocess.run(command, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, encoding="utf-8", errors="replace", timeout=900)
        (build / (name + ".log")).write_text(result.stdout, encoding="utf-8")
        report["commands"].append(dict(name=name, command=command, returncode=result.returncode))
        if result.returncode != 0:
            print(result.stdout[-6000:], file=sys.stderr)
            raise RuntimeError(name + " failed")
        return result.stdout

    failures = []
    checks = 0
    try:
        report["compiler"] = run([compiler, "--version"], "arm-version").splitlines()[0]
        descriptor = build / "tree.bin"
        descriptor.write_bytes(bytes.fromhex((ROOT / "tests/structured/descriptor/tree.hex").read_text()))
        sdk = build / "sdk"
        run([sys.executable, "-B", "-m", "tools.telemetry_codegen", "generate", descriptor, "--targets", "cpp",
             "--namespace", "tree_api", "--output", sdk], "generate")
        target = [compiler, "-mcpu=cortex-m7", "-mthumb", "-mfpu=fpv5-d16", "-mfloat-abi=hard"]
        includes = ["-I" + str(ROOT / "lib"), "-I" + str(ROOT / "lib/boost_pfr/include"),
                    "-I" + str(ROOT / "lib/magic_enum"), "-I" + str(sdk / "cpp")]
        for optimization, budget in BUDGETS.items():
            stem = "client-arm-" + optimization
            before = len(failures)
            obj, elf, image = build / (stem + ".o"), build / (stem + ".elf"), build / (stem + ".bin")
            run([*target, "-std=c++20", "-" + optimization, "-g0", "-fno-exceptions", "-fno-rtti",
                 "-ffunction-sections", "-fdata-sections", "-fstack-usage", "-Wall", "-Wextra", "-Werror",
                 *includes, "-c", HERE / "Arm.cpp", "-o", obj], "compile-" + stem)
            run([*target, "-nostdlib", "-Wl,-e,client_handles_arm_entry", "-Wl,--gc-sections",
                 "-Wl,--build-id=none", obj, "-lgcc", "-lc", "-lnosys", "-o", elf], "link-" + stem)
            facts = {}
            symbols = run([tools["nm"], "-C", elf], "symbols-" + stem)
            facts["allocation"] = sorted(set(ALLOCATION.findall(symbols)))
            checks += 1
            if facts["allocation"]:
                failures.append(f"{optimization}: the image references allocation: {facts['allocation']}")
            run([tools["objcopy"], "-O", "binary", elf, image], "image-" + stem)
            loaded = image.read_bytes()
            facts["path_text"] = [path.decode() for path in PATHS if path in loaded]
            checks += 1
            if facts["path_text"]:
                failures.append(f"{optimization}: path text in the loaded image: {facts['path_text']}")
            sections = {}
            for line in run([tools["size"], "-A", "-d", elf], "size-" + stem).splitlines():
                fields = line.split()
                if len(fields) >= 2 and fields[0].startswith(".") and fields[1].isdigit():
                    sections[fields[0]] = int(fields[1])
            facts["sections"] = sections
            facts["code"] = sections.get(".text", 0) + sections.get(".rodata", 0)
            checks += 1
            if facts["code"] == 0:
                failures.append(f"{optimization}: no code was linked")
            elif budget["code"] and facts["code"] > budget["code"]:
                failures.append(f"{optimization}: code {facts['code']} bytes over its budget of {budget['code']}")
            frames = []
            for line in obj.with_suffix(".su").read_text().splitlines():
                fields = line.rsplit("\t", 2)
                if len(fields) == 3 and fields[1].isdigit():
                    frames.append((int(fields[1]), fields[2], fields[0]))
            frames.sort(reverse=True)
            facts["largest_frames"] = [dict(bytes=size, kind=kind, function=function)
                                       for size, kind, function in frames[:5]]
            facts["frame"] = frames[0][0] if frames else 0
            checks += 1
            if any(kind not in ("static", "dynamic,bounded") for _, kind, _ in frames):
                failures.append(f"{optimization}: a stack frame of unbounded size")
            elif budget["frame"] and facts["frame"] > budget["frame"]:
                failures.append(f"{optimization}: largest stack frame {facts['frame']} bytes over its "
                                f"budget of {budget['frame']}")
            report["images"][optimization] = facts
            print(f"{optimization}: code {facts['code']} bytes, largest frame {facts['frame']} bytes, "
                  f"no allocation, no path text" if len(failures) == before else f"{optimization}: refused", flush=True)
        report["checks"] = checks
        report["failures"] = failures
        report["inputs_sha256"] = {name: digest(HERE / name) for name in ("Arm.cpp", "arm.py")}
        if failures:
            print("\n".join(failures), file=sys.stderr)
            raise SystemExit(1)
        report["passed"] = True
        print(f"client handles arm checks={checks} failures=0")
    finally:
        (build / "summary.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    main()

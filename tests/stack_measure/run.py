#!/usr/bin/env python3
"""Build Probe.cpp for a Cortex-M7 and run it in QEMU (mps2-an500), -Os and -O0.

Prints the stack high-water mark of every request profile. No board is used.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import argparse
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gxx", default="arm-none-eabi-g++")
    parser.add_argument("--qemu", default="qemu-system-arm")
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--levels", nargs="+", default=["Os", "O0"])
    parser.add_argument("--stack-usage", action="store_true", help="also write the .su files")
    args = parser.parse_args()
    out = args.build_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    gxx = shutil.which(args.gxx) or args.gxx
    qemu = shutil.which(args.qemu) or args.qemu
    version = subprocess.run([gxx, "--version"], capture_output=True, text=True).stdout.splitlines()[0]
    print("compiler:", version)
    flags = ["-std=c++20", "-mcpu=cortex-m7", "-mthumb", "-mfpu=fpv5-d16", "-mfloat-abi=hard",
             "-fno-exceptions", "-fno-rtti", "-ffunction-sections", "-fdata-sections", "-Wall", "-Wextra",
             "-I" + str(ROOT / "lib"), "-I" + str(ROOT / "lib/boost_pfr/include"), "-I" + str(ROOT / "lib/magic_enum")]
    failed = False
    for level in args.levels:
        elf = out / ("probe-" + level + ".elf")
        command = [gxx, *flags, "-" + level, str(HERE / "Probe.cpp"), str(ROOT / "lib/telemetry/DeviceSources.cpp"),
                   "-nostartfiles", "--specs=nano.specs", "--specs=nosys.specs", "-Wl,--gc-sections",
                   "-T", str(HERE / "Probe.ld"), "-o", str(elf)]
        if args.stack_usage:
            command.append("-fstack-usage")
        built = subprocess.run(command, cwd=out, capture_output=True, text=True)
        if built.returncode:
            print(built.stdout + built.stderr)
            return 1
        run = subprocess.run([qemu, "-M", "mps2-an500", "-nographic", "-semihosting-config", "enable=on,target=native",
                              "-kernel", str(elf)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120)
        print("== -" + level)
        print("\n".join(l for l in run.stdout.splitlines() if l.startswith(("STACK", "RESULT", "FAIL", "  "))))
        if run.returncode or "RESULT ok" not in run.stdout:
            print("FAILED: exit", run.returncode, run.stdout)
            failed = True
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

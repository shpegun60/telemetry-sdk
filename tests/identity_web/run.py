#!/usr/bin/env python3
"""The web client's identity reader against the C++ writer's bytes; node only. MIT."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--node', default='node')
    args = parser.parse_args()
    node = shutil.which(args.node) or args.node
    command = [node, str(HERE / 'Check.mjs'), str(ROOT / 'web' / 'telemetry.js'),
               str(ROOT / 'tests' / 'device_files' / 'IdentityGolden.hpp')]
    result = subprocess.run(command, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120,
                            env=dict(os.environ, NODE_NO_WARNINGS='1'))
    print(result.stdout, end='')
    found = re.findall(r'Identity web reader: (\d+) checks, 0 failures', result.stdout)
    if result.returncode or len(found) != 1 or int(found[0]) < 19:
        raise SystemExit('identity web reader failed')


if __name__ == '__main__':
    main()

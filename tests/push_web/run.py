#!/usr/bin/env python3
"""The web runtime's push module (web/push.js) on a real device's bytes.

Builds and runs Golden.cpp - a device Model with a SubscriptionEndpoint that
writes its capability, the Resource writes of two subscriptions and of the
stop, and its pushes - then runs Check.mjs under Node, which must decode them
as the C++ parser does and make the same writes byte for byte.
No board is used. Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SOURCES = ['lib/telemetry/DeviceSources.cpp']
FLOOR = 58
LISTS_FLOOR = 68


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', required=True, type=Path)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    parser.add_argument('--node', default='node')
    args = parser.parse_args()
    out = args.build_dir.resolve()
    if out == ROOT or (ROOT in out.parents and (ROOT / 'build') not in out.parents):
        parser.error('Use an output directory outside the checkout or under its ignored build/')
    out.mkdir(parents=True, exist_ok=True)
    compiler = shutil.which(args.cxx) or args.cxx
    node = shutil.which(args.node) or args.node

    def run(command, label):
        result = subprocess.run(list(map(str, command)), cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                encoding='utf-8', errors='replace', timeout=600,
                                env=dict(os.environ, NODE_NO_WARNINGS='1'))
        (out / (label + '.log')).write_text(result.stdout, encoding='utf-8')
        if result.returncode:
            raise SystemExit(label + ' failed\n' + result.stdout[-6000:])
        print(label + ': pass', flush=True)
        return result.stdout

    program = out / ('golden' + ('.exe' if os.name == 'nt' else ''))
    run([compiler, '-std=c++20', '-Wall', '-Wextra', '-Werror', '-pedantic-errors', '-O2', '-Ilib',
         '-Ilib/boost_pfr/include', '-Ilib/magic_enum', HERE / 'Golden.cpp', *SOURCES, '-o', program], 'build')
    run([program, out], 'golden')
    text = run([node, HERE / 'Check.mjs', ROOT / 'web' / 'push.js', ROOT / 'web' / 'telemetry.js', out], 'check')
    lists = out / ('lists' + ('.exe' if os.name == 'nt' else ''))
    run([compiler, '-std=c++20', '-Wall', '-Wextra', '-Werror', '-pedantic-errors', '-O2', '-Ilib',
         '-Ilib/boost_pfr/include', '-Ilib/magic_enum', HERE / 'Lists.cpp', *SOURCES, '-o', lists], 'build-lists')
    run([lists, out], 'lists')
    text += run([node, HERE / 'Lists.mjs', ROOT / 'web' / 'push.js', ROOT / 'web' / 'telemetry.js', out], 'check-lists')
    run([lists, out, 'back'], 'lists-back')
    found = re.findall(r'Lists web: (\d+) checks, 0 failures', text)
    if len(found) != 1 or int(found[0]) < LISTS_FLOOR:
        raise SystemExit('push web check of lists failed:\n' + text)
    found = re.findall(r'Push web: (\d+) checks, 0 failures', text)
    if len(found) != 1 or int(found[0]) < FLOOR:
        raise SystemExit('push web check failed:\n' + text)
    print(text.strip())


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
"""The web runtime's push module (web/push.js) on a real device's bytes.

Builds and runs Golden.cpp - a device Model with a SubscriptionEndpoint that
writes its capability, the Resource writes of two subscriptions and of the
stop, and its pushes - then runs Check.mjs under Node, which must decode them
as the C++ parser does and make the same writes byte for byte. Lists.cpp and
Lists.mjs are the same for a list, and back: what the page writes goes into a
device. --tsc compiles what a page's author writes. --chrome, with --qt-prefix,
runs examples/web_watch in a headless browser on a device of this computer.
No board is used. Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import argparse
import os
from pathlib import Path
import tempfile
import re
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SOURCES = ['lib/telemetry/DeviceSources.cpp']
FLOOR = 59
LISTS_FLOOR = 90


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', required=True, type=Path)
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    parser.add_argument('--node', default='node')
    parser.add_argument('--tsc', help='the TypeScript compiler: what a page writes, by its types')
    parser.add_argument('--chrome', help='a Chrome or Chromium: the example in a browser')
    parser.add_argument('--qt-prefix', type=Path, help='with --chrome: the Qt of its device')
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ninja', default='ninja')
    args = parser.parse_args()
    example = ROOT / 'examples/web_watch'
    shown = re.search(r'<!-- page:begin -->\n```cpp\n(.*?)```\n<!-- page:end -->', (example / 'README.md').read_text(encoding='utf-8'), re.S)
    runs = re.search(r'// readme:begin\n(.*?)// readme:end\n', (example / 'Page.hpp').read_text(encoding='utf-8'), re.S)
    if not shown or not runs or shown[1].strip() != runs[1].strip():
        raise SystemExit('The Page of examples/web_watch/README.md is not the one of Page.hpp')
    out = args.build_dir.resolve()
    if out == ROOT or (ROOT in out.parents and (ROOT / 'build') not in out.parents):
        parser.error('Use an output directory outside the checkout or under its ignored build/')
    out.mkdir(parents=True, exist_ok=True)
    compiler = shutil.which(args.cxx) or args.cxx
    node = shutil.which(args.node) or args.node

    if bool(args.chrome) != bool(args.qt_prefix):
        parser.error('--chrome and --qt-prefix go together')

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
    if args.tsc:
        page = out / 'page'
        for source, name in ((HERE / 'Page.ts', 'Page.ts'),
                             (ROOT / 'tests/codegen/goldens/tree/js/device.d.ts.golden', 'device.d.ts'),
                             *((ROOT / part, part) for part in (
                                 'web/push.d.ts', 'web/telemetry.d.ts', 'lib/client/web/Client.d.ts'))):
            (page / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, page / name)
        run([node, args.tsc, page / 'Page.ts', '--strict', '--noEmit', '--target', 'ES2022', '--module', 'ES2022',
             '--moduleResolution', 'bundler'], 'types')
    if args.chrome:
        prefix, qt = out / 'prefix', args.qt_prefix.resolve().as_posix()
        common = ['-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_CXX_COMPILER=' + Path(compiler).as_posix(),
                  '-DCMAKE_MAKE_PROGRAM=' + Path(shutil.which(args.ninja) or args.ninja).as_posix()]
        run([args.cmake, '-S', ROOT, '-B', out / 'sdk', *common, '-DTELEMETRY_COMPONENTS=device_server;resource_adapter',
             '-DCMAKE_INSTALL_PREFIX=' + prefix.as_posix()], 'configure-sdk')
        run([args.cmake, '--build', out / 'sdk', '--target', 'install', '-j', '2'], 'install-sdk')
        run([args.cmake, '-S', ROOT / 'examples/web_watch', '-B', out / 'web_watch', *common,
             '-DCMAKE_CXX_FLAGS=-Wall -Wextra -Werror', f'-DCMAKE_PREFIX_PATH={prefix.as_posix()};{qt}'], 'configure-example')
        run([args.cmake, '--build', out / 'web_watch', '-j', '2'], 'build-example')
        os.environ['PATH'] = str(args.qt_prefix.resolve() / 'bin') + os.pathsep + os.environ.get('PATH', '')
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as profile:
            text = run([node, HERE / 'Browser.mjs', out / 'web_watch' / ('web_watch' + ('.exe' if os.name == 'nt' else '')),
                        args.chrome, profile], 'browser')
        if not re.search(r'Web watch in a browser: \d+ checks, 0 failures', text):
            raise SystemExit('the browser said nothing:\n' + text)
        print(text.strip())


if __name__ == '__main__':
    main()

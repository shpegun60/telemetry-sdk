#!/usr/bin/env python3
"""The descriptors of every Model in the repository, and of random ones, byte for byte those of another revision.

For a change of how the library makes or keeps a description. The Models that stand at namespace scope in
examples/ and tests/ are marked in a copy of the sources, which is compiled twice, with this library and with
the one of --base; then the bytes behind each mark are compared. Whatever cannot be compiled here (a refused
case, a package that is missing) is listed, and a Model with options that none of the sources reached is an error.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import io
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile

import random_models

ROOT = random_models.ROOT
MODEL = re.compile(r'^(?:static |inline |constexpr )*constexpr (?:\w+::)*(?:Model|CatalogModel) (\w+)\{', re.M)
OPTION = re.compile(r'\)\s*\.(?:unit|range|defaultValue|step)\(|setting<')
LIBRARY = ('telemetry/', 'integration/', 'resource/', 'wire/', 'client/', 'common/')
# Sources that are nothing without a macro, or several programs in one.
DEFINES = {
    'examples/device_types/device.cpp': ['FIRMWARE=1', 'FIRMWARE=2'],
    'tests/core/value_limits/Producer.cpp': ['', 'TELEMETRY_VALUE_LIMITS=0'],
    'tests/device_server_buffers/Buffers.cpp': ['BUFFERS_CASE=%d BUFFERS_RX=2048 BUFFERS_TX=2048' % n for n in range(1, 8)],
    'tests/core/group_tree/DispatchSize.cpp': ['GROUP_TREE=1 DESCRIPTOR_SECTION=1', 'GROUP_TREE=0'],
    'tests/core/ids_and_slots/DescriptorSizeProbe.cpp': ['MODEL=0 FORM=0', 'MODEL=1 FORM=0'],
    'tests/modbus_map/Image.cpp': ['', 'WRONG_DESCRIPTOR', 'VARIANT=2', 'VARIANT=3', 'VARIANT=4'],
    'tests/modules/Probe.cpp': ['MODULE_CORE', 'MODULE_MODBUS_SERVER'],
    'examples/user_guide/OrdinaryClass.cpp': ['TELEMETRY_REQUIRE_NOEXCEPT=0'],
    'tests/core/ordinary_class/main.cpp': ['TELEMETRY_REQUIRE_NOEXCEPT=0'],
    'tests/core/qualification/Depth.cpp': ['DEPTH=8'],
    **{'tests/core/%s.cpp' % name: ['ROWS=32'] for name in ('qualification/Scale', 'scalability/Resources', 'traversal/Scale')},
    'examples/nucleo_h7s3l8/tests/Host.cpp': ['', 'TELEMETRY_NUCLEO_READ_MANY=1'],
    'examples/nucleo_h7s3l8/tests/MyDevice.cpp': [
        'TELEMETRY_NUCLEO_MY_DEVICE=1 TELEMETRY_REQUIRE_NOEXCEPT=0 TELEMETRY_NUCLEO_SLOW_SETTER_MS=0 MY_DEVICE_README_LINES=0'],
    'examples/nucleo_h7s3l8/tests/Showcase.cpp': [
        'TELEMETRY_NUCLEO_MY_DEVICE=1 TELEMETRY_REQUIRE_NOEXCEPT=0 TELEMETRY_NUCLEO_SLOW_SETTER_MS=0'],
}
FOLDERS = {'examples/nucleo_h7s3l8/tests/MyDevice.cpp': ['examples/nucleo_h7s3l8/my_device'],
           'examples/nucleo_h7s3l8/tests/Showcase.cpp': ['examples/nucleo_h7s3l8/showcase', 'examples/nucleo_h7s3l8/my_device']}


def end_of_declaration(text, brace):
    depth = 0
    for at in range(brace, len(text)):
        depth += {'{': 1, '}': -1}.get(text[at], 0)
        if depth == 0:
            return text.index(';', at) + 1
    raise ValueError('a Model without an end')


def mark_sources(folder):
    """The copy of the sources with each Model marked: {index: (file, name, whether it has options)}."""
    models = {}
    for path in sorted(folder.rglob('*.[ch]pp')):
        text = path.read_text(encoding='utf-8')
        for found in reversed(list(MODEL.finditer(text))):
            end = end_of_declaration(text, found.end() - 1)
            index = len(models) + 100000
            name = path.relative_to(folder).as_posix()
            models[index] = (name, found[1], bool(OPTION.search(text)))
            text = text[:end] + '\nMARK_MODEL(%d, %s)\n' % (index, found[1]) + text[end:]
        if 'MARK_MODEL(' in text:
            # After the last include that no #if holds, so that a source's own macros stand before it.
            first, depth, place = text.index('MARK_MODEL('), 0, None
            for found in re.finditer(r'^#(if|endif|include)\b.*$', text[:first], re.M):
                depth += {'if': 1, 'endif': -1}.get(found[1][:2] if found[1] == 'if' else found[1], 0)
                if found[1] == 'include' and depth == 0:
                    place = found.end()
            text = text[:place] + '\n#include <telemetry/descriptor/Descriptor.hpp>' + text[place:]
            path.write_text(text, encoding='utf-8')
    return models


def reaching(folder):
    """The .cpp files that have a marked Model or include one, however far."""
    text = {path: path.read_text(encoding='utf-8') for path in folder.rglob('*.[ch]pp')}
    names = {path.name for path, source in text.items() if 'MARK_MODEL(' in source}
    while True:
        more = {path.name for path, source in text.items()
                if any(Path(name).name in names and not name.startswith(LIBRARY)
                       for name in re.findall(r'^\s*#include ["<]([^">]+)[">]', source, re.M))}
        if more <= names:
            return sorted(path for path in text if path.suffix == '.cpp' and path.name in names)
        names |= more


def main():
    arguments = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    arguments.add_argument('--base', required=True, help='the revision whose library is compared with')
    arguments.add_argument('--cxx', default='g++')
    arguments.add_argument('--build-dir', type=Path, required=True)
    arguments.add_argument('--random', type=int, default=400, help='how many random Models')
    arguments.add_argument('--jobs', type=int, default=4)
    arguments.add_argument('--include', action='append', default=[], help='a folder more, such as of Qt or of COBS')
    args = arguments.parse_args()
    out = args.build_dir.resolve()
    if out.exists() and any(out.iterdir()):
        arguments.error('Use a fresh build directory')
    archive = subprocess.run(['git', 'archive', args.base, 'lib'], cwd=ROOT, check=True, capture_output=True).stdout
    tarfile.open(fileobj=io.BytesIO(archive)).extractall(out / 'base', filter='data')
    for name in ('tests', 'examples'):
        shutil.copytree(ROOT / name, out / 'src' / name)
    # Nothing of the library here: a source sets the library's switches before it includes that.
    mark = re.sub(r'#include <telemetry[^\n]*\n', '', random_models.MARKED)
    (out / 'mark.hpp').write_text(mark, encoding='utf-8')
    models = mark_sources(out / 'src')
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    env = dict(os.environ, PATH=str(compiler.parent) + os.pathsep + os.environ.get('PATH', ''))
    libraries = {'now': ROOT / 'lib', 'base': out / 'base/lib'}

    def compile_one(job):
        source, define, library = job
        name = source.relative_to(out / 'src').as_posix()
        folders = [out / 'src/examples/nucleo_h7s3l8/tests/fake_hal',
                   *(out / 'src' / folder for folder in FOLDERS.get(name, [])),
                   *(parent for parent in source.parents if out / 'src' in [parent, *parent.parents])]
        lib = libraries[library]
        stem = out / library / re.sub(r'\W+', '-', name + ' ' + define)
        stem.parent.mkdir(exist_ok=True)
        command = [compiler, '-std=c++20', '-O0', '-w', '-DQT_NO_KEYWORDS', '-c', source, '-o', stem.with_suffix('.o'),
                   '-include', out / 'mark.hpp', *('-D' + macro for macro in define.split()),
                   *('-I' + str(folder) for folder in [lib, lib / 'boost_pfr/include', lib / 'magic_enum', lib / 'delegate',
                                                       *folders, *args.include])]
        result = subprocess.run(list(map(str, command)), env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                encoding='utf-8', errors='replace')
        if result.returncode:
            stem.with_suffix('.log').write_text(result.stdout, encoding='utf-8')
            return job, None
        return job, random_models.marks(stem.with_suffix('.o'))

    jobs = [(source, define, library) for source in reaching(out / 'src')
            for define in DEFINES.get(source.relative_to(out / 'src').as_posix(), ['']) for library in libraries]
    with ThreadPoolExecutor(args.jobs) as pool:
        results = dict(pool.map(compile_one, jobs))
    problems, reached, bytes_compared = [], set(), 0
    for source, define, library in jobs:
        if library != 'now':
            continue
        now, base = results[source, define, 'now'], results[source, define, 'base']
        label = source.relative_to(out / 'src').as_posix() + (' ' + define if define else '')
        if (now is None) != (base is None):
            problems.append(label + ': compiles with one of the libraries only')
        elif now is None:
            print('not compiled: ' + label)
        elif now != base:
            problems.append(label + ': other bytes, ' + ', '.join(
                models[index][1] for index in now if now[index] != base.get(index)))
        else:
            reached |= now.keys()
            bytes_compared += sum(map(len, now.values()))
    for index, (name, model, options) in sorted(models.items()):
        if index not in reached:
            print('not reached: %s %s' % (name, model) + (', which has options' if options else ''))
            if options and 'Negative' not in name:
                problems.append('%s: its %s was not compared' % (name, model))
    flags = ['-std=c++20', '-w', '-Ilib', '-Ilib/boost_pfr/include', '-Ilib/magic_enum']
    counted = {}
    for library, root in (('now', ROOT), ('base', out / 'base')):
        counted[library] = random_models.check(compiler, flags, out / 'random' / library, args.random, jobs=args.jobs,
                                               root=root, env=env)
    for path in sorted((out / 'random/now').glob('*.o')):
        if random_models.marks(path) != random_models.marks(out / 'random/base' / path.name):
            problems.append('random ' + path.name + ': other bytes')
    print('%d of %d Models of the repository and %d random ones have the same descriptors (%d bytes)' % (
        len(reached), len(models), counted['now'][0], bytes_compared))
    if problems:
        raise SystemExit('\n'.join(problems))


if __name__ == '__main__':
    main()

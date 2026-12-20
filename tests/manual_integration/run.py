#!/usr/bin/env python3
"""The file list for a project without CMake, checked by building from it alone.

CMake installs share/telemetry/manual-integration/manual-integration.json, the list of
sources, include directories and definitions per component. This check installs the SDK
with every component that is not for a computer, then compiles and links a program for
Cortex-M7 with arm-none-eabi-g++ and no CMake, from that list only: a source file the
list does not name is a link error, an include directory it does not name a compile
error. Negative controls prove it: the same build with one source, and with each
include directory, left out of the list must fail. The list of the `device` component
must also be exactly the files lib/telemetry/DeviceSources.cpp includes.
Authors: Ruslan Kovtun (shpegun60), codexAi. MIT."""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
PROGRAMS = {'device': ROOT / 'tests/component_sets/Device.cpp'}
CPU = ['-mcpu=cortex-m7', '-mthumb', '-mfpu=fpv5-d16', '-mfloat-abi=hard']
LINK = ['-specs=nano.specs', '-specs=nosys.specs', '-nostartfiles', '-Wl,-e,main', '-Wl,--gc-sections']


def run(command, cwd, log):
    result = subprocess.run([str(item) for item in command], cwd=cwd, text=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=900)
    log.write(f'COMMAND {[str(item) for item in command]}\nEXIT {result.returncode}\n{result.stdout}\n')
    return result


def components_for_computers_excluded():
    """Every component Modules.cmake knows that does not need Qt, read from its own list."""
    text = (ROOT / 'cmake/Modules.cmake').read_text(encoding='utf-8')
    names = re.search(r'set\(_telemetry_modules([^)]*)\)', text).group(1).split()
    return [name for name in names if not name.startswith('qt_')]


def flags_for(cxx, entry, drop_include=None):
    includes = [f'-I{ROOT / path}' for path in entry['include_directories'] if path != drop_include]
    defines = [f'-D{item}' for item in entry['definitions']]
    return [cxx, '-std=' + entry['language_standard'], '-Os', '-Wall', '-Wextra', '-Werror',
            '-ffunction-sections', '-fdata-sections', '-fno-exceptions', '-fno-rtti',
            '-DTINY_DELEGATE_ENABLE_HEAP_FALLBACK=0', *CPU, *includes, *defines]


def compile_all(flags, files, out, log):
    """Compile every file with `flags`; returns (objects, failed result or None)."""
    objects = []
    for source in files:
        target = out / (re.sub(r'[^A-Za-z0-9]', '_', source.relative_to(ROOT).as_posix()) + '.o')
        result = run([*flags, '-c', source, '-o', target], out, log)
        if result.returncode:
            return objects, result
        objects.append(target)
    return objects, None


def link(cxx, objects, out, log):
    return run([cxx, *CPU, *LINK, *objects, '-o', out / 'image.elf'], out, log)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--cxx', default='arm-none-eabi-g++')
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--list-file', type=Path,
                        help='Use this JSON instead of the installed one: a hand-damaged copy must make the check fail')
    args = parser.parse_args()
    out = args.build_dir.resolve()
    if out == ROOT or ROOT in out.parents:
        parser.error('Use an output directory outside the checkout')
    if out.exists() and any(out.iterdir()):
        parser.error('Use a fresh empty output directory; nothing is deleted')
    out.mkdir(parents=True, exist_ok=True)
    cxx = shutil.which(args.cxx) or args.cxx
    components = components_for_computers_excluded()
    report = {}
    with (out / 'manual-integration.log').open('w', encoding='utf-8') as log:
        # The generated list, from an installation with every component for a microcontroller.
        configure = run([args.cmake, '-S', ROOT, '-B', out / 'sdk', '-G', 'Ninja',
                         '-DTELEMETRY_COMPONENTS=' + ';'.join(components),
                         '-DCMAKE_INSTALL_PREFIX=' + str(out / 'prefix')], out, log)
        if configure.returncode:
            raise SystemExit('configure failed:\n' + configure.stdout[-4000:])
        install = run([args.cmake, '--build', out / 'sdk', '--target', 'install'], out, log)
        if install.returncode:
            raise SystemExit('install failed:\n' + install.stdout[-4000:])
        directory = out / 'prefix/share/telemetry/manual-integration'
        listing = json.loads((args.list_file or directory / 'manual-integration.json').read_text(encoding='utf-8'))
        if not (directory / 'manual-integration.md').is_file():
            raise SystemExit('the readable table was not installed')
        entries = listing['components']
        for name in components:
            if name not in entries or not entries[name]['for_microcontroller']:
                raise SystemExit(f'{name}: no usable entry in the generated list')
            entry = entries[name]
            for path in entry['sources'] + entry['include_directories']:
                if not (ROOT / path).exists():
                    raise SystemExit(f'{name}: {path} does not exist in the source tree')
        for name, entry in entries.items():
            if name.startswith('qt_') or any(need.startswith('qt_') for need in entry['needs']):
                raise SystemExit(f'{name}: a Qt component is in the list for a microcontroller build')
        for program, program_source in PROGRAMS.items():
            entry = entries[program]
            directory = out / program
            directory.mkdir()
            files = [program_source, *[ROOT / name for name in entry['sources']]]
            objects, failed = compile_all(flags_for(cxx, entry), files, directory, log)
            result = failed or link(cxx, objects, directory, log)
            if result.returncode:
                raise SystemExit(f'{program}: the build from the list failed:\n' + result.stdout[-6000:])
            report[program] = {'sources': len(entry['sources']), 'image': (directory / 'image.elf').stat().st_size,
                               'without_source': {}}
            print(f'{program}: compiled and linked from the list alone', flush=True)
            # Negative control 1: the list without one source must not link (or, if this
            # program never calls into that source, it is reported, not counted).
            for index, name in enumerate(entry['sources']):
                control = out / f'{program}-without-source-{index}'
                control.mkdir()
                kept = [obj for obj, file in zip(objects, files) if file != ROOT / name]
                outcome = 'fails' if link(cxx, kept, control, log).returncode else 'still links'
                report[program]['without_source'][name] = outcome
            required = [name for name, outcome in report[program]['without_source'].items() if outcome == 'fails']
            if not required:
                raise SystemExit(f'{program}: no source is needed by the program; the check proves nothing')
            # Negative control 2: the list without one include directory must not compile.
            for index, name in enumerate(entry['include_directories']):
                control = out / f'{program}-without-include-{index}'
                control.mkdir()
                _, failed = compile_all(flags_for(cxx, entry, drop_include=name), files, control, log)
                if not failed:
                    raise SystemExit(f'{program}: building without include directory {name} did not fail')
            print(f'{program}: without any one listed include directory it fails to compile; without one source, '
                  f'{len(required)} of {len(entry["sources"])} fail to link', flush=True)
        # The hand-written unity file has to agree with the generated list.
        unity = (ROOT / 'lib/telemetry/DeviceSources.cpp').read_text(encoding='utf-8')
        included = sorted((ROOT / 'lib/telemetry' / item).resolve().relative_to(ROOT).as_posix()
                          for item in re.findall(r'#include "([^"]+\.cpp)"', unity))
        if included != entries['device']['sources']:
            raise SystemExit('lib/telemetry/DeviceSources.cpp differs from the generated list of `device`:\n'
                             f'{included}\n{entries["device"]["sources"]}')
        print('list: ' + str(len(components)) + ' components, DeviceSources.cpp agrees', flush=True)

    (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('manual integration: passed')


if __name__ == '__main__':
    main()

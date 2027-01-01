#!/usr/bin/env python3
"""The types of a device in a Qt program, over the installed SDK: a device with another
description is refused as a whole, what is otherwise in it is said, the typed device reads,
writes and calls, a mistake does not compile, and the build makes the types and names the
places that use what changed. Localhost sockets only, no board. MIT."""
import argparse
import hashlib
import itertools
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
# What has to be said of each file in errors/, in GCC's words or in Clang's.
ERRORS = {
    'name': r"no member named .Temprature.(?: in .+)?; did you mean .Temperature.",
    'path': r"no matching (?:member )?function for call",
    'read_only': r"no member named .write.",
    'read_only_path': r"no matching (?:member )?function for call",
    'fraction': r"This Field holds whole numbers, and the value given may have a fraction",
    'wide_real': r"not (?:usable in )?a constant expression",
    'wide_whole': r"not (?:usable in )?a constant expression",
    'too_large': r"thisFieldCannotHoldThatNumber",
    'not_a_bool': r"no matching (?:member )?function for call",
    'another_type': r"no matching (?:member )?function for call",
    'command': r"no member named .read.",
    'answer': r"no matching (?:member )?function for call",
}


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--qt-prefix', default='')
    parser.add_argument('--cxx', default='g++')
    parser.add_argument('--cmake', default='cmake')
    parser.add_argument('--ninja', default='ninja')
    parser.add_argument('--jobs', default='2')
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    out = args.build_dir.resolve()
    if out == ROOT or ROOT in out.parents or out in ROOT.parents:
        parser.error('Use a dedicated external output directory')
    if out.exists() and (not out.is_dir() or any(out.iterdir())):
        parser.error('Use a fresh empty output directory; nothing is deleted')
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    cmake = Path(shutil.which(args.cmake) or args.cmake).absolute()
    ninja = Path(shutil.which(args.ninja) or args.ninja).absolute()
    for tool in (compiler, cmake, ninja):
        if not tool.is_file():
            parser.error('Missing tool: ' + str(tool))
    # The compiler's words in English; Qt says a line of its own about a locale without UTF-8.
    env = dict(os.environ, PYTHONDONTWRITEBYTECODE='1', LC_ALL='C.UTF-8',
               ASAN_OPTIONS='detect_leaks=1:halt_on_error=1',
               UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')
    env['PATH'] = os.pathsep.join([str(compiler.parent),
        *([str(Path(args.qt_prefix) / 'bin')] if args.qt_prefix else []), env.get('PATH', '')])
    report = dict(passed=False, hardware=False, sockets='ephemeral localhost only', commands=[], executions={},
                  tools={p.name: digest(p) for p in (compiler, cmake, ninja)})

    def run(name, command, timeout=900, fails=False, cwd=out, more=None):
        started = time.monotonic()
        result = subprocess.run(list(map(str, command)), env=env | (more or {}), cwd=cwd, encoding='utf-8', errors='replace',
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        log = out / (name + '.log')
        log.write_text(result.stdout, encoding='utf-8')
        report['commands'].append(dict(name=name, command=list(map(str, command)), returncode=result.returncode,
                                       seconds=time.monotonic() - started, log=log.name, sha256=digest(log)))
        if bool(result.returncode) != fails:
            raise RuntimeError(name + (' did not fail:\n' if fails else ' failed:\n') + result.stdout[-14000:])
        print(name + (': failed, as it has to' if fails else ': passed'), flush=True)
        return result.stdout

    def need(condition, words, text=''):
        report['executions']['build'] = report['executions'].get('build', 0) + 1
        if not condition:
            raise RuntimeError(words + (':\n' + text[-6000:] if text else ''))

    # With the library's own bounds as well: a read past a part of a description may stay inside the whole.
    flags = '-fsanitize=address,undefined -fno-omit-frame-pointer -D_GLIBCXX_ASSERTIONS' if args.sanitize else ''
    common = ['-G', 'Ninja', '-DCMAKE_CXX_COMPILER=' + str(compiler), '-DCMAKE_MAKE_PROGRAM=' + str(ninja),
              '-DPython3_EXECUTABLE=' + sys.executable]
    if args.sanitize:
        common += ['-DCMAKE_CXX_FLAGS=' + flags, '-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined']
    suffix = '.exe' if os.name == 'nt' else ''
    try:
        prefix = out / 'prefix'
        run('package-configure', [cmake, '-S', ROOT, '-B', out / 'package', *common, '-DCMAKE_BUILD_TYPE=Release',
            '-DTELEMETRY_COMPONENTS=qt_connection;qt_device_server', '-DCMAKE_DISABLE_FIND_PACKAGE_Qt6SerialPort=ON',
            '-DCMAKE_INSTALL_PREFIX=' + str(prefix), *(['-DCMAKE_PREFIX_PATH=' + args.qt_prefix] if args.qt_prefix else [])])
        run('package-install', [cmake, '--build', out / 'package', '--target', 'install', '-j' + args.jobs])
        relocated = out / 'relocated-prefix'
        prefix.rename(relocated)
        search = '-DCMAKE_PREFIX_PATH=' + str(relocated) + (';' + args.qt_prefix if args.qt_prefix else '')

        # The session and the differences, with the devices in the same program.
        consumer = out / 'consumer'
        shutil.copytree(HERE, consumer, ignore=shutil.ignore_patterns('__pycache__'))
        run('consumer-configure', [cmake, '-S', consumer, '-B', out / 'consumer-build', *common,
                                   '-DCMAKE_BUILD_TYPE=Release', search])
        run('consumer-build', [cmake, '--build', out / 'consumer-build', '-j' + args.jobs])

        def execute(folder, target, pattern, floor):
            found = re.findall(pattern, run(target + '-execute', [out / folder / (target + suffix)], 180))
            if len(found) != 1 or int(found[0]) < floor:
                raise RuntimeError('Missing maintained nonzero check count: ' + target)
            report['executions'][target] = int(found[0])
        execute('consumer-build', 'changes', r'Changes: (\d+) checks, 0 failures', 24)
        execute('consumer-build', 'refusal', r'Refusal: (\d+) checks, 0 failures', 200)
        descriptions = out / 'descriptions'
        descriptions.mkdir()
        run('descriptions', [out / 'consumer-build' / ('changes' + suffix), '--write', descriptions])
        same_words(descriptions, lambda a, b: run(f'changes-{a.stem}-{b.stem}', [
            out / 'consumer-build' / ('changes' + suffix), a, b]), need)
        random_pairs(out / 'pairs.bin', lambda file: run('changes-pairs', [
            out / 'consumer-build' / ('changes' + suffix), '--pairs', file]), need)

        typed = consumer / 'typed'
        for place, name in (('two/thermostat', 'right'), ('two/pump', 'pump'), ('one', 'right'), ('awkward', 'awkward')):
            (typed / place).mkdir(parents=True)
            shutil.copy2(descriptions / (name + '.bin'), typed / place / 'descriptor.bin')
        run('typed-configure', [cmake, '-S', typed, '-B', out / 'typed-build', *common,
                                '-DCMAKE_BUILD_TYPE=Debug', search])
        run('typed-build', [cmake, '--build', out / 'typed-build', '-j' + args.jobs])
        execute('typed-build', 'typed', r'Typed: (\d+) checks, 0 failures', 90)
        said = run('words-execute', [out / 'typed-build' / ('words' + suffix)], 60)
        need(said.split('\n')[:2] == ['not connected to a device'] * 2, "a group called signals", said)
        run('awkward-execute', [out / 'typed-build' / ('awkward' + suffix)], 60)
        libraries_with_types(out, (descriptions / 'right.bin').stat().st_size, cmake, run, need, suffix)
        written = {path.stem for path in (HERE / 'typed/errors').glob('*.cpp')}
        need(written == set(ERRORS), 'errors/ and this list differ')
        for name, words in ERRORS.items():
            text = run('error-' + name, [cmake, '--build', out / 'typed-build', '--target', 'error_' + name], fails=True)
            lines = (HERE / f'typed/errors/{name}.cpp').read_text(encoding='utf-8').splitlines()
            line = next(number for number, row in enumerate(lines, 1) if row.endswith('// here'))
            need(re.search(words, text), f'{name}: the reason is not said', text)
            need(re.search(rf'errors[/\\]{name}\.cpp:{line}:', text), f'{name}: the line is not named', text)

        life_of_a_project(out, descriptions, relocated, args.qt_prefix, cmake, common, search, run, need, suffix)
        installed_generator(out, descriptions, relocated, run, need)
        example(out, cmake, common, search, env, run, need, suffix)
        report['passed'] = True
    except BaseException as error:
        report['error'] = str(error)
        raise
    finally:
        (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')


def libraries_with_types(out, size, cmake, run, need, suffix):
    """A library brings its types into the program that links it, in whatever way; where it cannot, the
    first connection says so. Each line is a part of a program, its sets and how a connection begins."""
    has, lacks = f'one {size} | begins', re.compile(r'\| This program was built with the types of its device, and they did not')
    ways = ('directly', 'private', 'public', 'interface', 'chain', 'several_ways', 'plain', 'objects', 'objects_between',
            'objects_as_sources', 'typed_by_file')
    for way in ways:
        said = run('kit-' + way, [out / 'typed-build' / f'kit_{way}{suffix}'], 60)
        need(said.splitlines() == ['program | ' + has, 'kit | ' + has], f'the types of a library, {way}', said)
    said = run('kit-by-file', [out / 'typed-build' / ('kit_by_file' + suffix)], 60)
    need(len(lacks.findall(said)) == 2 == len(said.splitlines()), 'types that are left out are told of', said)
    # Whether a shared library and its program see one list of sets is the platform's; a connection is held or refused.
    # Both have a copy of the SDK, which is the point of the case and what the sanitizer would end it for.
    said = run('kit-shared', [out / 'typed-build' / ('kit_shared' + suffix)], 60, more=dict(
        ASAN_OPTIONS='detect_leaks=1:halt_on_error=1:detect_odr_violation=0'))
    rows = said.splitlines()
    need(len(rows) == 2 and rows[1] == 'kit | ' + has and (rows[0] == 'program | ' + has or lacks.search(rows[0])),
         'the types of a shared library', said)
    said = run('kit-left-out', [cmake, '--build', out / 'typed-build', '--target', 'left_out'], fails=True)
    need('isAPartOfThisProgram' in said, 'typed code does not link without the description', said)


def same_words(descriptions, lines, need):
    """The program and the build say what is otherwise in the same words."""
    from tools.telemetry_codegen.changes import changes, line
    from tools.telemetry_codegen.schema import load_schema
    schemas = {path: load_schema(path.read_bytes()) for path in sorted(descriptions.glob('*.bin'))}
    several = 0
    for a, b in itertools.permutations(schemas, 2):
        built = [line(row) for row in changes(schemas[a], schemas[b])]
        shown = lines(a, b).splitlines()
        need(built and built == shown, f'{a.stem} and {b.stem} are told apart in other words',
             '\n'.join(('program:', *shown, 'build:', *built)))
        several += len(built)
    need(several > 300, 'too few changes compared')


def random_pairs(file, lines, need):
    """A thousand pairs whose types, sizes, counts and nesting changed under names that stayed: the program
    and the build say the same of each, and nothing that did not change."""
    from tools.telemetry_codegen.changes import changes, line
    from tools.telemetry_codegen.schema import load_schema
    import pairs
    made = list(pairs.pairs(1000, 'device types'))
    pairs.write(file, made)
    told = re.split(r'^# ', lines(file), flags=re.M)[1:]
    need(len(told) == len(made), 'not every pair was compared')
    several, orders, standing = 0, [], 0
    for number, ((was, now), shown) in enumerate(zip(made, told)):
        problem, *shown = shown.splitlines()
        rows = changes(load_schema(was), load_schema(now))
        built = [line(row) for row in rows]
        need(not problem and shown == built, f'pair {number} is told apart in other words',
             '\n'.join((f'program: {problem}', *shown, 'build:', *built)))
        untrue = [line(row) for row in rows if row.what not in ('added', 'gone', 'other') and row.was == row.now]
        need(not untrue, f'pair {number}: told as changed, and is as it was', '\n'.join(untrue))
        several += len(built)
        orders += [row.was for row in rows if row.what == 'order']
        standing += sum(bool(row.stands_before) for row in rows)
    need(standing > 500, 'too few members that stand before another')
    need(several > 4000 and len(orders) > 200 and sum('...' in each for each in orders) > 50, 'too few changes made')


def places(project, mark):
    """file:line of every line of the project's files that ends with the mark."""
    return {f'{path.name}:{number}' for path in project.iterdir() if path.suffix in ('.cpp', '.hpp', '.qml')
            for number, row in enumerate(path.read_text(encoding='utf-8').splitlines(), 1) if row.endswith(mark)}


def life_of_a_project(out, descriptions, relocated, qt, cmake, common, search, run, need, suffix):
    # A folder with a space, as people have them.
    project = out / 'my project' / 'Thermostat'
    shutil.copytree(HERE / 'project', project)
    build = out / 'my project' / 'build'
    description = project / 'device/descriptor.bin'
    configure = [cmake, '-S', project, '-B', build, *common, '-DCMAKE_BUILD_TYPE=Debug', search]
    before = {path.name: path.read_bytes() for path in project.iterdir()}

    def put(name):
        description.parent.mkdir(exist_ok=True)
        shutil.copyfile(descriptions / (name + '.bin'), description)

    def built(name, fails=False):
        text = run('project-' + name, [cmake, '--build', build], fails=fails)
        return text, {(f'{Path(file).name}:{line}', words) for file, line, words in
                      re.findall(r'^(.+?):(\d+): warning: (.+)$', text, re.M)}

    def sets(name):
        return run('project-run-' + name, [build / ('app' + suffix)], 60).split()

    # Without a description: by name, and nobody asks for Python.
    text = run('project-by-name', [*configure, '-DPython3_EXECUTABLE=' + str(out / 'no-python')])
    need('no device/descriptor.bin, so values are used by name' in text, 'by name', text)
    built('build-by-name')
    need(sets('by-name') == ['sets'], 'a program without types has none')
    # The folder put in: with no Python the configuring stops and says what to do.
    put('right')
    text = run('project-no-python', [*configure, '-DPython3_EXECUTABLE=' + str(out / 'no-python')], fails=True)
    flat = ' '.join(text.split())
    need(str(description).replace('\\', '/') in flat and 'python.org/downloads' in flat and 'by name' in flat and
         'Python 3.10 or newer' in flat, 'what no Python means', text)
    run('project-configure', configure)

    # Only the folder came: the build has the types, and names what the description lacks.
    text, warned = built('types')
    need({place for place, _ in warned} == places(project, '// lacks') and
         {words for _, words in warned} == {'the device has nothing at "room/Temprature"',
                                            'the device has nothing at "room/Limits"'}, 'names it lacks', text)
    size = str((descriptions / 'right.bin').stat().st_size)
    need(sets('types') == ['sets', 'app', size], 'the types are in the program')
    need('no work to do' in built('nothing')[0], 'nothing changed and something was built')
    need(before == {path.name: path.read_bytes() for path in project.iterdir() if path.is_file()},
         'a file of the project was changed')

    # Another unit: no compiler sees it, the build names the places, and says it once it was built.
    put('kelvin')
    text, warned = built('kelvin')
    unit = 'room/Limit is in K now, was in \u00b0C'
    need({place for place, words in warned if words == unit} == places(project, '// changed: room/Limit'),
         'the places of another unit', text)
    need(any('has the range 278 to 303 now, was 5 to 30' in words for _, words in warned), 'another range', text)
    text, warned = built('kelvin-again')
    need(unit not in text, 'it was built, and is said again', text)
    need('no work to do' in built('kelvin-nothing')[0], 'the names are looked at with nothing changed')

    # Typed C++ and a Field with another name: it does not build there, and what changed is
    # said at every build until one succeeds.
    typed = project / 'Typed.cpp'
    typed.write_text('#include <app/Device.hpp>\n\nvoid colder(const app::Device& device, QObject* window)\n{\n'
                     '\tdevice.room.Limit.write(window, 280.0F);\n'
                     '\tdevice.room.Temperature.read(window, [](const auto&) {});\n}\n', encoding='utf-8')
    run('project-configure-typed', configure)
    built('typed')
    put('renamed')
    for turn in ('first', 'second'):
        text, warned = built('renamed-' + turn, fails=True)
        need(re.search(r"Typed\.cpp:6:.*no member named .Temperature.", text), 'the place in typed C++', text)
        need(('Typed.cpp:5', 'room/Limit is in \u00b0C now, was in K') in warned and
             ('Main.qml:5', 'the device has nothing at "room/Temperature"') in warned, 'the places of QML and C++', text)
    typed.write_text(typed.read_text(encoding='utf-8').replace('.Temperature', '.AirTemperature'), encoding='utf-8')
    need('is in \u00b0C now' in built('renamed-mended')[0], 'said at the build that succeeds')
    need('is in \u00b0C now' not in built('renamed-after')[0], 'said after the build that succeeded')

    # Cleaned, and the types made anew.
    run('project-clean', [cmake, '--build', build, '--target', 'clean'])
    built('after-clean')

    # A program for somebody else does not know the project's folder; one that is worked on does.
    def knows(folder):
        return str(description).replace('\\', '/').encode() in (folder / ('app' + suffix)).read_bytes()
    need(knows(build), 'the project\'s file in a Debug build')
    release = out / 'my project' / 'release'
    run('project-release-configure', [cmake, '-S', project, '-B', release, *common, '-DCMAKE_BUILD_TYPE=Release', search])
    run('project-release-build', [cmake, '--build', release])
    need(not knows(release), 'the project\'s file in a Release build')

    # The folder taken away: typed C++ needs it, the rest goes on.
    shutil.rmtree(description.parent)
    need('Device.hpp' in built('taken-away', fails=True)[0], 'typed C++ without types')
    typed.unlink()
    run('project-configure-by-name', configure)
    built('by-name-again')
    need(sets('by-name-again') == ['sets'], 'types are left behind')
    put('right')
    built('types-again')
    need(sets('types-again') == ['sets', 'app', size], 'a folder that was put in is found by the build')
    shutil.rmtree(description.parent)

    # Two sets in a call each, and once more both in one call, which adds nothing; and one name for two.
    file = project / 'CMakeLists.txt'
    lines = file.read_text(encoding='utf-8')
    for name, source in (('kitchen', 'right'), ('hall', 'grown')):
        (project / 'rooms' / name).mkdir(parents=True)
        shutil.copyfile(descriptions / (source + '.bin'), project / 'rooms' / name / 'descriptor.bin')
    calls = 'telemetry_device_types(app FOLDER rooms/kitchen)\ntelemetry_device_types(app FOLDER rooms/hall/)'
    file.write_text(lines.replace('telemetry_device_types(app)', calls + '\ntelemetry_device_types(app FOLDER rooms)'),
                    encoding='utf-8')
    built('two-calls')
    need(sets('two-calls')[1::2] == ['hall', 'kitchen'], 'a call for each device')
    for mistake, call, words in (
            ('same-name', calls + '\ntelemetry_device_types(app FOLDER rooms/hall NAME kitchen)',
             'two sets of types would be called kitchen'),
            ('no-target', 'telemetry_device_types(nobody)', 'there is no such target yet'),
            ('misspelt', 'telemetry_device_types(app FOLDERS rooms)', 'not understood: FOLDERS;rooms'),
            ('one-name-for-two', 'telemetry_device_types(app FOLDER rooms NAME house)', 'NAME is for one description'),
            ('bad-name', 'telemetry_device_types(app FOLDER rooms/hall NAME my-hall)', 'cannot be the name')):
        file.write_text(lines.replace('telemetry_device_types(app)', call), encoding='utf-8')
        text = run('project-' + mistake, configure, fails=True)
        need(words in ' '.join(text.split()), mistake, text)

    # The SDK's own folder inside a project has the command too.
    file.write_text(lines.replace('telemetry_device_types(app)', 'telemetry_device_types(app FOLDER rooms/hall)'),
                    encoding='utf-8')
    text = run('project-sdk-inside', [cmake, '-S', project, '-B', out / 'my project' / 'inside', *common,
                                      '-DCMAKE_BUILD_TYPE=Debug', '-DSDK_SOURCE=' + str(ROOT),
                                      *(['-DCMAKE_PREFIX_PATH=' + qt] if qt else [])])
    need('types hall::Device from' in text, 'the SDK inside the project', text)


def marked(text, name, begin, end):
    found = re.findall(begin.format(name) + r'\n(.*?)' + end.format(name) + r'\n', text, re.S)
    if len(found) != 1:
        raise RuntimeError('expected one block called ' + name)
    return found[0]


def example(out, cmake, common, search, env, run, need, suffix):
    """examples/device_types, as its page says: the right firmware works, the next one is refused, and
    with the next one's description the renamed value does not compile."""
    source, page = ROOT / 'examples/device_types', (ROOT / 'doc/user/DeviceTypes.md').read_text(encoding='utf-8')
    for name, file in (('heating', 'Heating.hpp'), ('refused', 'main.cpp')):
        shown = marked(page, name, r'<!-- {}:begin -->\n```cpp', r'```\n<!-- {}:end -->')
        built = marked((source / file).read_text(encoding='utf-8'), name, r'// {}:begin', r'// {}:end')
        need(shown == built, f'doc/user/DeviceTypes.md and examples/device_types/{file} differ')
    folder, build = out / 'device-types', out / 'device-types-build'
    shutil.copytree(source, folder)
    flags = [flag + ' -Wall -Wextra -Werror' if flag.startswith('-DCMAKE_CXX_FLAGS=') else flag for flag in common]
    if flags == common:
        flags.append('-DCMAKE_CXX_FLAGS=-Wall -Wextra -Werror')
    run('example-configure', [cmake, '-S', folder, '-B', build, *flags, '-DCMAKE_BUILD_TYPE=Release', search])
    run('example-build', [cmake, '--build', build, '-j2'])
    description = folder / 'device/descriptor.bin'
    run('example-description', [build / ('firmware_1' + suffix), '--descriptor', out / 'firmware_1.bin'])
    need(description.read_bytes() == (out / 'firmware_1.bin').read_bytes(),
         'examples/device_types/device/descriptor.bin is not the description of firmware 1')

    def with_firmware(number, fails):
        device = subprocess.Popen([str(build / (f'firmware_{number}' + suffix)), '0'], env=env, encoding='utf-8',
                                  stdout=subprocess.PIPE)
        try:
            port = device.stdout.readline().split()[-1]
            return run(f'example-firmware-{number}', [build / ('thermostat' + suffix), '127.0.0.1', port], 60, fails)
        finally:
            device.kill()
            device.communicate()
    said = with_firmware(1, False)
    need(said.splitlines() == ['connected', '21.5 degC', 'done', '7'], 'the program with its firmware', said)
    said = with_firmware(2, True)
    readme = (source / 'README.md').read_text(encoding='utf-8')
    shown = [row[33:] for row in readme.split('Now stop it', 1)[1].split('```')[1].splitlines()[2:]]
    need(said.splitlines() == shown and said.strip() in page, 'the program with the next firmware', said)
    run('example-next-description', [build / ('firmware_2' + suffix), '--descriptor', description])
    text = run('example-next-build', [cmake, '--build', build], fails=True)
    rows = (source / 'Heating.hpp').read_text(encoding='utf-8').splitlines()
    lines = {words: [number for number, row in enumerate(rows, 1) if words in row] for words in (
        'room.Temperature', 'room.Limit')}
    need(re.search(rf"Heating\.hpp:{lines['room.Temperature'][0]}:.*no member named .Temperature.", text),
         'the renamed value does not compile', text)
    for number in lines['room.Limit']:
        need(re.search(rf'Heating\.hpp:{number}: warning: room/Limit is in K now, was in degC', text),
             'a place that uses the limit', text)


def installed_generator(out, descriptions, relocated, run, need):
    """The generator that came with qt_connection does all that the one in the repository does."""
    found = list(relocated.rglob('telemetry_codegen/__main__.py'))
    need(len(found) == 1, 'one code generator is installed')
    tool = [sys.executable, '-I', '-B', found[0].parent]
    folder = out / 'installed-generated'
    run('installed-generate', [*tool, 'generate', descriptions / 'right.bin', '--targets', 'cpp,js,ts', '--client-runtime',
                               '--qt-session', '--namespace', 'thermostat', '--output', folder])
    need((folder / 'cpp/thermostat/Device.hpp').is_file() and (folder / 'js/client.js').is_file(),
         'the generated files of the installed generator')
    # A serial port needs the pyserial that is installed beside it.
    run('installed-ports', [*tool, 'ports', '--json'])


if __name__ == '__main__':
    main()

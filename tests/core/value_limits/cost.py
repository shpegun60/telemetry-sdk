#!/usr/bin/env python3
"""What the options of a Field or a Command cost in flash on a Cortex-M7, and where the bytes are.

Builds a DeviceServer with one plain Field of a type, and beside it none, one or twenty more: plain,
or with an option each. Of the kind `command` it is twenty Commands, each with a function of its own. What such a model takes more than the one with as many plain Fields is the
option's. From one and twenty follows what is paid once and what for each Field. The linked image's symbols
say where the bytes are; what no symbol has are strings and the gaps between symbols. The program's own
variables are left out. Nothing is run.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[3]
CPU = ['-mcpu=cortex-m7', '-mthumb', '-mfpu=fpv5-d16', '-mfloat-abi=hard']
FLAGS = ['-std=c++20', '-DNDEBUG', '-fno-exceptions', '-fno-rtti', '-fno-threadsafe-statics', '-ffunction-sections',
         '-fdata-sections', '-Wall', '-Wextra', '-Werror', '-Ilib', '-Ilib/boost_pfr/include', '-Ilib/magic_enum']
MANY = 20

ARRAY = 'std::array<float, 64>'
TYPES = {'float': 'float', 'float[64]': ARRAY, 'struct': 'Settings', 'float[64] in a struct': 'Samples',
         'bool': 'bool', 'enum': 'Mode', 'u8': 'std::uint8_t', 'i16': 'std::int16_t', 'u32': 'std::uint32_t',
         'u64': 'std::uint64_t', 'double': 'double', 'float[4]': 'std::array<float, 4>',
         'float[16]': 'std::array<float, 16>', 'command': 'float'}
# An option as it is written after field("Name", variable); {n} is the Field's number.
OPTIONS = {
    'float': {
        'unit': '.unit("V")', 'range': '.range(0, 10)', 'default': '.defaultValue(1.5f)', 'step': '.step(0.5f)',
        'all four': '.range(0, 10).unit("V").defaultValue(1.5f).step(0.5f)',
        'decimals': '.decimals(1)', 'unit and decimals': '.unit("V").decimals(1)',
        'all four and decimals': '.range(0, 10).unit("V").defaultValue(1.5f).step(0.5f).decimals(1)',
        'check': '.check(&check)', 'onWrite': '.onWrite(&applied)',
        'setting': ('setting<0, 10>', ''), 'setting, ranges differ': ('setting<0, 10 + {n}>', '')},
    # A sentence of 38 bytes, and the question without one.
    'command': {'ask, 38 bytes': '.ask("All settings go back to the factory\'s.")', 'ask': '.ask()'},
    'float[64]': {
        'unit': '.unit("V")', 'range': '.range(0, 10)', 'default': '.defaultValue(' + ARRAY + '{{1.5f}})',
        'step': '.step(0.5f)', 'all four': '.range(0, 10).unit("V").defaultValue(' + ARRAY + '{{1.5f}}).step(0.5f)',
        'decimals': '.decimals(1)', 'unit and decimals': '.unit("V").decimals(1)',
        'check': '.check(&check)', 'onWrite': '.onWrite(&applied)',
        'setting': ('setting<0, 10>', ''), 'setting, ranges differ': ('setting<0, 10 + {n}>', '')},
    # A struct's limits belong to its type: every Field of the type has them.
    'struct': {'check': '.check(&check)', 'onWrite': '.onWrite(&applied)'},
    # Of the other types one option is enough: what the Model keeps is the same with each.
    'float[64] in a struct': {'check': '.check(&check)'},
    'bool': {'default': '.defaultValue(true)'}, 'enum': {'default': '.defaultValue(Mode::On)'},
}
MEMBERS = ('gain', 'offset', 'limit', 'period')
LIMITS = {
    'unit': ', '.join('telemetry::unit("%s", "V")' % name for name in MEMBERS),
    'range': ', '.join('telemetry::range("%s", 0, 10)' % name for name in MEMBERS),
    'default': 'telemetry::defaults()',
    'step': ', '.join('telemetry::step("%s", 1)' % name for name in MEMBERS),
    'decimals of three': ', '.join('telemetry::decimals("%s", 1)' % name for name in MEMBERS[:3])}
LIMITS['all four'] = ', '.join(LIMITS[name] for name in ('unit', 'range', 'default', 'step'))
LIMITS = {'struct': LIMITS, 'float[64] in a struct': {
    'unit': 'telemetry::unit("values", "V")',
    'range, unit, step': 'telemetry::range("values", 0, 10), telemetry::unit("values", "V"), telemetry::step("values", 0.5)'}}


# How the device serves its description: packed by the DeviceServer, or made piece by piece as it is read.
SERVED = {'packed': """ts::integration::tcp::DeviceServer<model, {.txBytes = 1024}> server;
std::array<std::byte, 512> frame;
int main()
{
	for (;;) {
		(void)server.receiveFrame(std::span<const std::byte>(frame).first(port & 511));
		for (const auto byte : server.outgoing(port))
			port = std::to_integer<std::uint32_t>(byte);
		server.sent();
	}
}
""", 'streamed': """inline constexpr ts::descriptor::Descriptor descriptor{model};
constexpr resource::telemetry::v3::DescriptorFile file{descriptor};
constexpr auto files = resource::filesystem(resource::file("/telemetry/descriptor.bin", file));
std::array<std::byte, 512> frame, reply;
alignas(8) std::array<std::byte, 1024> scratch;
int main()
{
	ts::Workspace workspace{scratch};
	const auto in = std::span<const std::byte>(frame).first(port & 511);
	for (;;) {
		port = resource::protocol::process(files.view(), in, reply).written;
		port = ts::readFieldEncoded(model.view(), port, reply, workspace).written;
		port = unsigned(ts::writeFieldEncoded(model.view(), port, in, workspace).dispatch);
	}
}
"""}


def options_of(kind):
    return OPTIONS.get(kind, {'step': '.step(1)'})


def source(kind, count, option=None, limits=None, served='packed'):
    """The program: a u32 and one plain Field of this kind, then count more with the option."""
    value = TYPES[kind]
    form, after = 'field', ''
    if option is not None:
        written = options_of(kind)[option]
        form, after = written if isinstance(written, tuple) else ('field', written)
    fields = ['ts::field("Beat", beat)', 'ts::field("Plain", plain)']
    fields += ['ts::command<&run<%d>>("F%02d")%s' % (n, n, after) if kind == 'command' else
               'ts::%s("F%02d", v[%d])%s' % (form.replace('{n}', str(n)), n, n, after) for n in range(count)]
    reflection = '' if limits is None else (
        'template<> struct telemetry::reflection::TypeReflection<' + value + '> {\n'
        '\tstatic constexpr auto limits = telemetry::memberLimits(' + LIMITS[kind][limits] + ');\n};\n')
    return '''#include <integration/telemetry/v3/DescriptorFile.hpp>
#include <resource/Resource.hpp>
#include <resource/protocol/Protocol.hpp>
#include <telemetry/Device.hpp>
#include <array>
#include <cstdint>
struct Settings { float gain = 1; float offset = 1; float limit = 1; std::uint32_t period = 1; };
struct Samples { std::array<float, 64> values; };
enum class Mode : std::uint8_t { Off, On };
''' + reflection + '''namespace ts = telemetry;
using Value = ''' + value + ''';
std::uint32_t beat;
Value plain, v[''' + str(max(count, 1)) + '''];
volatile std::uint32_t port;
ts::WriteResult check(const Value&) noexcept { return port ? ts::WriteResult::Busy : ts::WriteResult::Applied; }
void applied(const Value&) noexcept { port = 1; }
template<int N> void run() noexcept { port = N; }
inline constexpr ts::Model model{ts::group("device",
\t''' + ',\n\t'.join(fields) + ')};\n' + SERVED[served]


def place(name, letter):
    """Where a symbol's bytes are counted."""
    if letter in 'tTwW':
        return 'code'
    if letter in 'dD' and re.match(r'(v|plain|beat)\b', name):
        return 'variables'
    if name == 'model':
        return 'model'
    if 'packedDescriptor' in name or name == 'descriptor':
        return 'descriptor'
    return 'constants'


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--cxx', default='arm-none-eabi-g++')
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--optimization', default='-Os')
    parser.add_argument('--lto', action='store_true')
    parser.add_argument('--served', choices=SERVED, default='packed')
    parser.add_argument('--define', action='append', default=[], help='a macro for every source, as -D takes it')
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--types', nargs='+', choices=TYPES, default=list(TYPES))
    parser.add_argument('--options', nargs='+', metavar='OPTION', help='only these of the options, as the rows name them')
    args = parser.parse_args()
    for table in (OPTIONS, LIMITS) if args.options else ():
        for kind in table:
            table[kind] = {name: written for name, written in table[kind].items() if name in args.options}
    out = args.build_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    tool = lambda name: compiler.with_name(compiler.name.replace('g++', name))
    env = dict(os.environ, PATH=str(compiler.parent) + os.pathsep + os.environ.get('PATH', ''), LC_ALL='C')

    def run(command):
        result = subprocess.run(list(map(str, command)), cwd=ROOT, env=env, text=True, encoding='utf-8',
                                errors='replace', stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if result.returncode:
            raise RuntimeError(result.stdout[-6000:])
        return result.stdout

    flags = [*CPU, args.optimization, *FLAGS, *(['-flto'] if args.lto else []), *('-D' + macro for macro in args.define)]
    library = out / 'device.o'
    run([compiler, *flags, '-c', 'lib/telemetry/DeviceSources.cpp', '-o', library])

    def image(name, text):
        stem = out / re.sub(r'\W+', '-', name)
        stem.with_suffix('.cpp').write_text(text, encoding='utf-8')
        elf = stem.with_suffix('.elf')
        run([compiler, *flags, stem.with_suffix('.cpp'), library, '--specs=nano.specs', '--specs=nosys.specs',
             '-Wl,--gc-sections', '-Wl,-Map=' + str(stem.with_suffix('.map')), '-o', elf])
        sizes = run([tool('size'), elf]).splitlines()[1].split()
        bytes_of = dict(flash=int(sizes[0]) + int(sizes[1]), code=0, model=0, descriptor=0, constants=0, variables=0)
        symbols = {}
        for line in run([tool('nm'), '-S', '-C', elf]).splitlines():
            found = re.match(r'([0-9a-f]+) ([0-9a-f]+) ([a-zA-Z]) (.*)', line)
            if found and found[3] not in 'bB' and int(found[1], 16) not in symbols:
                symbols[int(found[1], 16)] = found[4]
                bytes_of[place(found[4], found[3])] += int(found[2], 16)
        bytes_of['flash'] -= bytes_of.pop('variables')
        bytes_of['strings'] = bytes_of['flash'] - sum(bytes_of[key] for key in ('code', 'model', 'descriptor', 'constants'))
        return name, bytes_of

    wanted = {}
    for kind in args.types:
        for count in (0, 1, MANY):
            wanted['%s, plain, %d' % (kind, count)] = source(kind, count, served=args.served)
        for option in options_of(kind):
            for count in (1, MANY):
                wanted['%s, %s, %d' % (kind, option, count)] = source(kind, count, option, served=args.served)
        for limits in LIMITS.get(kind, ()):
            for count in (1, MANY):
                wanted['%s, %s, %d' % (kind, limits, count)] = source(kind, count, limits=limits, served=args.served)
    with ThreadPoolExecutor(args.jobs) as pool:
        images = dict(pool.map(lambda item: image(*item), wanted.items()))

    keys = ('flash', 'code', 'model', 'descriptor', 'constants', 'strings')
    report = dict(compiler=run([compiler, '--version']).splitlines()[0], flags=flags, images=images, rows=[])
    print(report['compiler'], args.optimization, *(['-flto'] if args.lto else []), *args.define, args.served, sep=' | ')

    def row(name, one, many):
        """one and many: what 1 and MANY of them take more. Printed as once + each."""
        each = {key: (many[key] - one[key]) / (MANY - 1) for key in keys}
        report['rows'].append(dict(name=name, one=one, many=many, each=each))
        print('%-34s one %5d  twenty %6d | each %6.1f = %s' % (
            name, one['flash'], many['flash'], each['flash'],
            ' + '.join('%.1f %s' % (each[key], key) for key in keys[1:] if abs(each[key]) >= 0.05) or '0') +
            ' | once %d = %s' % (round(one['flash'] - each['flash']), ' + '.join(
                '%d %s' % (round(one[key] - each[key]), key) for key in keys[1:] if round(one[key] - each[key])) or '0'))

    def more(name, than):
        return {key: images[name][key] - images[than][key] for key in keys}

    for kind in args.types:
        print('\n' + kind)
        row('a plain ' + ('Command' if kind == 'command' else 'Field'), *(more('%s, plain, %d' % (kind, count), '%s, plain, 0' % kind) for count in (1, MANY)))
        if kind == 'float[64] in a struct' and 'float[64]' in args.types:
            print('the struct itself, once: %d' % (images[kind + ', plain, 0']['flash'] - images['float[64], plain, 0']['flash']))
        for option in [*options_of(kind), *LIMITS.get(kind, ())]:
            row(option, *(more('%s, %s, %d' % (kind, option, count), '%s, plain, %d' % (kind, count)) for count in (1, MANY)))
    (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
"""Random models with every option, held to an encoder that is not the library's.

Each model is a tree of groups with Fields of numbers, bools, enums, arrays, nested arrays and structs, on
variables, read-only or as a setting, with range(), unit(), defaultValue(), step() and decimals() in any order
and some written twice; the structs say limits of their members; some groups have a Command or a Service, which ask or do not. What the C++ descriptor carries has to be, byte for
byte, what this file makes of the same choices. The models are only compiled: marked() puts a packed
descriptor into the object file behind a mark, and marks() finds it there.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import random
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools'))
from telemetry_codegen import parser  # noqa: E402

MARK = b'telemetry-model!'
MARKED = '''#include <telemetry/Telemetry.hpp>
#include <telemetry/descriptor/Descriptor.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
template<std::uint32_t Index, std::size_t N>
consteval auto marked(const std::array<std::byte, N>& packed)
{
	std::array<std::byte, N + 24> out{};
	std::size_t at = 0;
	for (const char* c = "telemetry-model!"; *c != 0; ++c)
		out[at++] = static_cast<std::byte>(*c);
	for (const std::uint32_t number : {Index, static_cast<std::uint32_t>(N)})
		for (int i = 0; i < 4; ++i)
			out[at++] = static_cast<std::byte>(number >> (8 * i));
	for (const auto byte : packed)
		out[at++] = byte;
	return out;
}
#define MARK_MODEL(index, model) \\
	static constexpr ::telemetry::descriptor::Descriptor descriptorOf##index{model}; \\
	[[gnu::used]] static constexpr auto packedOf##index = \\
	    ::marked<index>(::telemetry::descriptor::packDescriptor<descriptorOf##index>());
'''


def marks(object_file):
    """{index: descriptor bytes} of an object file."""
    data, found, at = object_file.read_bytes(), {}, 0
    while (at := data.find(MARK, at)) >= 0:
        at += len(MARK)
        index, size = struct.unpack_from('<2I', data, at)
        found[index] = data[at + 8:at + 8 + size]
    return found


# C++ name, struct format, lowest and highest value.
INTEGERS = [('std::uint8_t', 'B'), ('std::int8_t', 'b'), ('std::uint16_t', 'H'), ('std::int16_t', 'h'),
            ('std::uint32_t', 'I'), ('std::int32_t', 'i'), ('std::uint64_t', 'Q'), ('std::int64_t', 'q')]
ENUMS = [('Mode', 'B', {'Idle': 0, 'Run': 1, 'Fault': 5}), ('Phase', 'h', {'Before': -7, 'After': 12})]
UNITS = ['V', 'Hz', '°C', 'V/V', 'counts', 'm/s²', 'x' * 32, '%']


class Number:
    def __init__(self, cxx, code):
        self.cxx, self.code, self.limitable, self.number = cxx, code, True, self
        self.floating = code in 'fd'
        bits = 8 * struct.calcsize(code)
        self.span = (0, 2 ** bits - 1) if code.isupper() else (-2 ** (bits - 1), 2 ** (bits - 1) - 1)

    def pick(self, rng, low=None, high=None):
        if self.floating:
            low, high = (-1000.0, 1000.0) if low is None else (low, high)
            value = rng.choice([low, high, rng.uniform(low, high), (low + high) / 2])
            return min(high, max(low, struct.unpack('<' + self.code, struct.pack('<' + self.code, value))[0]))
        low, high = self.span if low is None else (low, high)
        return rng.choice([low, high, rng.randint(low, high), min(high, max(low, rng.randint(-100, 100)))])

    def write(self, value):
        if self.floating:
            return value.hex() + ('f' if self.code == 'f' else '')
        if value == -2 ** 63:
            return 'std::numeric_limits<std::int64_t>::min()'
        return str(value) + ('ull' if value > 2 ** 63 - 1 else 'll' if abs(value) > 2 ** 31 - 1 else '')

    def encode(self, value):
        return struct.pack('<' + self.code, value)


class Bool:
    cxx, limitable = 'bool', False

    def pick(self, rng, *_):
        return rng.random() < 0.5

    def write(self, value):
        return 'true' if value else 'false'

    def encode(self, value):
        return bytes([value])


class Enum:
    limitable = False

    def __init__(self, cxx, code, entries):
        self.cxx, self.code, self.entries = cxx, code, entries

    def pick(self, rng, *_):
        return rng.choice(list(self.entries))

    def write(self, value):
        return self.cxx + '::' + value

    def encode(self, value):
        return struct.pack('<' + self.code, self.entries[value])


class Array:
    def __init__(self, element, count):
        self.element, self.count = element, count
        self.cxx = 'std::array<%s, %d>' % (element.cxx, count)
        self.limitable = isinstance(element, Number)
        self.number = element if self.limitable else None

    def pick(self, rng, *bounds):
        return [self.element.pick(rng, *bounds) for _ in range(self.count)]

    def write(self, value):
        return self.cxx + '{{' + ', '.join(map(self.element.write, value)) + '}}'

    def encode(self, value):
        return b''.join(map(self.element.encode, value))


class Struct:
    limitable = False

    def __init__(self, cxx, members, area):
        self.cxx, self.members, self.area = cxx, members, area  # members: (name, type, initial value)

    def pick(self, _rng, *_):
        return [value for _, _, value in self.members]

    def write(self, _value):
        return self.cxx + '{}'

    def encode(self, value):
        return b''.join(kind.encode(item) for (_, kind, _), item in zip(self.members, value))


def attribute(tag, value):
    return tag, value


def unit_bytes(text):
    return struct.pack('<I', len(text.encode())) + text.encode()


def limits(rng, kind):
    """Bounds, a wider pair and a positive step of a number's type."""
    number = kind.number
    low, high = sorted((number.pick(rng), number.pick(rng)))
    step = abs(number.pick(rng)) or 1
    if not number.floating:
        step = min(step, number.span[1])
    return low, high, float(step) if number.floating else step


def make_struct(rng, name, kinds, out):
    """One struct with its initialisers and, mostly, limits of its members; its attribute area."""
    members, written, items = [], [], {1: {}, 2: {}, 3: {}, 4: {}, 6: {}}
    defaults = rng.choice(['none', 'all', 'some'])
    named = []
    for index in range(rng.randint(1, 9)):
        kind, member, bounds = rng.choice(kinds), 'm%d' % index, ()
        if kind.limitable and rng.random() < 0.6:
            low, high, step = limits(rng, kind)
            write = kind.number.write
            if rng.random() < 0.6:
                bounds = (low, high)
                written.append('telemetry::range("%s", %s, %s)' % (member, write(low), write(high)))
                items[1][index] = kind.number.encode(low) + kind.number.encode(high)
            if rng.random() < 0.6:
                text = rng.choice(UNITS)
                written.append('telemetry::unit("%s", "%s")' % (member, text))
                items[2][index] = unit_bytes(text)
            if rng.random() < 0.4:
                written.append('telemetry::step("%s", %s)' % (member, write(step)))
                items[4][index] = kind.number.encode(step)
            if kind.number.floating and rng.random() < 0.4:
                shown = rng.randint(0, 9)
                written.append('telemetry::decimals("%s", %d)' % (member, shown))
                items[6][index] = bytes([shown])
        value = kind.pick(rng, *bounds)
        members.append((member, kind, value))
        if defaults == 'all' or defaults == 'some' and rng.random() < 0.5:
            items[3][index] = kind.encode(value)
            named.append('"%s"' % member)
    if named:
        written.append('telemetry::defaults(%s)' % ('' if defaults == 'all' else ', '.join(named)))
    rng.shuffle(written)
    area = []
    for tag, present in items.items():
        if present:
            bitmap = bytearray((len(members) + 7) // 8)
            for index in present:
                bitmap[index // 8] |= 1 << index % 8
            area.append((tag, bytes(bitmap) + b''.join(present[index] for index in sorted(present))))
    out.append('struct %s {\n%s\n};\n' % (name, '\n'.join(
        '\t%s %s = %s;' % (kind.cxx, member, kind.write(value)) for member, kind, value in members)))
    if written:
        out.append('template<> struct telemetry::reflection::TypeReflection<%s> {\n\tstatic constexpr auto limits = '
                   'telemetry::memberLimits(%s);\n};\n' % (name, ', '.join(written)))
    return Struct(name, members, tuple(area))


def make_field(rng, name, variable, kinds, out):
    """A Field's declaration and the attribute area it has to have."""
    kind = rng.choice(kinds)
    out.append('inline %s %s = %s;\n' % (kind.cxx, variable, kind.write(kind.pick(rng))))
    form = 'ts::field("%s", %s)' % (name, 'std::cref(%s)' % variable if rng.random() < 0.2 else variable)
    options, area, bounds = [], {}, ()
    if kind.limitable:
        write, encode = kind.number.write, kind.number.encode
        low, high, step = limits(rng, kind)
        chosen = rng.random()
        if chosen < 0.3:
            form = 'ts::setting<%s, %s>("%s", %s)' % (write(low), write(high), name, variable)
        elif chosen < 0.7:
            again = [(kind.number.span if not kind.number.floating else (low - 1, high + 1))] if rng.random() < 0.3 else []
            options.append(['.range(%s, %s)' % (write(a), write(b)) for a, b in [*again, (low, high)]])
        if chosen < 0.7:
            bounds = (low, high)
            area[1] = encode(low) + encode(high)
        if rng.random() < 0.6:
            texts = rng.sample(UNITS, rng.choice([1, 1, 2]))
            options.append(['.unit("%s")' % text for text in texts])
            area[2] = unit_bytes(texts[-1])
        if rng.random() < 0.4:
            options.append(['.step(%s)' % write(value) for value in ([1] if rng.random() < 0.3 else []) + [step]]
                           if not kind.number.floating else ['.step(%s)' % write(step)])
            area[4] = encode(step)
        if kind.number.floating and rng.random() < 0.4:
            values = [rng.randint(0, 9) for _ in range(rng.choice([1, 1, 2]))]
            options.append(['.decimals(%d)' % value for value in values])
            area[6] = bytes([values[-1]])
    if not isinstance(kind, Struct) and rng.random() < 0.5:
        values = [kind.pick(rng, *bounds) for _ in range(rng.choice([1, 1, 2]))]
        options.append(['.defaultValue(%s)' % kind.write(value) for value in values])
        area[3] = kind.encode(values[-1])
    # In any order, but what is written twice in its own.
    while options:
        turn = rng.choice(options)
        form += turn.pop(0)
        if not turn:
            options.remove(turn)
    return form, kind, tuple(sorted(area.items()))


def make_batch(seed, first, count):
    """A source with count models, and for each what its Fields and its structs have to say."""
    rng = random.Random(seed)
    out = [MARKED, 'namespace ts = telemetry;\ninline void done() noexcept {}\n']
    for name, code, entries in ENUMS:
        out.append('enum class %s : %s { %s };\n' % (name, dict((c, n) for n, c in INTEGERS)[code], ', '.join(
            '%s = %d' % entry for entry in entries.items())))
    numbers = [Number(*item) for item in INTEGERS] + [Number('float', 'f'), Number('double', 'd')]
    plain = [*numbers, *numbers, Bool(), *(Enum(*item) for item in ENUMS)]
    arrays = [Array(rng.choice(numbers), rng.randint(1, 40)) for _ in range(6)]
    arrays += [Array(rng.choice(plain[-3:]), rng.randint(1, 4)), Array(Array(rng.choice(numbers), 2), rng.randint(1, 3))]
    structs = []
    for index in range(6):
        structs.append(make_struct(rng, 'Struct%d' % index, [*plain, *arrays, *structs], out))
    kinds = [*plain, *plain, *arrays, *arrays, *structs]
    expected = {}
    for index in range(first, first + count):
        fields = []

        def group(name, path, depth):
            items = []
            for number in range(rng.randint(0 if depth else 1, 5)):
                own = 'f%d' % number
                form, kind, area = make_field(rng, own, 'v%d_%d' % (index, len(fields)), kinds, out)
                fields.append((path + '/' + own, kind, area))
                items.append(form)
            # Each asks or not for itself: a Command that does beside a Service that does not, and the other way.
            for form, own in (('ts::command<&done>("%s")', 'call'), ('ts::service<&done>("%s")', 'serve')):
                if rng.random() < 0.4:
                    text = rng.choice([None, None, '', 'Sure?', 'The pump stops: 0 \u00b0C.', 'x' * 120])
                    items.append(form % own + ('' if text is None else '.ask("%s")' % text))
                    fields.append((path + '/' + own, None, () if text is None else ((5, text.encode()),)))
            inner = [group('g%d' % number, path + '/g%d' % number, depth + 1)
                     for number in range(rng.randint(0, 2) if depth < 3 else 0)]
            rows = [*items, *inner]
            rng.shuffle(rows)
            return 'ts::group("%s"%s)' % (name, ''.join(',\n\t' + row for row in rows))

        roots = [group('r%d' % number, 'r%d' % number, 0) for number in range(rng.randint(1, 3))]
        out.append('inline constexpr ts::Model model%d{%s};\nMARK_MODEL(%d, model%d)\n' % (
            index, ',\n\t'.join(roots), index, index))
        expected[index] = fields
    return '\n'.join(out), expected


def structs_of(kind):
    if isinstance(kind, Array):
        yield from structs_of(kind.element)
    elif isinstance(kind, Struct):
        yield kind
        for _, member, _ in kind.members:
            yield from structs_of(member)


def compare(data, fields):
    """How many attribute areas a descriptor has as they have to be; anything else is an error."""
    model = parser.parse(data)
    found = {parser.endpoint_path(model, category, item): item.get('attributes', ())
             for category in range(3) for item in model['endpoints'][category]}
    wanted = {path: area for path, _, area in fields}
    assert found == wanted, [(path, found.get(path), wanted.get(path)) for path in found.keys() | wanted.keys()
                             if found.get(path) != wanted.get(path)][:3]
    types = {item['name']: item.get('attributes', ()) for item in model['types'] if item['kind'] == 3}
    structs = {kind.cxx: kind.area for _, field, _ in fields if field for kind in structs_of(field)}
    assert types == structs, (types, structs)
    return len(wanted) + len(structs)


def check(compiler, flags, folder, count, batch=20, seed=20261231, jobs=2, root=ROOT, env=None):
    """Compiles count random models and compares each; (models, areas compared)."""
    folder.mkdir(parents=True, exist_ok=True)

    def one(first):
        source, expected = make_batch(seed + first, first, min(batch, count - first))
        stem = folder / ('models-%d' % first)
        stem.with_suffix('.cpp').write_text(source, encoding='utf-8')
        result = subprocess.run([str(compiler), *flags, '-c', str(stem.with_suffix('.cpp')), '-o', str(stem.with_suffix('.o'))],
                                cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding='utf-8',
                                errors='replace')
        if result.returncode:
            raise RuntimeError('random models from %d do not compile:\n' % first + result.stdout[-6000:])
        found = marks(stem.with_suffix('.o'))
        assert found.keys() == expected.keys(), (first, sorted(found))
        return len(found), sum(compare(found[index], expected[index]) for index in found)

    with ThreadPoolExecutor(jobs) as pool:
        totals = list(pool.map(one, range(0, count, batch)))
    return tuple(map(sum, zip(*totals)))


if __name__ == '__main__':
    arguments = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    arguments.add_argument('--cxx', default='g++')
    arguments.add_argument('--build-dir', type=Path, required=True)
    arguments.add_argument('--models', type=int, default=400)
    arguments.add_argument('--jobs', type=int, default=4)
    arguments.add_argument('--seed', type=int, default=20261231)
    chosen = arguments.parse_args()
    cxx = Path(shutil.which(chosen.cxx) or chosen.cxx).absolute()
    print('%d random models, %d attribute areas as they have to be' % check(
        cxx, ['-std=c++20', '-Ilib', '-Ilib/boost_pfr/include', '-Ilib/magic_enum'], chosen.build_dir.resolve(),
        chosen.models, seed=chosen.seed, jobs=chosen.jobs,
        env=dict(os.environ, PATH=str(cxx.parent) + os.pathsep + os.environ.get('PATH', ''))))

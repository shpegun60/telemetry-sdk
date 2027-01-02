#!/usr/bin/env python3
"""Limits, decimals and the question: producer bytes, three decoders, damaged descriptors, build refusals.

Builds Producer.cpp twice - with limits and with TELEMETRY_VALUE_LIMITS=0 -
and runs both. The first writes its descriptor and its C++ reading of every
path; the Python parser and the JS decoder must read the same. From those
bytes it writes damaged descriptors (each area replaced, the record, the
header and the fingerprint made consistent again, so a refusal is the
limits' own) that C++, JS and Python must all refuse, and variants with
other advisory and application tags that all must accept. Negative.cpp
must fail to build for each refused CASE with its own message. Sixty random
models say what an encoder in Python says of them (random_models.py), and
Kept.cpp holds what a Field keeps of its options. With --released the readers of
those releases read the same descriptor (released_readers.py).
No board is used. Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import argparse
import json
import math
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
from telemetry_codegen import parser  # noqa: E402
import random_models  # noqa: E402
import released_readers  # noqa: E402

RANDOM_MODELS = 60
SOURCES = ['lib/telemetry/model/Adapter.cpp', 'lib/telemetry/abi/StructuredAbi.cpp']
PRODUCER_CHECKS = {'on': 45, 'off': 22}
REFUSALS = {
    1: 'limitNamesNoMember', 2: 'limitOnNonNumber', 3: 'limitOnNonNumber', 4: 'boundDoesNotFitType',
    5: 'rangeLowAboveHigh', 6: 'unitNotValid', 7: 'unitNotValid', 8: 'defaultOutsideRange',
    9: 'limitWrittenTwice', 10: 'range\\(\\) takes a Field of a number', 11: 'unit\\(\\) takes a Field of a number',
    12: "A struct Field's defaults are its type's", 13: 'boundDoesNotFitType', 14: 'defaultOutsideRange',
    15: 'unitNotValid', 16: 'rangeLowAboveHigh', 17: 'stepNotPositive', 18: 'step\\(\\) takes a Field of a number',
    19: 'enumDefaultNotInDictionary', 20: 'enumDefaultNotInDictionary', 21: 'enumDefaultNotInDictionary',
    22: 'enumDefaultNotInDictionary', 23: 'boundDoesNotFitType', 24: 'boundDoesNotFitType',
    25: 'boundDoesNotFitType', 26: 'defaultOutsideRange', 27: 'defaultOutsideRange',
    28: 'defaultOutsideRange',
    29: 'decimalsOnNonFloat', 30: 'decimalsNotValid', 31: 'limitWrittenTwice', 32: 'limitNamesNoMember',
    33: 'decimals\\(\\) takes a Field of a float', 34: 'decimalsNotValid', 35: 'decimalsNotValid',
    36: 'ask\\(\\) takes a sentence of at most 120 bytes', 37: 'askNotValid', 38: 'askNotValid',
    # One array of a Field with decimals() and one without: the compiler's words name the difference.
    39: '(?s)WithDecimals.*WithoutDecimals',
}


def attribute(tag, value):
    return struct.pack('<BI', tag, len(value)) + value


def resign(data):
    data = bytearray(data)
    data[16:24] = struct.pack('<Q', parser.fingerprint(data))
    return bytes(data)


def replace_area(data, record_offset, area):
    """The descriptor with one record's attribute area replaced: record, header and fingerprint kept consistent."""
    kind, version, flags, size = struct.unpack_from('<BBHI', data, record_offset)
    model = parser.parse(data)
    old = 0
    for item in model['attributes']:
        if item['offset'] == record_offset:
            old += 5 + len(item['value'])
    payload = data[record_offset + 8:record_offset + 8 + size - old]
    record = struct.pack('<BBHI', kind, version, 1 if area else 0, len(payload) + len(area)) + payload + area
    result = bytearray(data[:record_offset] + record + data[record_offset + 8 + size:])
    delta = len(record) - (8 + size)
    total, = struct.unpack_from('<I', result, 12)
    struct.pack_into('<I', result, 12, total + delta)
    cat_start, ep_start = struct.unpack_from('<2I', result, 56)
    if record_offset < cat_start:
        cat_start += delta
    if record_offset < ep_start:
        ep_start += delta
    struct.pack_into('<2I', result, 56, cat_start, ep_start)
    return resign(result)


def cases(data):
    """Damaged descriptors (refuse-*) and variants every decoder accepts (accept-*)."""
    model = parser.parse(data)
    types = model['types']
    by_name = {t.get('name'): t for t in types if t.get('name')}
    fields = {f['name']: f for f in model['endpoints'][0]}
    command, service = model['endpoints'][1][0], model['endpoints'][2][0]
    float3 = next(t for t in types if t['kind'] == 4 and t['element'] == 10 and t['count'] == 3)
    f32 = lambda *v: struct.pack('<' + 'f' * len(v), *v)  # noqa: E731
    unit = lambda raw: struct.pack('<I', len(raw)) + raw  # noqa: E731
    gain = fields['Gain']['offset']
    limits_of_gain = (attribute(1, f32(0, 10)) + attribute(2, unit(b'V/V')) + attribute(3, f32(1)) +
                      attribute(4, f32(0.25)))
    good_gain = limits_of_gain + attribute(6, b'\x02')
    inner = by_name['bench::Inner']['offset']
    result = {
        'refuse-range-reversed': (gain, attribute(1, f32(10, 0))),
        'refuse-range-of-no-byte': (gain, attribute(1, b'')),
        'refuse-unit-of-no-byte': (gain, attribute(2, b'')),
        'refuse-step-of-no-byte': (gain, attribute(4, b'')),
        'refuse-default-of-no-byte': (gain, attribute(3, b'')),
        'refuse-range-nan': (gain, attribute(1, f32(math.nan, 10))),
        'refuse-range-infinite': (gain, attribute(1, f32(0, math.inf))),
        'refuse-unit-control': (gain, attribute(2, unit(b'V\x01'))),
        'refuse-unit-empty': (gain, attribute(2, unit(b''))),
        'refuse-unit-long': (gain, attribute(2, unit(b'x' * 33))),
        'refuse-unit-not-utf8': (gain, attribute(2, unit(b'\xc3\x28'))),
        'refuse-default-outside': (gain, attribute(1, f32(0, 10)) + attribute(3, f32(11))),
        'refuse-item-short': (gain, attribute(1, f32(0, 10)[:7])),
        'refuse-item-long': (gain, attribute(3, f32(1) + b'\x00')),
        'refuse-default-bool': (fields['Enabled']['offset'], attribute(3, b'\x02')),
        'refuse-default-enum': (fields['Mode']['offset'], attribute(3, b'\x09')),
        'refuse-range-on-bool': (fields['Enabled']['offset'], attribute(1, b'\x00\x01')),
        'refuse-unit-on-enum': (fields['Mode']['offset'], attribute(2, unit(b'x'))),
        'refuse-default-on-struct-field': (fields['Config']['offset'], attribute(3, b'\x00' * types[fields['Config']['type']]['wire'])),
        'refuse-bitmap-empty': (inner, attribute(1, b'\x00' + struct.pack('<2h', -1, 1))),
        'refuse-bitmap-past': (inner, attribute(3, b'\x05' + struct.pack('<h', 0) + b'\x00')),
        'refuse-range-on-bool-member': (inner, attribute(1, b'\x02' + b'\x00\x01')),
        'refuse-struct-extra-bytes': (inner, attribute(1, b'\x01' + struct.pack('<2h', -1, 1) + b'\x00')),
        'refuse-struct-default-outside': (inner, attribute(1, b'\x01' + struct.pack('<2h', -100, 100)) +
                                          attribute(3, b'\x01' + struct.pack('<h', 200))),
        'refuse-limits-on-enum-type': (by_name['bench::Mode']['offset'], attribute(3, b'\x01')),
        'refuse-limits-on-array-type': (float3['offset'], attribute(1, f32(0, 1))),
        'refuse-limits-on-command': (command['offset'], attribute(1, struct.pack('<2H', 1, 2))),
        'refuse-step-zero': (gain, attribute(4, f32(0))),
        'refuse-step-negative': (gain, attribute(4, f32(-0.5))),
        'refuse-step-nan': (gain, attribute(4, f32(math.nan))),
        'refuse-step-infinite': (gain, attribute(4, f32(math.inf))),
        'refuse-step-short': (gain, attribute(4, f32(1)[:3])),
        'refuse-step-on-bool': (fields['Enabled']['offset'], attribute(4, b'\x01')),
        'refuse-step-on-bool-member': (inner, attribute(4, b'\x02' + b'\x01')),
        'refuse-decimals-ten': (gain, attribute(6, b'\x0a')),
        'refuse-decimals-empty': (gain, attribute(6, b'')),
        'refuse-decimals-long': (gain, attribute(6, b'\x01\x01')),
        'refuse-decimals-on-integer': (fields['Big']['offset'], attribute(6, b'\x01')),
        'refuse-decimals-on-integer-array': (fields['Taps']['offset'], attribute(6, b'\x01')),
        'refuse-decimals-on-bool': (fields['Enabled']['offset'], attribute(6, b'\x01')),
        'refuse-decimals-on-enum': (fields['Mode']['offset'], attribute(6, b'\x00')),
        'refuse-decimals-on-struct-field': (fields['Config']['offset'], attribute(6, b'\x01')),
        'refuse-decimals-on-integer-member': (inner, attribute(6, b'\x01\x01')),
        'refuse-decimals-ten-of-member': (by_name['bench::Plain']['offset'], attribute(6, b'\x02\x0a')),
        'refuse-decimals-member-missing': (by_name['bench::Plain']['offset'], attribute(6, b'\x02')),
        'refuse-decimals-on-array-type': (float3['offset'], attribute(6, b'\x01')),
        'refuse-decimals-on-command': (command['offset'], attribute(6, b'\x01')),
        'refuse-ask-long': (command['offset'], attribute(5, b'x' * 121)),
        'refuse-ask-control': (command['offset'], attribute(5, b'One.\nTwo.')),
        'refuse-ask-not-utf8': (service['offset'], attribute(5, b'\xc3\x28')),
        'refuse-ask-on-field': (gain, attribute(5, b'Sure?')),
        'refuse-ask-on-struct': (inner, attribute(5, b'Sure?')),
        'refuse-ask-on-enum-type': (by_name['bench::Mode']['offset'], attribute(5, b'')),
        'accept-application-tag': (gain, good_gain + attribute(0x40, b'app')),
        'accept-later-advisory-tag': (gain, good_gain + attribute(0x07, b'\x07')),
        'accept-ask-of-120': (command['offset'], attribute(5, b'\xc2\xb5' * 60)),
        'accept-ask-empty': (command['offset'], attribute(5, b'')),
        'accept-ask-and-another': (service['offset'], attribute(5, b'Sure?') + attribute(0x07, b'\x01')),
    }
    return {name: replace_area(data, offset, area) for name, (offset, area) in result.items()}


def python_limits(model, path):
    """The Python parser's limits for a path, walked as RuntimeSchema::limits walks it."""
    types = model['types']
    head, _, _ = path.partition('.')
    head = head.split('[')[0]
    group, name = head.split('/')
    member = path[len(head):]
    endpoint = owner = None
    for category in range(3):
        for item in model['endpoints'][category]:
            if item['name'] == name:
                endpoint, owner_category = item, category
    return type_limits(model, endpoint['type'], member, endpoint.get('limits', {}) if owner_category == 0 else {})


def type_limits(model, type_id, member, owner=None):
    """The same from a type: a member or an element of a Service's reply, which no path names."""
    types = model['types']
    owner = owner or {}
    elements = []
    for step in re.findall(r'\.[^.\[\]]+|\[\d+\]', member):
        item = types[type_id]
        if step.startswith('['):
            elements.append(int(step[1:-1]))
            type_id = item['element']
        else:
            index = [n for _, n in item['members']].index(step[1:])
            owner = item.get('limits', {}).get(index, {})
            type_id = item['members'][index][0]
            elements = []
    result = dict(owner)
    if 'default' in result:
        for index in elements:
            result['default'] = result['default'][index]
    return result, type_id


def decode_hex(types, type_id, text):
    return parser.limit_value(types, type_id, bytes.fromhex(text), 0)


def check_python(folder):
    data = (folder / 'limits.bin').read_bytes()
    model = parser.parse(data)
    checks = 0
    formats = parser.SCALAR_FORMATS
    reply = next(item['response'] for item in model['endpoints'][2] if item['name'] == 'Measure')
    readings = [(line, lambda path: python_limits(model, path))
                for line in (folder / 'limits.txt').read_text(encoding='utf-8').splitlines()]
    readings += [(line, lambda member: type_limits(model, reply, '.' + member))
                 for line in (folder / 'reply.txt').read_text(encoding='utf-8').splitlines()]
    for line, limits_of in readings:
        path, *parts = line.split(' ')
        expected = dict(part.split('=', 1) for part in parts)
        limits, type_id = limits_of(path)
        if expected['range'] == '-':
            assert 'range' not in limits, path
        else:
            code, low, high = expected['range'].split(':')
            fmt = formats[int(code)]
            assert limits['range'] == (struct.unpack(fmt, bytes.fromhex(low))[0],
                                       struct.unpack(fmt, bytes.fromhex(high))[0]), path
        assert limits.get('unit') == (None if expected['unit'] == '-' else expected['unit']), path
        if expected['default'] == '-':
            assert 'default' not in limits, path
        else:
            assert limits['default'] == decode_hex(model['types'], type_id, expected['default']), path
        if expected['step'] == '-':
            assert 'step' not in limits, path
        else:
            code, value = expected['step'].split(':')
            assert limits['step'] == struct.unpack(formats[int(code)], bytes.fromhex(value))[0], path
        assert str(limits.get('decimals', '-')) == expected['decimals'], path
        checks += 1
    for line in (folder / 'asks.txt').read_text(encoding='utf-8').splitlines():
        path, asks, text = line.split('\t')
        endpoint = next(item for category in (1, 2) for item in model['endpoints'][category]
                        if item['name'] == path.split('/')[1])
        assert bool(endpoint.get('ask')) == (asks == '1'), path
        assert endpoint.get('ask') == ({'text': text} if asks == '1' else None), path
        checks += 1
    for case in sorted((folder / 'cases').iterdir()):
        if case.name.startswith('accept-'):
            variant = parser.parse(case.read_bytes())
            assert python_limits(variant, 'bench/Gain')[0] == python_limits(model, 'bench/Gain')[0], case.name
        else:
            try:
                parser.parse(case.read_bytes())
            except parser.InvalidDescriptor:
                pass
            else:
                raise AssertionError(case.name + ' was accepted by the Python parser')
        checks += 1
    return checks


def main():
    arguments = argparse.ArgumentParser(description=__doc__)
    arguments.add_argument('--build-dir', required=True, type=Path)
    arguments.add_argument('--cxx', default=os.environ.get('CXX', 'g++'))
    arguments.add_argument('--node', default='node')
    arguments.add_argument('--sanitize', action='store_true')
    arguments.add_argument('--released', nargs='+', default=[], metavar='TAG',
                           help='releases whose readers are taken out of git and read the same descriptor')
    args = arguments.parse_args()
    out = args.build_dir.resolve()
    if out == ROOT or (ROOT in out.parents and (ROOT / 'build') not in out.parents):
        arguments.error('Use an output directory outside the checkout or under its ignored build/')
    out.mkdir(parents=True, exist_ok=True)
    compiler = Path(shutil.which(args.cxx) or args.cxx).absolute()
    node = shutil.which(args.node) or args.node
    environment = os.environ.copy()
    environment['PATH'] = str(compiler.parent) + os.pathsep + environment.get('PATH', '')
    environment.setdefault('UBSAN_OPTIONS', 'halt_on_error=1')
    report = {'compiler': str(compiler), 'sanitize': args.sanitize, 'completed': False}

    def run(command, label, expect_failure=False):
        started = time.monotonic()
        result = subprocess.run(list(map(str, command)), cwd=ROOT, env=environment, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, encoding='utf-8', errors='replace', timeout=600)
        (out / (label + '.log')).write_text(f'COMMAND {list(map(str, command))!r}\nEXIT {result.returncode}\n'
                                            f'SECONDS {time.monotonic() - started:.3f}\n{result.stdout}',
                                            encoding='utf-8')
        if bool(result.returncode) != expect_failure:
            raise RuntimeError(label + (' built, but must be refused\n' if expect_failure else ' failed\n') +
                               result.stdout[-6000:])
        print(label + ': pass', flush=True)
        return result.stdout

    try:
        common = ['-std=c++20', '-Wall', '-Wextra', '-Werror', '-pedantic-errors', '-fdiagnostics-color=never',
                  '-Ilib', '-Ilib/boost_pfr/include', '-Ilib/magic_enum']
        flags = [compiler, '-UNDEBUG', *common]
        flags += (['-O1', '-g', '-fno-omit-frame-pointer', '-fsanitize=address,undefined',
                   '-fno-sanitize-recover=all'] if args.sanitize else ['-O2'])
        suffix = '.exe' if os.name == 'nt' else ''
        for variant, define in (('on', []), ('off', ['-DTELEMETRY_VALUE_LIMITS=0'])):
            folder = out / variant
            folder.mkdir(exist_ok=True)
            program = folder / ('producer' + suffix)
            run([*flags, *define, HERE / 'Producer.cpp', *SOURCES, '-o', program], 'build-' + variant)
            text = run([program, folder], 'execute-' + variant)
            expected = f'Value limits producer: {PRODUCER_CHECKS[variant]} checks, 0 failures'
            if expected not in text:
                raise RuntimeError(f'The {variant} producer did not report its checks:\n{text}')
        folder = out / 'on'
        (folder / 'cases').mkdir(exist_ok=True)
        written = cases((folder / 'limits.bin').read_bytes())
        for name, data in written.items():
            (folder / 'cases' / (name + '.bin')).write_bytes(data)
        refused = sorted(str(folder / 'cases' / (n + '.bin')) for n in written if n.startswith('refuse-'))
        text = run([folder / ('producer' + suffix), '--refuse', *refused], 'refuse-cxx')
        if text.count('REFUSED ') != len(refused):
            raise RuntimeError('C++ accepted a damaged descriptor:\n' + text)
        accepted = [str(folder / 'cases' / (n + '.bin')) for n in written if n.startswith('accept-')]
        text = run([folder / ('producer' + suffix), '--refuse', *accepted], 'accept-cxx', expect_failure=True)
        if text.count('ACCEPTED ') != len(accepted):
            raise RuntimeError('C++ refused a variant it must accept:\n' + text)
        text = run([node, HERE / 'Check.mjs', ROOT / 'web' / 'telemetry.js', folder], 'web')
        web = re.search(r'Value limits web reader: (\d+) checks, 0 failures', text)
        python = check_python(folder)
        print(f'python: {python} checks', flush=True)
        lines = sum(len((folder / name).read_text(encoding='utf-8').splitlines())
                    for name in ('limits.txt', 'reply.txt', 'asks.txt'))
        if not web or int(web[1]) != lines + 7 + len(written) or python != lines + len(written):
            raise RuntimeError('A decoder checked fewer paths or cases than written')
        models, areas = random_models.check(compiler, common, out / 'random', RANDOM_MODELS, env=environment)
        if models != RANDOM_MODELS or areas < 10 * models:
            raise RuntimeError(f'Only {areas} attribute areas of {models} random models were compared')
        print(f'random: {models} models, {areas} attribute areas', flush=True)
        released = released_readers.check(args.released, folder, out / 'released', compiler, common, node, run)
        print(f'released: {released} readers of {", ".join(args.released) or "no release"}', flush=True)
        run([compiler, *common, '-fsyntax-only', HERE / 'Kept.cpp'], 'kept')
        # A firmware may build with -Wconversion, and no other check does. Clang's has the signs in it, GCC's has not.
        run([compiler, *common, '-Wconversion', '-Wno-sign-conversion', '-DCASE=0', '-fsyntax-only',
             HERE / 'Negative.cpp'], 'accepted')
        for case, message in REFUSALS.items():
            text = run([compiler, *common, f'-DCASE={case}', '-fsyntax-only', HERE / 'Negative.cpp'],
                       f'refused-{case}', expect_failure=True)
            if not re.search(message, text):
                raise RuntimeError(f'CASE {case} was refused without {message!r}:\n{text[-4000:]}')
        report.update(paths=lines, cases=len(written), web=int(web[1]), python=python, refusals=len(REFUSALS),
                      randomModels=models, randomAreas=areas, releasedReaders=released)
        report['completed'] = True
    except Exception as error:
        report['error'] = str(error)
        raise
    finally:
        (out / 'summary.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(f"Value limits: {report['paths']} values read alike in C++, JS and Python, "
          f"{report['cases']} damaged or varied descriptors, {len(REFUSALS)} build refusals")


if __name__ == '__main__':
    main()

"""Public CLI capability errors occur before publishing any output.

The C++ writer is an explicit choice, `--wire-editing`; the QML target and the UX
starters left the generator with the Static GUI (B5), so asking for them is
refused before anything is written.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import contextlib
import io
import json

from tools.telemetry_codegen import cli
from tools.telemetry_codegen.schema import load_schema


def check_controls(descriptor, build):
    checks = 0

    def check(value):
        nonlocal checks
        assert value
        checks += 1

    schema = load_schema(descriptor, 'wire_edit')
    plain = cli.render(schema, 'cpp')
    check(b'encodePreserving' not in plain['cpp/wire_edit/Codec.hpp'])
    check('wire_editing' not in json.loads(plain['manifest.json'])['options'])
    preserving = cli.render(schema, 'cpp', wire_editing=True)
    check(b'encodePreserving' in preserving['cpp/wire_edit/Codec.hpp'])
    check(json.loads(preserving['manifest.json'])['options']['wire_editing'] is True)
    # JS beside C++ changes no C++ byte; the choice is the caller's alone.
    beside = cli.render(schema, 'cpp,js', structural_metadata=True)
    check(beside['cpp/wire_edit/Codec.hpp'] == plain['cpp/wire_edit/Codec.hpp'])
    both = cli.render(schema, 'cpp,js', structural_metadata=True, wire_editing=True)
    check(both['cpp/wire_edit/Codec.hpp'] == preserving['cpp/wire_edit/Codec.hpp'])
    descriptor_path = build / 'descriptor.bin'
    for index, (extra, text) in enumerate((
            (['--targets', 'qml'], 'selection of cpp,ts,js'),
            (['--targets', 'cpp,qml'], 'selection of cpp,ts,js'),
            (['--targets', 'cpp', '--ux-starter', 'qml'], 'unrecognized arguments: --ux-starter'),
            (['--targets', 'cpp,js', '--ux-starter', 'web'], 'unrecognized arguments: --ux-starter'))):
        destination = build / ('refused-' + str(index))
        destination.mkdir()
        sentinel = destination / 'user.txt'
        sentinel.write_bytes(b'User-owned content\n')
        arguments = ['generate', str(descriptor_path), *extra, '--namespace', 'wire_edit',
                     '--structural-metadata', '--output', str(destination)]
        output = io.StringIO()
        with contextlib.redirect_stderr(output):
            try:
                status = cli.main(arguments)
            except SystemExit as error:  # argparse refuses an unknown option
                status = error.code
        check(status in (1, 2))
        check(text in output.getvalue())
        check(sorted(path.name for path in destination.iterdir()) == ['user.txt'])
        check(sentinel.read_bytes() == b'User-owned content\n')
    print('C++ writer CLI: checks=' + str(checks) + ' failures=0')
    return checks

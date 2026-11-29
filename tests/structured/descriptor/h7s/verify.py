#!/usr/bin/env python3
"""Offline receipt coverage/consistency controls; not a new run of current firmware.

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
The receipt is archived evidence of a run that read the descriptor of its own
source snapshot (then v3.0). It is checked against itself only: its fields
must be the UART lines it recorded, and both readers of both images must have
read one byte sequence (one checksum per profile). It is never compared with
the bytes today's source produces, which are v3.1.
"""
import argparse
import copy
import json
from pathlib import Path
import re


def recorded(lines):
    """The ready, check, timing and done fields that a run's UART lines state."""
    result = dict(ready=None, check=None, timing=[], done=False)
    for line in lines:
        words = line.split()
        if words[:2] == ['DESC', 'READY'] and len(words) == 5 and result['ready'] is None:
            result['ready'] = [int(word) for word in words[2:]]
        elif words[:2] == ['DESC', 'CHECK'] and len(words) == 3 and result['check'] is None:
            result['check'] = int(words[2])
        elif words[:2] == ['DESC', 'T'] and len(words) == 8:
            result['timing'].append([int(word) for word in words[2:]])
        elif words == ['DESC', 'DONE'] and not result['done']:
            result['done'] = True
        else:
            raise ValueError('Unexpected recorded UART line')
    return result


def verify(receipt):
    if not receipt['completed'] or not receipt['restored_and_verified']:
        raise ValueError('Incomplete or unrestored run')
    if receipt['board'] != 'NUCLEO-H7S3L8' or receipt['backup_sha256'] != receipt['restored_sha256']:
        raise ValueError('Unexpected board or restore')
    if len(receipt['images']) != 2 or {i['optimization'] for i in receipt['images']} != {'O2', 'Os'}:
        raise ValueError('Image matrix incomplete')
    if set(receipt['runs']) != {'O2', 'Os'}:
        raise ValueError('Run matrix incomplete')
    checksums = {}
    for image in receipt['images']:
        if not 0 < image['flash_bytes'] <= 65536 or not image['library_sources'] or not image['objects_sha256']:
            raise ValueError('Image provenance incomplete')
        for digest in [image['elf_sha256'], image['binary_sha256'], *image['library_sources'].values(), *image['objects_sha256'].values()]:
            if re.fullmatch(r'[0-9a-f]{64}', digest) is None:
                raise ValueError('Malformed artifact digest')
        report = receipt['runs'][image['optimization']]
        lines = recorded(report['uart_lines'])
        if any(report[key] != lines[key] for key in ('ready', 'check', 'timing', 'done')):
            raise ValueError('Receipt fields differ from its recorded UART lines')
        if report['ready'] != [600000000, 1486, 744] or report['check'] != 0 or not report['done']:
            raise ValueError('Device setup or byte check failed')
        expected = {(v, p, r) for v in range(2) for p in range(5) for r in range(5)}
        for variant, profile, repeat, iterations, cycles, checksum in report['timing']:
            key = (variant, profile, repeat)
            # Every reader of both images read the same recorded bytes.
            if key not in expected or iterations != (4096 if profile < 3 else 128) or not 0 < cycles < 100000000 or checksum != checksums.setdefault(profile, checksum):
                raise ValueError('Measurement missing/duplicate/incorrect')
            expected.remove(key)
        if expected:
            raise ValueError('Missing measurement')


def self_test(receipt):
    mutations = [
        lambda r: r.update(completed=False), lambda r: r.update(restored_and_verified=False),
        lambda r: r.update(restored_sha256='0' * 64), lambda r: r.update(board='different'),
        lambda r: r['images'].pop(), lambda r: r['images'][0].update(library_sources={}),
        lambda r: r['images'][0].update(elf_sha256='bad'), lambda r: r['runs'].pop('Os'),
        lambda r: r['runs']['O2'].update(check=1), lambda r: r['runs']['O2'].update(done=False),
        lambda r: r['runs']['O2']['ready'].__setitem__(0, 1),
        lambda r: r['runs']['O2']['timing'].pop(),
        lambda r: r['runs']['O2']['timing'].append(r['runs']['O2']['timing'][0]),
        lambda r: r['runs']['O2']['timing'][0].__setitem__(5, 0),
        lambda r: r['runs']['O2']['timing'][0].__setitem__(4, 0),
        lambda r: r['runs']['O2']['timing'][0].__setitem__(3, 1),
        lambda r: r['runs']['O2']['uart_lines'].pop(),
        lambda r: r['runs']['O2']['uart_lines'].__setitem__(2, 'DESC T 0 0 0 4096 3325949 1'),
    ]
    for mutate in mutations:
        altered = copy.deepcopy(receipt)
        mutate(altered)
        try:
            verify(altered)
        except ValueError:
            continue
        raise AssertionError('Receipt mutation was accepted')
    print(f'H7S receipt: {len(mutations)} mutation controls passed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--receipt', type=Path, default=Path(__file__).with_name('receipt.json'))
    parser.add_argument('--self-test', action='store_true')
    args = parser.parse_args()
    receipt = json.loads(args.receipt.read_text())
    verify(receipt)
    if args.self_test:
        self_test(receipt)
    print('Retained descriptor receipt is internally consistent')

#!/usr/bin/env python3
"""The readers of released SDKs on a description that has decimals and a question, which they do not know.

A tag of 0x01 to 0x3f that a reader has no words for is skipped (WireV3, attribute areas). That is a promise
of the releases, so it is held with the releases: the C++, the Python and the JS reader of each tag are taken
out of git, read the description this SDK's producer wrote, and have to find in it what this SDK finds, beside
the decimals and the questions. run.py --released TAG... calls check(); this needs the history and the tags.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import io
import json
from pathlib import Path
import subprocess
import sys
import tarfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
NEW = ('ask', 'decimals')

# Every endpoint and every type of a description with its limits, as the release's own parser has them.
PYTHON = '''
import sys
sys.path.insert(0, sys.argv[1])
from telemetry_codegen import parser
model = parser.parse(open(sys.argv[2], 'rb').read())
known = lambda limits: {key: limits[key] for key in sorted(limits) if key != 'decimals'}
for category, endpoints in enumerate(model['endpoints']):
    for item in endpoints:
        print(category, item['id'], item['name'], item['type'], item.get('response'), known(item.get('limits', {})))
for item in model['types']:
    print(item['id'], item['kind'], item.get('name'), item['wire'], item.get('members'),
          {index: known(limits) for index, limits in sorted(item.get('limits', {}).items()) if known(limits)})
'''
# The same of the JS reader: all it says, without what is new.
NODE = '''
import {readFileSync} from 'node:fs';
import {pathToFileURL} from 'node:url';
const [, , reader, descriptor, ...skipped] = process.argv;
const t = await import(pathToFileURL(reader).href);
const model = t.parseDescriptor(new Uint8Array(readFileSync(descriptor)));
console.log(JSON.stringify(model, (key, value) => skipped.includes(key) ? undefined
    : typeof value === 'bigint' ? value + 'n' : value, 1));
'''


def check(tags, folder, work, compiler, flags, node, run):
    """folder: where the producer wrote limits.bin and limits.txt; run(command, label): its output. The checks made."""
    descriptor, paths = folder / 'limits.bin', folder / 'limits.txt'
    work.mkdir(parents=True, exist_ok=True)
    (work / 'read.py').write_text(PYTHON, encoding='utf-8')
    (work / 'read.mjs').write_text(NODE, encoding='utf-8')
    data = descriptor.read_bytes()
    if b'\x05' + bytes([len(b'Ten seconds without readings.'), 0, 0, 0]) + b'Ten' not in data or ' decimals=2' not in paths.read_text('utf-8'):
        raise RuntimeError('the description has no question or no decimals: the readers are asked nothing')

    def python(root, name):
        return run([sys.executable, '-B', work / 'read.py', root / 'tools', descriptor], 'released-python-' + name)

    def javascript(root, name):
        return json.loads(run([node, work / 'read.mjs', root / 'web/telemetry.js', descriptor, *NEW], 'released-js-' + name))

    now = python(ROOT, 'now'), javascript(ROOT, 'now')
    said = [line.rpartition(' decimals=')[0] for line in paths.read_text('utf-8').splitlines()]
    for tag in tags:
        release = work / tag
        archive = subprocess.run(['git', 'archive', tag, 'lib', 'web/telemetry.js', 'tools/telemetry_codegen'], cwd=ROOT,
                                 capture_output=True)
        if archive.returncode:
            raise RuntimeError(f'{tag} is not in this clone: ' + archive.stderr.decode('utf-8', 'replace'))
        with tarfile.open(fileobj=io.BytesIO(archive.stdout)) as files:
            files.extractall(release, filter='data')
        program = work / ('read-' + tag + '.exe')
        run([compiler, *(flag.replace('-Ilib', '-I' + str(release / 'lib')) for flag in flags), HERE / 'Released.cpp',
             release / 'lib/telemetry/model/Adapter.cpp', release / 'lib/telemetry/abi/StructuredAbi.cpp',
             '-o', program], 'released-build-' + tag)
        for name, found, wanted in (('C++', run([program, descriptor, paths], 'released-cxx-' + tag).splitlines(), said),
                                    ('Python', python(release, tag), now[0]), ('JS', javascript(release, tag), now[1])):
            if found != wanted:
                raise RuntimeError(f'The {name} reader of {tag} finds something else:\n{found}\ninstead of\n{wanted}')
    return 3 * len(tags)

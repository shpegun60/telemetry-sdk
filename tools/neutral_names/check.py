#!/usr/bin/env python3
"""Refuse tracked files that hold a name this public repository must not.

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
The names come from the environment variable NEUTRAL_NAMES, one per line: fixed
strings, upper or lower case alike. They are not in the repository, and nothing
printed here holds one: a find is a file and a line number, and a name inside a
file's own name is shown as ***. Without the variable the check says that it
was skipped and passes: a pull request from a fork gets no secrets.

--self-test runs this file on a repository of its own with invented names.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
VARIABLE = 'NEUTRAL_NAMES'


def text_of(path):
    """A tracked file as text; bytes that are not text keep their places."""
    data = os.fsencode(os.readlink(path)) if path.is_symlink() else path.read_bytes()
    if data[:2] in (b'\xff\xfe', b'\xfe\xff'):
        return data.decode('utf-16', 'replace')
    return data.decode('utf-8', 'surrogateescape')


def tracked(root):
    listing = subprocess.run(['git', 'ls-files', '-z'], cwd=root, stdout=subprocess.PIPE, check=True).stdout
    return [name for name in listing.decode('utf-8', 'surrogateescape').split('\0') if name]


def finds(root, files, names):
    """The places that hold a name, each printable as it is."""
    hidden = re.compile('|'.join(map(re.escape, sorted(names, key=len, reverse=True))), re.IGNORECASE)
    folded = [name.casefold() for name in names]
    for name in files:
        shown = hidden.sub('***', name).encode('utf-8', 'backslashreplace').decode('utf-8')
        if any(term in shown.casefold() for term in folded):
            shown = '***'  # a spelling the pattern does not know
        if any(term in name.casefold() for term in folded):
            yield shown + ': in the file name'
        path = Path(root) / name
        if path.is_dir() or not (path.exists() or path.is_symlink()):
            continue  # a submodule, or a file deleted and not committed yet
        text = text_of(path)
        if not any(term in text.casefold() for term in folded):
            continue
        for number, line in enumerate(text.split('\n'), 1):
            if any(term in line.casefold() for term in folded):
                yield f'{shown}:{number}'


def self_test():
    """The names are invented; what is read is what a CI log would show."""
    names = ('Quillbrook Works', 'Вигаданівка')
    with tempfile.TemporaryDirectory(prefix='neutral-names-') as temporary:
        root = Path(temporary)

        def git(*arguments):
            subprocess.run(['git', *arguments], cwd=root, check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)

        def run(value):
            environment = {key: item for key, item in os.environ.items() if key != VARIABLE}
            environment['PYTHONIOENCODING'] = 'utf-8'
            if value is not None:
                environment[VARIABLE] = value
            result = subprocess.run([sys.executable, '-B', __file__, '--root', str(root)], env=environment,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            output = result.stdout.decode('utf-8')
            for name in names:
                assert name.casefold() not in output.casefold(), 'A name was printed'
            return result.returncode, output

        git('init', '-q')
        (root / 'clean.txt').write_text('Quillbrook\nWorks\n', encoding='utf-8')
        git('add', 'clean.txt')
        (root / 'untracked.txt').write_text(names[0], encoding='utf-8')
        secret = '\r\n'.join(('', *names, ''))
        cases = 0
        for value, expected in ((None, 'skipped'), ('', 'skipped'), (' \r\n\n', 'skipped'), (secret, 'files 1, places')):
            code, output = run(value)
            assert code == 0 and expected in output, (value is None, code, output)
            cases += 1
        for file, data, place in (
                ('a.json', b'{\n "path": "C:\\\\QUILLBROOK works\\\\x"\n}\n', 'a.json:2'),
                ('b.md', 'one\r\ntwo\r\nу ВИГАДАНІВЦІ, вигаданівка\r\n'.encode('utf-8'), 'b.md:3'),
                ('c.bin', b'\x00\xff\n\xfe quillbrook works \xff', 'c.bin:2'),
                ('d.ps1', 'x\nQuillbrook Works'.encode('utf-16'), 'd.ps1:2'),
                ('e/quillbrook WORKS.txt', b'nothing\n', 'e/***.txt: in the file name')):
            path = root / file
            path.parent.mkdir(exist_ok=True)
            path.write_bytes(data)
            git('add', file)
            code, output = run(secret)
            assert code == 1 and place in output.splitlines(), (file, code, output)
            git('rm', '-q', '--cached', file)
            path.unlink()
            cases += 1
    print(f'Neutral names: {cases} controls passed')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--root', type=Path, default=ROOT, help='another Git checkout')
    parser.add_argument('--self-test', action='store_true')
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return 0
    names = [line.strip() for line in os.environ.get(VARIABLE, '').splitlines() if line.strip()]
    if not names:
        print(f'Neutral names: skipped, {VARIABLE} is not set (a pull request from a fork has no secrets)')
        return 0
    files = tracked(args.root)
    places = list(finds(args.root, files, names))
    for place in places:
        print(place)
    print(f'Neutral names: tracked files {len(files)}, places that hold a name of {VARIABLE} {len(places)}')
    return 1 if places else 0


if __name__ == '__main__':
    sys.exit(main())

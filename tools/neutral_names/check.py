#!/usr/bin/env python3
"""Refuse files and commits that hold a name this public repository must not.

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
The names come from the environment variable NEUTRAL_NAMES, one per line: fixed
strings, upper or lower case alike. They are not in the repository, and nothing
printed here holds one: a find is a file and a line number, and a name inside a
file's own name is shown as ***. Without the variable the check says that it
was skipped and passes: a pull request from a fork gets no secrets.

The tracked files are read as they stand now. --commits origin/main..HEAD reads
those commits instead: the people and addresses each is signed with, its message,
and every file it brought, also one that a later commit took away again.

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


def text_of(data):
    """The content of a file as text; bytes that are not text keep their places."""
    if data[:2] in (b'\xff\xfe', b'\xfe\xff'):
        return data.decode('utf-16', 'replace')
    return data.decode('utf-8', 'surrogateescape')


def tracked(root):
    listing = subprocess.run(['git', 'ls-files', '-z'], cwd=root, stdout=subprocess.PIPE, check=True).stdout
    return [name for name in listing.decode('utf-8', 'surrogateescape').split('\0') if name]


def working(root):
    """The tracked files with their contents; None for a submodule, or a file deleted and not committed yet."""
    for name in tracked(root):
        path = Path(root) / name
        if path.is_symlink():
            yield name, os.fsencode(os.readlink(path))
        else:
            yield name, path.read_bytes() if path.is_file() else None


def committed(root, span):
    """What the commits of a range brought: each commit as Git keeps it, each directory, which has the names of
    what lies in it, and each file. Git names a file once and by one path: another it had is only in a directory."""
    listing = subprocess.run(['git', 'rev-list', '--objects', span, '--'], cwd=root, stdout=subprocess.PIPE, check=True).stdout
    with subprocess.Popen(['git', 'cat-file', '--batch'], cwd=root, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as reader:
        for line in listing.decode('utf-8', 'surrogateescape').split('\n')[:-1]:
            number, _, name = line.partition(' ')
            reader.stdin.write(number.encode('ascii') + b'\n')
            reader.stdin.flush()
            _, kind, size = reader.stdout.readline().split()
            data = reader.stdout.read(int(size) + 1)[:-1]
            if kind == b'commit':
                yield 'commit ' + number[:10], data
            elif kind == b'tree':
                yield 'directory ' + (name or '.'), data
            else:
                yield name, data
        reader.stdin.close()


def finds(files, names):
    """The places that hold a name, each printable as it is."""
    hidden = re.compile('|'.join(map(re.escape, sorted(names, key=len, reverse=True))), re.IGNORECASE)
    folded = [name.casefold() for name in names]
    for name, data in files:
        shown = hidden.sub('***', name).encode('utf-8', 'backslashreplace').decode('utf-8')
        if any(term in shown.casefold() for term in folded):
            shown = '***'  # a spelling the pattern does not know
        if any(term in name.casefold() for term in folded):
            yield shown + ': in the file name'
        text = text_of(data or b'')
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

        def run(value, *arguments):
            environment = {key: item for key, item in os.environ.items() if key != VARIABLE}
            environment['PYTHONIOENCODING'] = 'utf-8'
            if value is not None:
                environment[VARIABLE] = value
            result = subprocess.run([sys.executable, '-B', __file__, '--root', str(root), *arguments], env=environment,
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

        def commit(message, person='A Person', address='person@example.org'):
            git('-c', 'user.name=' + person, '-c', 'user.email=' + address, '-c', 'commit.gpgsign=false',
                'commit', '-q', '--allow-empty', '-m', message)

        def move(old, new):
            git('mv', old, new)
            commit('Move')

        # What a later commit takes away again, or gives another name, was brought all the same.
        commit('First of all: Quillbrook Works')
        for prepare, place in (
                (lambda: commit('Nothing to hide'), None),
                (lambda: commit('As asked by QUILLBROOK works'), 'commit'),
                (lambda: commit('Nothing to hide', address='person@quillbrook works.example'), 'commit'),
                (lambda: commit('Nothing to hide', person='Вигаданівка'), 'commit'),
                (lambda: ((root / 'gone.txt').write_text('one\nQuillbrook Works\n', encoding='utf-8'), git('add', 'gone.txt'),
                          commit('Add'), git('rm', '-q', 'gone.txt'), commit('Take away')), 'gone.txt:2'),
                (lambda: (move('clean.txt', 'Quillbrook Works.txt'), move('Quillbrook Works.txt', 'clean.txt')), 'directory .:'),
                (lambda: ((root / 'line\u2028end.txt').write_text('x', encoding='utf-8'), git('add', 'line\u2028end.txt'), commit('Add')), None)):
            git('tag', '-f', 'before')
            prepare()
            code, output = run(secret, '--commits', 'before..HEAD')
            assert code == (1 if place else 0) and (not place or place in output), (place, code, output)
            cases += 1
    print(f'Neutral names: {cases} controls passed')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--root', type=Path, default=ROOT, help='another Git checkout')
    parser.add_argument('--commits', metavar='RANGE', help='read these commits, such as origin/main..HEAD, not the files')
    parser.add_argument('--self-test', action='store_true')
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return 0
    names = [line.strip() for line in os.environ.get(VARIABLE, '').splitlines() if line.strip()]
    if not names:
        print(f'Neutral names: skipped, {VARIABLE} is not set (a pull request from a fork has no secrets)')
        return 0
    files = list(committed(args.root, args.commits) if args.commits else working(args.root))
    places = list(finds(files, names))
    for place in places:
        print(place)
    what = 'commits and their files' if args.commits else 'tracked files'
    print(f'Neutral names: {what} {len(files)}, places that hold a name of {VARIABLE} {len(places)}')
    return 1 if places else 0


if __name__ == '__main__':
    sys.exit(main())

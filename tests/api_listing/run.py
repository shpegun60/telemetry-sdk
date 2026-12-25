#!/usr/bin/env python3
"""tools/api_listing/check.py against a base, in a git repository of three lines: what may still
change (api/unfrozen.txt) may be changed, what is frozen may not, nor be thawed; freezing is free. MIT.

    python3 -B tests/api_listing/run.py"""
import contextlib
import importlib.util
import io
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('api_listing', ROOT / 'tools/api_listing/check.py')
check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check)

FROZEN, OLD, NEW = 'member A property x: int', 'member B[] property y: int', 'member B[] property z: int'
PATTERNS = '# B: nobody has worked with it yet.\n\nmember B* property *\n'


def main():
    with tempfile.TemporaryDirectory() as folder:
        repo = check.ROOT = Path(folder)

        def git(*args):
            subprocess.run(['git', '-c', 'user.name=t', '-c', 'user.email=t@t', '-c', 'commit.gpgsign=false', *args],
                           cwd=repo, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

        def state(patterns, *lines, version='1.0.0', notes='none'):
            for name, text in (('api/listing.txt', '\n'.join(lines) + '\n'), ('api/unfrozen.txt', patterns),
                               ('VERSION', version + '\n'), (check.NOTES, notes + '\n')):
                path = repo / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text, encoding='utf-8', newline='\n')
                git('add', name)
            git('commit', '--allow-empty', '-m', 'state')

        def expect(what, code, said, base, change, **more):
            git('checkout', '--detach', 'start')
            state(*base)
            git('tag', '-f', 'base')
            state(*change, **more)
            words = io.StringIO()
            with contextlib.redirect_stdout(words):
                found = check.judge(sorted(change[1:]), 'base')
            if found != code or said not in words.getvalue():
                raise SystemExit(f'FAILED: {what}: {found}, not {code} with "{said}":\n{words.getvalue()}')
            print('ok  ' + what)

        git('init')
        git('commit', '--allow-empty', '-m', 'start')
        git('tag', 'start')
        base = (PATTERNS, FROZEN, OLD)
        expect('a line that may still change is changed', 0, 'allowed: 1 line(s) that might still change',
               base, (PATTERNS, FROZEN, NEW))
        expect('and removed, its pattern with it', 0, '0 of them may still change', base, ('', FROZEN))
        expect('a frozen line is not removed', 1, '  - ' + FROZEN, base, (PATTERNS, OLD))
        expect('nor when the same change covers it', 1, 'not allowed', (PATTERNS, FROZEN, OLD),
               (PATTERNS + 'member A*\n', 'member A property w: int', OLD))
        expect('a frozen line is not thawed', 1, '  - ' + FROZEN, base, (PATTERNS + 'member A*\n', FROZEN, OLD))
        expect('a pattern taken out freezes its lines', 0, '0 of them may still change', base, ('', FROZEN, OLD))
        expect('and what it covered stays then', 1, '  - ' + OLD, ('', FROZEN, OLD), (PATTERNS, FROZEN, NEW))
        expect('a new major version with its notes takes a frozen line', 0, 'the major version rose', base, (PATTERNS, OLD),
               version='2.0.0', notes='x is gone')
        expect('without its notes it does not', 1, 'not allowed', base, (PATTERNS, OLD), version='2.0.0')
        expect('a new line may still change', 0, '3 lines, 2 of them may still change', base, (PATTERNS, FROZEN, OLD, NEW))
        expect('a pattern that covers nothing is a slip', 1, 'member Bee*', base, (PATTERNS + 'member Bee*\n', FROZEN, OLD))


if __name__ == '__main__':
    main()

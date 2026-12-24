#!/usr/bin/env python3
"""The bundled tiny_delegate.hpp is the upstream release its README names (MIT).

The header is vendored without local changes, so a correction made here instead
of upstream has to fail. The README holds the release's SHA-256; the comparison
leaves line endings aside and needs no network. run.py calls it first.
"""
import hashlib
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[3]


def lf_sha(data):
    return hashlib.sha256(data.replace(b'\r\n', b'\n')).hexdigest()


def recorded(readme):
    """The one SHA-256 the README states."""
    found = re.findall(r'\b[0-9a-f]{64}\b', readme)
    if len(found) != 1:
        raise RuntimeError(f'lib/delegate/README.md: expected one SHA-256, found {len(found)}')
    return found[0]


def check(root=ROOT):
    directory = Path(root) / 'lib/delegate'
    expected = recorded((directory / 'README.md').read_text(encoding='utf-8'))
    header = (directory / 'tiny_delegate.hpp').read_bytes()
    if lf_sha(header) != expected:
        raise RuntimeError('lib/delegate/tiny_delegate.hpp is not the release its README names: '
                           f'SHA-256 {lf_sha(header)}, README {expected}')
    # The check itself: other line endings pass, any one changed byte does not.
    text = header.replace(b'\r\n', b'\n')
    if lf_sha(text.replace(b'\n', b'\r\n')) != expected:
        raise RuntimeError('Line endings changed the comparison')
    for at in (0, len(text) // 2, len(text) - 1):
        if lf_sha(text[:at] + bytes([text[at] ^ 1]) + text[at + 1:]) == expected:
            raise RuntimeError(f'A changed byte at {at} was accepted')
    return expected


if __name__ == '__main__':
    try:
        print('Bundled tiny_delegate.hpp: ' + check())
    except (OSError, RuntimeError) as error:
        sys.exit(str(error))

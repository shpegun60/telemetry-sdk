#!/usr/bin/env python3
"""MyDevice.hpp with the lines of my_device/README.md in it. MIT.

The page tells its reader to put these lines above the `// >>>` marks. This does
the same, letter for letter, so that what the page promises is compiled and run.
"""
import argparse
from pathlib import Path
import re

DEVICE = Path(__file__).resolve().parents[1] / 'my_device'
MARKS = {
    'values': '// >>> Your values and functions go above this line.',
    'begin': '// >>> Your pins go above this line.',
    'poll': '// >>> Your repeating work goes above this line.',
    'list': '// >>> Your lines go above this one, each with a comma at its end.',
}


def readme_lines():
    """[(place, lines)] in the order of the page."""
    page = (DEVICE / 'README.md').read_text(encoding='utf-8')
    found = re.findall(r'<!-- lines: (\w+) -->\n```cpp\n(.*?)```\n', page, re.DOTALL)
    if page.count('<!-- lines:') != len(found) or {place for place, _ in found} != set(MARKS):
        raise RuntimeError('README.md: every marked block names a place and is followed by its code')
    return found


def insert(source, additions):
    for place, lines in additions:
        mark = MARKS[place]
        if source.count(mark) != 1:
            raise RuntimeError('MyDevice.hpp must hold this mark once: ' + mark)
        start = source.rindex('\n', 0, source.index(mark)) + 1
        source = source[:start] + lines + source[start:]
    return source


def write_device(directory, additions):
    """MyDevice.hpp with these additions, in a directory of its own."""
    directory.mkdir(parents=True, exist_ok=True)
    source = (DEVICE / 'MyDevice.hpp').read_text(encoding='utf-8')
    (directory / 'MyDevice.hpp').write_text(insert(source, additions), encoding='utf-8', newline='\n')
    return directory


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    write_device(parser.parse_args().directory, readme_lines())

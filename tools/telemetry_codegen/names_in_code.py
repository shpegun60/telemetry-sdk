"""The device's names in a program's own files: those it lacks, and those that mean something else now.

    python telemetry_codegen names <list>

telemetry_device_types() writes the list and runs this when a QML, C++ or JavaScript file of the
program or a description changed. Every finding is a warning with its file and line, in the form
an IDE opens; none of them stops the build.

- A path written in QML (`path:`, `paths:`, `watchPaths:`) or in a call by name
  (`endpoint("room/Limit")`, `watch({"room/Limit"}, ...)`) that no description has.
- A place that uses a value whose unit, range, type or access is another than in the last program that
  was built, or a Command that asks the person now and did not: by its path, or as `device.room.Limit`. For a member of a struct also where the
  struct is used as a whole, and there also when its members stand in another order. This is
  said at every build until one succeeds, since then the build keeps the new description as the
  last one; so the list's stamp is written only when there is nothing of this kind to say.

A path put together while the program runs is not seen.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import bisect
import re
import sys
from pathlib import Path

from .changes import changes, line
from .generators.session import accesses
from .parser import InvalidDescriptor
from .schema import load_schema
from .values import STRUCT, innermost, visible

SAID = ("type", "access", "ask", "unit", "range", "order")
CPP = re.compile(r"""//[^\n]*|/\*.*?(?:\*/|\Z)|(?:u8|[uUL])?R"(?P<raw>[^()\\\s]{0,16})\(.*?\)(?P=raw)"|"(?:\\.|[^"\\\n])*"|(?<![0-9A-Fa-f])'(?:\\.|[^'\\\n])*'""", re.S)
SCRIPT = re.compile(r"""//[^\n]*|/\*.*?(?:\*/|\Z)|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'|`(?:\\.|[^`\\])*`""", re.S)
CALL = re.compile(r"\b(endpoint|watch)\s*\(")
# A string is blank where this looks, so what follows is only looked at.
PROPERTY = re.compile(r"\b(?:path|paths|watchPaths)\s*[:=](?!=)(?=(\s*\[)?)")
# A connection that is held to no types on purpose: another device, used by names of its own.
BY_NAME = re.compile(r"""\bsetTypes\s*\(\s*(?:u?""|QString\s*(?:\(\s*\)|\{\s*\})|QStringLiteral\(""\)|\{\s*\})"""
                     r"""|\btypes\s*[:=]\s*(?:""|'')""")
# A name put together while the program runs.
MADE_UP = re.compile(r"\+|\.\s*arg\s*\(")


def _blank(text):
    """The same places, nothing in them."""
    return re.sub(r"[^\n]", " ", text)


class Source:
    """One file: its text without comments, the text without strings too, the strings, and its lines."""

    def __init__(self, name):
        self.name, self.cpp = name, not name.lower().endswith((".qml", ".js", ".mjs"))
        text = Path(name).read_text(encoding="utf-8", errors="replace")
        tokens = CPP if self.cpp else SCRIPT
        self.text = tokens.sub(lambda found: _blank(found[0]) if found[0].startswith("/") else found[0], text)
        self.code = tokens.sub(lambda found: _blank(found[0]), text)
        # (place, what it says); no path has a backslash in it, so one that has is none.
        self.strings = [(found.start(), found[0][1:-1]) for found in tokens.finditer(text)
                        if found[0][0] == '"' or (found[0][0] == "'" and not self.cpp) if "\\" not in found[0]]
        self.starts = [0, *(found.end() for found in re.finditer("\n", text))]

    def line(self, place):
        return bisect.bisect_right(self.starts, place)

    def _until(self, start, stop=""):
        """Where the bracket that is open at start closes, or before it one of stop outside every other."""
        depth = 0
        for place in range(start, len(self.code)):
            char = self.code[place]
            if char in "([{":
                depth += 1
            elif char in ")]}":
                if depth == 0:
                    return place
                depth -= 1
            elif char in stop and depth == 0:
                return place
        return len(self.code)

    def named(self):
        """(place, path) of every path written where only a path of the device can stand."""
        spans = []
        for found in CALL.finditer(self.code):
            # The first argument: one name, or the list of a watch.
            spans.append((found.end(), self._until(found.end(), ","), False))
        for found in () if self.cpp else PROPERTY.finditer(self.code):
            start = found.end(1) if found[1] else found.end()
            spans.append((start, self._until(start, "" if found[1] else "\n;"), True))
        for start, end, script in spans:
            if MADE_UP.search(self.code, start, end):
                continue
            for place, path in self.strings[bisect.bisect_left(self.strings, (start, "")):]:
                if place >= end:
                    break
                # Other elements have a path as well: of a file, of a drawing.
                if path and (not script or re.fullmatch(r"[^/]+(?:/[^/]+)+", path)):
                    yield place, path


def _plain(path):
    """A path with its places in arrays left out: adc/Channels[3].gain is adc/Channels[].gain."""
    return re.sub(r"\[\d+\]", "[]", path)


def _known(schema):
    """Every path a program may write: groups, endpoints, members, and elements of arrays."""
    known, types = set(), schema.types

    def walk(path, type_id):
        known.add(path)
        inner, levels = innermost(types, type_id)
        for count in range(1, levels.count("[]") + 1):
            known.add(path + "[]" * count)
        if types[inner]["kind"] == STRUCT:
            for child, name in types[inner]["members"]:
                walk(f"{path}{levels}.{name}", child)
    for endpoint in schema.endpoints:
        path = schema.endpoint_path(endpoint)
        if endpoint.category == 1:
            walk(path, endpoint.value_type)
        else:
            known.add(path)
        parts = path.split("/")
        known.update("/".join(parts[:count]) for count in range(1, len(parts)))
    return known


def _endpoint_of(path):
    """The path without its members and elements."""
    return re.split(r"[.\[]", path, maxsplit=1)[0]


def _touches(used, changed, order):
    """Whether a use of one path is one of what changed at another: itself, a whole it is in, a part of it.

    order: the members stand in another order, which one of them, used by its name, is not touched by.
    """
    ways = [(used, changed), (changed, used)]
    if order:
        ways = [(re.sub(r"(\[\])+$", "", used), changed)]
    return any(whole == part or (part.startswith(whole) and part[len(whole)] in ".[") for whole, part in ways)


class Set:
    """One set of types: its description now, and what is otherwise than in the last program built."""

    def __init__(self, name, descriptor, last):
        self.name = name
        self.schema = load_schema(Path(descriptor).read_bytes())
        self.known = _known(self.schema)
        self.changed = {}
        if Path(last).is_file():
            for row in changes(load_schema(Path(last).read_bytes()), self.schema):
                # The order of the values themselves changes nothing where one is used.
                # A member gone or new may move those after it: told where typed code has the struct whole,
                # which may write it in braces. A name asks for a member by itself.
                member = row.what in ("added", "gone") and _endpoint_of(row.path) != row.path
                if (row.what in SAID or member) and row.path:
                    self.changed.setdefault(_endpoint_of(row.path), []).append(
                        (row.path, line(row), row.what == "order", member))
        chains = zip(self.schema.endpoints, accesses(self.schema))
        self.chains = [(path, re.compile(r"\b" + r"\s*\.\s*".join(map(re.escape, chain.split("."))) + r"\b"))
                       for path, chain in ((self.schema.endpoint_path(endpoint), chain) for endpoint, chain in chains)
                       if path in self.changed]


def findings(sets, sources, others=False):
    """(source, line, words) of everything there is to say; others: a device has no types on purpose."""
    known = set().union(*(each.known for each in sets))
    groups = {path.split("/")[0] for path in known}
    who = "no device of this program has" if len(sets) > 1 else "the device has nothing at"
    for source in sources:
        said = {}  # in the order of the description where one line has several
        for place, path in source.named():
            missing = _plain(path) not in known
            # Of a device that is used by its names nothing is known here.
            if missing and not (others and path.split("/")[0] not in groups):
                said[source.line(place), f'{who} "{visible(path)}"'] = True
        for each in sets:
            for place, path in source.strings:
                path = _plain(path)
                for changed, words, order, member in each.changed.get(_endpoint_of(path), ()):
                    if not member and _touches(path, changed, order):
                        said[source.line(place), words] = True
            for path, chain in each.chains if source.cpp else ():
                for found in chain.finditer(source.code):
                    said.update({(source.line(found.start()), words): True for _, words, *_ in each.changed[path]})
        for number, words in sorted(said, key=lambda row: row[0]):
            yield source.name, number, words


def main(name):
    """Reads the list, says what there is, and writes the stamp when nothing has to be said again."""
    stamp, sets, files = None, [], []
    for row in Path(name).read_text(encoding="utf-8").splitlines():
        what, _, rest = row.partition("\t")
        if what == "stamp":
            stamp = Path(rest)
        elif what == "types":
            sets.append(rest.split("\t"))
        elif what == "file":
            files.append(rest)
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", newline="\n")
    try:
        sets = [Set(*each) for each in sets]
    except (InvalidDescriptor, OSError):
        return  # The types cannot be made of it either, and that is said there.
    sources = [Source(each) for each in files if Path(each).is_file()]
    others = any(BY_NAME.search(source.text) for source in sources)
    for file, number, words in findings(sets, sources, others):
        print(f"{Path(file).as_posix()}:{number}: warning: {words}", flush=True)
    if any(each.changed for each in sets):
        stamp.unlink(missing_ok=True)
    else:
        stamp.write_text("", encoding="utf-8")

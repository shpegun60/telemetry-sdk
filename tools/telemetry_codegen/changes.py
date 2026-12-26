"""What a device describes otherwise than before, one row for each change, and the row as a line.

The same rows and words as lib/integration/qt/DescriptionChanges.cpp, which a program
shows when it refuses a device; here for the build, which says where the program uses
what has changed. tests/device_types holds the two to each other, line by line.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
from typing import NamedTuple

from . import table
from .values import ARRAY, ENUM, SCALAR, STRUCT, innermost, range_text, step_text, value_text, visible

SHOWN_ITEMS, SHOWN_OF_MORE, SHOWN_TEXT = 8, 4, 160


class Row(NamedTuple):
    what: str  # added, gone, type, access, unit, range, step, default, order or other
    path: str
    was: str = ""
    now: str = ""
    answer: bool = False


def line(row):
    """The row as one short line: room/Limit is in K now, was in °C."""
    of = visible(row.path) + (" (its answer)" if row.answer else "")
    was, now = visible(row.was), visible(row.now)

    def changed(verb, thing, inside=""):
        return (of + (f" has no {thing}" if not now else verb + inside + now)
                + (f" now, had no {thing}" if not was else " now, was " + inside + was))
    if row.what in ("added", "gone"):
        return of + (" is new" if row.what == "added" else " is gone")
    if row.what in ("type", "access"):
        return changed(" is ", "type")
    if row.what == "unit":
        return changed(" is ", "unit", "in ")
    if row.what in ("range", "step", "default"):
        return changed(f" has the {row.what} ", row.what)
    if row.what == "order":
        return of + " has its members in another order" if row.path else "the same things stand in another order"
    return (of + " has another attribute of the application's own" if row.path
            else "something else in the description is another")


def _type_text(schema, type_id):
    item = schema.types[type_id]
    if item["kind"] == ARRAY:
        return f"{_type_text(schema, item['element'])}[{item['count']}]"
    if item["kind"] in (ENUM, STRUCT):
        return item.get("name") or ("a list of names" if item["kind"] == ENUM else "a struct")
    return table.SCALAR_LABELS[item["code"]] if item["kind"] == SCALAR else "nothing"


def _endpoint_text(schema, endpoint):
    if endpoint.category == 1:
        return _type_text(schema, endpoint.value_type)
    text = "a Command" if endpoint.category == 2 else "a Service"
    if endpoint.request_type:
        text += " that takes " + _type_text(schema, endpoint.request_type)
    if endpoint.category == 3:
        text += (" and answers " if endpoint.request_type else " that answers ") + _type_text(
            schema, endpoint.response_type)
    return text


def _names_text(item, other):
    entries, there = item["entries"], set(other["entries"])
    whole = len(entries) <= SHOWN_ITEMS
    names = [f"{name} ({code})" for code, name in entries if whole or (code, name) not in there]
    text = ", ".join(names if whole else names[:SHOWN_OF_MORE])
    return text if whole else f"{len(entries)} names" + (" with " + text if text else "")


def _kind_name(kind):
    return ("nothing", "a number", "a list of names", "a struct", "an array")[kind]


def _shown(schema, type_id, value):
    text = value_text(schema.types, type_id, value, whole=False)
    return text[:SHOWN_TEXT] + "..." if len(text) > SHOWN_TEXT else text


class _Comparison:
    def __init__(self, was, now):
        self.was, self.now, self.rows, self.answer = was, now, [], False
        self._same, self._others = {}, [self._other(was), self._other(now)]

    @staticmethod
    def _other(schema):
        """The attributes that are not the four limits, by the record that has them."""
        found = {}
        for item in schema.attributes:
            if item["tag"] > 4:
                found.setdefault((item["record"], item["id"]), []).append((item["tag"], item["value"]))
        return found

    def other(self, record, was_id, now_id):
        return self._others[0].get((record, was_id)) == self._others[1].get((record, now_id))

    def row(self, what, path, was="", now=""):
        self.rows.append(Row(what, path, was, now, self.answer))

    def endpoint(self, a, b, path):
        if a.category != b.category:
            kind = [("a value, " if each.category == 1 else "") + _endpoint_text(schema, each)
                    for schema, each in ((self.was, a), (self.now, b))]
            return self.row("type", path, *kind)
        texts = _endpoint_text(self.was, a), _endpoint_text(self.now, b)
        told = a.category != 1 and texts[0] != texts[1]
        if told:
            self.row("type", path, *texts)
        if a.category == 1:
            if a.capabilities != b.capabilities:
                self.row("access", path, *("read and written" if each.capabilities == 3 else "only read"
                                           for each in (a, b)))
            self.value(path, a.value_type, self.was.field_limits(a), b.value_type, self.now.field_limits(b))
        else:
            self.value(path, a.request_type, {}, b.request_type, {}, told)
            if a.category == 3:
                self.answer = True
                self.value(path, a.response_type, {}, b.response_type, {}, told)
                self.answer = False
        if not self.other(("", "field", "command", "service")[a.category], a.id, b.id):
            self.row("other", path)

    def value(self, path, a, before, b, now, told=False):
        """A value at a path, then the members of its struct, or of the structs an array holds."""
        texts = _type_text(self.was, a), _type_text(self.now, b)
        (inner_a, levels), (inner_b, _) = innermost(self.was.types, a), innermost(self.now.types, b)
        x, y = self.was.types[inner_a], self.now.types[inner_b]
        another = texts[0] != texts[1] or x["kind"] != y["kind"]
        if another:
            if not told:
                self.row("type", path, *(texts if texts[0] != texts[1]
                                         else (_kind_name(x["kind"]), _kind_name(y["kind"]))))
        elif x["kind"] == ENUM and not self.same(inner_a, inner_b):
            if x["entries"] != y["entries"]:
                self.row("type", path, _names_text(x, y), _names_text(y, x))
            elif not self.same(x["underlying"], y["underlying"]):
                self.row("type", path, _type_text(self.was, x["underlying"]), _type_text(self.now, y["underlying"]))
            else:
                self.row("other", path)
        self.limits(path, a, before, b, now, another)
        if x["kind"] == STRUCT == y["kind"] and not self.same(inner_a, inner_b):
            self.members(path, path + levels, inner_a, inner_b)

    def members(self, path, within, a, b):
        x, y = self.was.types[a]["members"], self.now.types[b]["members"]
        was_limits, now_limits = self.was.member_limits(a), self.now.member_limits(b)
        places = {name: index for index, (_, name) in enumerate(y)}
        gone, last, moved = [], 0, False
        for index, (child, name) in enumerate(x):
            at = places.pop(name, None)
            if at is None:
                gone.append((child, name))
                continue
            moved, last = moved or at < last, max(last, at)
            self.value(f"{within}.{name}", child, was_limits.get(index, {}), y[at][0], now_limits.get(at, {}))
        for child, name in gone:
            self.row("gone", f"{within}.{name}", _type_text(self.was, child))
        for name, at in places.items():
            self.row("added", f"{within}.{name}", "", _type_text(self.now, y[at][0]))
        if moved:
            self.row("order", path)
        if not self.other("type", a, b):
            self.row("other", path)

    def limits(self, path, a, before, b, now, another):
        types = self.was.types, self.now.types

        def tell(what, text):
            texts = [text(each, type_id, limits[what]) if what in limits else ""
                     for each, type_id, limits in ((types[0], a, before), (types[1], b, now))]
            if texts[0] != texts[1]:
                self.row(what, path, *texts)
        tell("unit", lambda _, __, unit: unit)
        tell("range", range_text)
        tell("step", step_text)
        kinds = types[0][a]["kind"], types[1][b]["kind"]
        if another and kinds != (SCALAR, SCALAR):
            return
        both = "default" in before and "default" in now
        if both and kinds[0] == ARRAY and _shown(self.was, a, before["default"]) == _shown(self.now, b, now["default"]):
            elements = types[0][a]["element"], types[1][b]["element"]
            for index, pair in enumerate(zip(before["default"], now["default"])):
                if pair[0] != pair[1]:
                    return self.row("default", path, f"{_shown(self.was, elements[0], pair[0])} at [{index}]",
                                    f"{_shown(self.now, elements[1], pair[1])} at [{index}]")
            return
        texts = [_shown(schema, type_id, limits["default"]) if "default" in limits else ""
                 for schema, type_id, limits in ((self.was, a, before), (self.now, b, now))]
        if texts[0] != texts[1] or (both and before["default"] != now["default"] and not another):
            self.row("default", path, *texts)

    def same(self, a, b):
        """Whether two types are the same to the last limit, whatever their numbers are."""
        if (a, b) not in self._same:
            self._same[a, b] = self._same_types(self.was.types[a], self.now.types[b])
        return self._same[a, b]

    def _same_types(self, a, b):
        if (a["kind"] != b["kind"] or a.get("name") != b.get("name") or a.get("limits") != b.get("limits")
                or not self.other("type", a["id"], b["id"])):
            return False
        if a["kind"] == SCALAR:
            return a["code"] == b["code"]
        if a["kind"] == ARRAY:
            return a["count"] == b["count"] and self.same(a["element"], b["element"])
        if a["kind"] == ENUM:
            return a["entries"] == b["entries"] and self.same(a["underlying"], b["underlying"])
        if a["kind"] == STRUCT:
            return len(a["members"]) == len(b["members"]) and all(
                x[1] == y[1] and self.same(x[0], y[0]) for x, y in zip(a["members"], b["members"]))
        return True


def changes(was, now):
    """Every change between two schemas, in the order of the first; [] for the same description."""
    if was.descriptor_sha256 == now.descriptor_sha256:
        return []
    comparison = _Comparison(was, now)
    places = {}
    for index, endpoint in enumerate(now.endpoints):
        places.setdefault(now.endpoint_path(endpoint), []).append(index)
    taken, last, moved = set(), 0, False
    for endpoint in was.endpoints:
        path = was.endpoint_path(endpoint)
        there = places.get(path, ())
        at = next((index for index in there if now.endpoints[index].category == endpoint.category),
                  there[0] if there else None)
        if at is None or at in taken:
            comparison.row("gone", path, _endpoint_text(was, endpoint))
            continue
        taken.add(at)
        if now.endpoints[at].category == endpoint.category:
            moved, last = moved or at < last, max(last, at)
        comparison.endpoint(endpoint, now.endpoints[at], path)
    for index, endpoint in enumerate(now.endpoints):
        if index not in taken:
            comparison.row("added", now.endpoint_path(endpoint), "", _endpoint_text(now, endpoint))
    if moved:
        comparison.row("order", "")
    if not comparison.rows:
        comparison.row("other", "")
    return comparison.rows

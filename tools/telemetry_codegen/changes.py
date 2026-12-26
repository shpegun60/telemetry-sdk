"""What a device describes otherwise than before, one row for each change, and the row as a line.

The same rows and words as lib/integration/qt/DescriptionChanges.cpp, which a program
shows when it refuses a device; here for the build, which says where the program uses
what has changed. tests/device_types holds the two to each other, line by line.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
from typing import NamedTuple

from . import table
from .parser import LIMIT_KEYS, limit_item, number_code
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


def _field_bytes(schema, endpoint):
    """What a Field declares, each limit as the bytes the descriptor has for it."""
    if endpoint.category != 1:
        return {}
    first = schema.raw["catalogs"][0][endpoint.catalog_index]["first"]
    items = schema.raw["endpoints"][0][first + (endpoint.id & 0xffff)].get("attributes", ())
    return {LIMIT_KEYS[tag]: value for tag, value in items if tag in LIMIT_KEYS}


def _member_bytes(schema, type_id):
    """The same for the members of a struct type, by member index."""
    item, found = schema.types[type_id], {}
    count = len(item["members"])
    for tag, value in item.get("attributes", ()):
        at = (count + 7) // 8
        for index, (child, _) in enumerate(item["members"]) if tag in LIMIT_KEYS else ():
            if value[index >> 3] >> (index & 7) & 1:
                size, _ = limit_item(schema.types, tag, child, value, at, len(value))
                found.setdefault(index, {})[LIMIT_KEYS[tag]] = value[at:at + size]
                at += size
    return found


def _shown(schema, type_id, value):
    text = value_text(schema.types, type_id, value, whole=False)
    return text[:SHOWN_TEXT] + "..." if len(text) > SHOWN_TEXT else text


# No limits: as values and as bytes.
NONE = ({}, {})


class _Comparison:
    def __init__(self, was, now):
        self.was, self.now, self.rows, self.answer = was, now, [], False
        self._same, self._areas = {}, [self._attributes(was), self._attributes(now)]

    @staticmethod
    def _attributes(schema):
        """The attributes as bytes, by the record that has them."""
        found = {}
        for item in schema.attributes:
            found.setdefault((item["record"], item["id"]), []).append((item["tag"], item["value"]))
        return found

    def same_attributes(self, record, was_id, now_id, limits=False):
        """Whether two records have the same attributes beside the four limits; limits: those as well."""
        was, now = ([item for item in area.get((record, ident), ()) if limits or item[0] not in LIMIT_KEYS]
                    for area, ident in zip(self._areas, (was_id, now_id)))
        return was == now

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
            self.value(path, a.value_type, (self.was.field_limits(a), _field_bytes(self.was, a)),
                       b.value_type, (self.now.field_limits(b), _field_bytes(self.now, b)))
        else:
            self.value(path, a.request_type, NONE, b.request_type, NONE, told)
            if a.category == 3:
                self.answer = True
                self.value(path, a.response_type, NONE, b.response_type, NONE, told)
                self.answer = False
        if not self.same_attributes(("", "field", "command", "service")[a.category], a.id, b.id):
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
        was_limits, now_limits = ([schema.member_limits(type_id), _member_bytes(schema, type_id)]
                                  for schema, type_id in ((self.was, a), (self.now, b)))
        places = {name: index for index, (_, name) in enumerate(y)}
        gone, last, moved = [], 0, False
        for index, (child, name) in enumerate(x):
            at = places.pop(name, None)
            if at is None:
                gone.append((child, name))
                continue
            moved, last = moved or at < last, max(last, at)
            self.value(f"{within}.{name}", child, [each.get(index, {}) for each in was_limits],
                       y[at][0], [each.get(at, {}) for each in now_limits])
        for child, name in gone:
            self.row("gone", f"{within}.{name}", _type_text(self.was, child))
        for name, at in places.items():
            self.row("added", f"{within}.{name}", "", _type_text(self.now, y[at][0]))
        if moved:
            self.row("order", path)
        if not self.same_attributes("type", a, b):
            self.row("other", path)

    def limits(self, path, a, before, b, now, another):
        """Of the same numbers the bytes tell; of another type what is written does."""
        types = self.was.types, self.now.types
        (before, was_bytes), (now, now_bytes) = before, now
        same_numbers = number_code(types[0], a) == number_code(types[1], b)

        def tell(what, text):
            if same_numbers and was_bytes.get(what) == now_bytes.get(what):
                return
            texts = [text(schema, type_id, limits[what]) if what in limits else ""
                     for schema, type_id, limits in ((self.was, a, before), (self.now, b, now))]
            if texts[0] != texts[1] or (same_numbers and not another):
                self.row(what, path, *texts)
        if before.get("unit") != now.get("unit"):
            self.row("unit", path, before.get("unit", ""), now.get("unit", ""))
        tell("range", lambda schema, type_id, bounds: range_text(schema.types, type_id, bounds))
        tell("step", lambda schema, type_id, step: step_text(schema.types, type_id, step))
        kinds = types[0][a]["kind"], types[1][b]["kind"]
        if another and kinds != (SCALAR, SCALAR):
            return
        if (kinds[0] == ARRAY and "default" in before and "default" in now
                and _shown(self.was, a, before["default"]) == _shown(self.now, b, now["default"])):
            was, now_ = was_bytes["default"], now_bytes["default"]
            at = next((place for place, pair in enumerate(zip(was, now_)) if pair[0] != pair[1]), None)
            if at is not None:
                elements = types[0][a]["element"], types[1][b]["element"]
                index = at // types[0][elements[0]]["wire"]
                self.row("default", path, *(f"{_shown(schema, element, limits['default'][index])} at [{index}]" for
                                            schema, element, limits in ((self.was, elements[0], before),
                                                                        (self.now, elements[1], now))))
            return
        tell("default", _shown)

    def same(self, a, b):
        """Whether two types are the same to the last limit, whatever their numbers are."""
        if (a, b) not in self._same:
            self._same[a, b] = self._same_types(self.was.types[a], self.now.types[b])
        return self._same[a, b]

    def _same_types(self, a, b):
        if (a["kind"] != b["kind"] or a.get("name") != b.get("name")
                or not self.same_attributes("type", a["id"], b["id"], limits=True)):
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

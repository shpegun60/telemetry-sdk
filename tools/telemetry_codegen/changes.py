"""What a device describes otherwise than before, one row for each change, and the row as a line.

The same rows and words as lib/integration/qt/DescriptionChanges.cpp, which a program
shows when it refuses a device; here for the build, which says where the program uses
what has changed. tests/device_types holds the two to each other, line by line.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
from typing import NamedTuple

from . import table
from .parser import SDK_TAGS
from .values import (ARRAY, ENUM, SCALAR, STRUCT, ask_text, decimals_text, innermost, range_text, step_text, value_text,
                     visible)

SHOWN_ITEMS, SHOWN_OF_MORE, SHOWN_TEXT = 8, 4, 160


class Row(NamedTuple):
    what: str  # added, gone, type, access, ask, unit, range, step, decimals, default, order or other
    path: str
    was: str = ""
    now: str = ""
    answer: bool = False
    stands_before: str = ""  # of a member new or gone: the first after it that both have, moved by it or not


def line(row):
    """The row as one short line: room/Limit is in K now, was in °C."""
    of = visible(row.path) + (" (its answer)" if row.answer else "")
    was, now = visible(row.was), visible(row.now)

    def changed(verb, thing, inside=""):
        return (of + (f" has no {thing}" if not now else verb + inside + now)
                + (f" now, had no {thing}" if not was else " now, was " + inside + was))
    if row.what in ("added", "gone"):
        words, stands = (" is new", " and stands before ") if row.what == "added" else (" is gone", " and stood before ")
        return of + words + (stands + visible(row.stands_before) if row.stands_before else "")
    if row.what in ("type", "access"):
        return changed(" is ", "type")
    if row.what == "unit":
        return changed(" is ", "unit", "in ")
    if row.what in ("range", "step", "default"):
        return changed(f" has the {row.what} ", row.what)
    if row.what == "decimals":
        return changed(" is shown ", "number of decimals", "with ")
    if row.what == "ask":
        if not now:
            return of + " does not ask before it runs now"
        sentence = {"yes": "without a sentence"}
        if was:
            return f"{of} asks {sentence.get(now, now)} before it runs now, was {sentence.get(was, was)}"
        return of + " asks before it runs now" + (": " + now if now != "yes" else "")
    if row.what == "order":
        return changed(" has its members in the order " if row.path else "the same things stand in the order ", "order")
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


def _singles(members, both):
    """The members that only one of two structs has, each with the first one after it that both have."""
    found, after = [], ""
    for child, name in reversed(members):
        if name in both:
            after = name
        else:
            found.append((child, name, after))
    return reversed(found)


def _as_it_was(was, now):
    """Two numbers that are written alike, found without writing them: -0 is not 0."""
    return was == now and (was != 0 or str(was) == str(now))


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
        """Whether two records have the same attributes beside the SDK's own; limits: those as well."""
        was, now = ([item for item in area.get((record, ident), ()) if limits or item[0] not in SDK_TAGS]
                    for area, ident in zip(self._areas, (was_id, now_id)))
        return was == now

    def row(self, what, path, was="", now="", stands_before=""):
        self.rows.append(Row(what, path, was, now, self.answer, stands_before))

    def order(self, path, both, things):
        """The names of what both have, one after another as they stood and as they stand.

        both: (its place now, its name), in the old order. Of many only those from the first one that
        differs: "..., Ki, Kp, ...".
        """
        now = sorted(both)
        first, end, more = 0, len(both), ""
        if len(both) > SHOWN_ITEMS:
            other = [index for index, (x, y) in enumerate(zip(both, now)) if x != y]
            first, end = other[0], min(other[-1] + 1, other[0] + SHOWN_OF_MORE)
            more = f" ({len(both)} {things})"
        self.row("order", path, *(", ".join(
            [*["..."] * bool(first), *(name for _, name in each[first:end]), *["..."] * (end < len(each))]) + more
            for each in (both, now)))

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
            asks = ask_text(self.was.ask(a)), ask_text(self.now.ask(b))
            if asks[0] != asks[1]:
                self.row("ask", path, *asks)
            self.value(path, a.request_type, {}, b.request_type, {}, told)
            if a.category == 3:
                self.answer = True
                self.value(path, a.response_type, {}, b.response_type, {}, told)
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
        was_limits, now_limits = self.was.member_limits(a), self.now.member_limits(b)
        places = {name: index for index, (_, name) in enumerate(y)}
        both, last, moved = [], 0, False
        for index, (child, name) in enumerate(x):
            at = places.get(name)
            if at is None:
                continue
            moved, last = moved or at < last, max(last, at)
            both.append((at, name))
            self.value(f"{within}.{name}", child, was_limits.get(index, {}), y[at][0], now_limits.get(at, {}))
        names = {name for _, name in both}
        for child, name, after in _singles(x, names):
            self.row("gone", f"{within}.{name}", _type_text(self.was, child), "", after)
        for child, name, after in _singles(y, names):
            self.row("added", f"{within}.{name}", "", _type_text(self.now, child), after)
        if moved:
            self.order(path, both, "members")
        if not self.same_attributes("type", a, b):
            self.row("other", path)

    def limits(self, path, a, before, b, now, another):
        """Each side is written by its own types, and what is written tells: the bytes of the two may be laid out otherwise."""
        def tell(what, text):
            texts = [text(schema, type_id, limits[what]) if what in limits else ""
                     for schema, type_id, limits in ((self.was, a, before), (self.now, b, now))]
            if texts[0] != texts[1]:
                self.row(what, path, *texts)
            return texts
        tell("unit", lambda schema, type_id, unit: unit)
        tell("range", lambda schema, type_id, bounds: range_text(schema.types, type_id, bounds))
        tell("step", lambda schema, type_id, step: step_text(schema.types, type_id, step))
        tell("decimals", lambda schema, type_id, decimals: decimals_text(decimals))
        # The default of an array of another length, or of another struct, is another for that reason alone.
        if another and (self.was.types[a]["kind"], self.now.types[b]["kind"]) != (SCALAR, SCALAR):
            return
        was, now_ = tell("default", _shown)
        if was and was == now_:
            # A long one is cut: what is otherwise further on is told, with its place.
            found = self.first_other(a, before["default"], b, now["default"])
            if found:
                place, was, now_ = found
                self.row("default", path, f"{was} at {place.lstrip('.')}", f"{now_} at {place.lstrip('.')}")

    def first_other(self, a, was, b, now):
        """(place, was, now) of the first number or name in which two values differ, or None.

        Each goes by its own types. What only one of them has is told as a change of the type.
        """
        x, y = self.was.types[a], self.now.types[b]
        if x["kind"] != y["kind"]:
            return None
        if x["kind"] == ARRAY:
            inner = ((f"[{index}]", x["element"], p, y["element"], q) for index, (p, q) in enumerate(zip(was, now)))
        elif x["kind"] == STRUCT:
            there = {name: child for child, name in y["members"]}
            inner = ((f".{name}", child, was[name], there[name], now[name]) for child, name in x["members"] if name in there)
        else:
            texts = ("", "") if x["kind"] == SCALAR and _as_it_was(was, now) else (
                _shown(self.was, a, was), _shown(self.now, b, now))
            return ("", *texts) if texts[0] != texts[1] else None
        for step, *pair in inner:
            found = self.first_other(*pair)
            if found:
                return step + found[0], *found[1:]
        return None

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
    taken, both, last, moved = set(), [], 0, False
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
            both.append((at, path))
        comparison.endpoint(endpoint, now.endpoints[at], path)
    for index, endpoint in enumerate(now.endpoints):
        if index not in taken:
            comparison.row("added", now.endpoint_path(endpoint), "", _endpoint_text(now, endpoint))
    if moved:
        comparison.order("", both, "things")
    if not comparison.rows:
        comparison.row("other", "")
    return comparison.rows

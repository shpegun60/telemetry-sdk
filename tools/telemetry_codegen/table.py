"""What a device declares, one line for each value: the inspect table and its CSV.

A row is a Field, a Command or a Service, and below it one row for each member
of its struct, or of its request and its response. The limits are those the
readers of the SDK give for the same path (WireV3, value limits): a member's
are on its struct type, so a struct used twice shows the same ones twice. A
cell stays empty where the device declares nothing.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import csv
import io
from typing import NamedTuple
import unicodedata

from .parser import escape_segment
from .values import ENUM, STRUCT, enum_text, innermost, range_text, step_text, value_text, visible

SCALAR_LABELS = ("()", "bool", "u8", "i8", "u16", "i16", "u32", "i32", "u64", "i64", "f32", "f64")


class Row(NamedTuple):
    path: str
    type: str
    access: str
    unit: str = ""
    range: str = ""
    step: str = ""
    default: str = ""


def type_text(schema, type_id):
    """A type as inspect prints it: the wire name when named, else the generated symbol."""
    item = schema.types[type_id]
    if item["kind"] <= 1:
        return SCALAR_LABELS[type_id]
    if item["kind"] == 4:
        return f"{type_text(schema, item['element'])}[{item['count']}]"
    return item.get("name") or ("enum " if item["kind"] == 2 else "struct ") + f"Type_{type_id}"


def signature(schema, endpoint):
    """A Command or a Service as its request and response types: (adc::Request) -> adc::Reading."""
    request = "" if endpoint.request_type == 0 else type_text(schema, endpoint.request_type)
    return f"({request})" + (" -> " + type_text(schema, endpoint.response_type) if endpoint.category == 3 else "")


def _values(schema, path, type_id, limits, access, whole):
    """The value at a path, then the members of its struct, or of the struct an array holds."""
    types = schema.types
    inner, levels = innermost(types, type_id)
    item = types[inner]
    yield Row(path, type_text(schema, type_id), access, limits.get("unit", ""),
              enum_text(item) if item["kind"] == ENUM
              else range_text(types, type_id, limits["range"]) if "range" in limits else "",
              step_text(types, type_id, limits["step"]) if "step" in limits else "",
              value_text(types, type_id, limits["default"], whole) if "default" in limits else "")
    if item["kind"] == STRUCT:
        yield from _members(schema, path + levels, inner, access, whole)


def _members(schema, path, type_id, access, whole):
    limits = schema.member_limits(type_id)
    for index, (child, name) in enumerate(schema.types[type_id]["members"]):
        yield from _values(schema, f"{path}.{escape_segment(name)}", child, limits.get(index, {}), access, whole)


def rows(schema, whole=False):
    """Every value of every endpoint, in the descriptor's order; whole keeps long arrays in full."""
    for endpoint in schema.endpoints:
        path = schema.endpoint_path(endpoint)
        if endpoint.category == 1:
            yield from _values(schema, path, endpoint.value_type, schema.field_limits(endpoint),
                               "read/write" if endpoint.capabilities == 3 else "read", whole)
            continue
        yield Row(path, signature(schema, endpoint), "command" if endpoint.category == 2 else "service")
        for access, type_id in (("request", endpoint.request_type), ("response", endpoint.response_type)):
            if type_id:
                yield from _members(schema, path, type_id, access, whole)


def _columns(text):
    """Console columns: East Asian wide characters take two, combining marks none."""
    return sum(0 if unicodedata.combining(char) else 2 if unicodedata.east_asian_width(char) in "WF" else 1
               for char in text)


def _wrap(text, width, breaks):
    """Cut a cell into lines of the width, after one of the break characters where there is one."""
    lines = []
    while _columns(text) > width:
        end = 1
        while _columns(text[:end + 1]) <= width:
            end += 1
        cut = end if text[end] == " " else max(text.rfind(char, 0, end) + 1 for char in breaks) or end
        lines.append(text[:cut].rstrip())
        text = text[cut:].lstrip()
    return lines + [text]


# What gives way in a narrow console, one step after another, and to what width: 79 columns
# hold every device. The numbers and the unit are cut only when nothing else is left to give.
WORDS = {"range": 11, "default": 8}
NARROWEST = ({"type": 10}, {"path": 16}, WORDS, {"unit": 5, "step": 5})
BREAKS = {"path": "/.", "type": " :"}


def text(table, width=160):
    """The rows as aligned text no wider than width: a long cell goes on in the lines below it."""
    cells = [Row(*map(visible, row)) for row in table]
    widths = {name: max(_columns(getattr(row, name)) for row in (Row(*Row._fields), *cells))
              for name in Row._fields}
    excess = sum(widths.values()) + 2 * (len(widths) - 1) - width
    words = {name: max([least, *(_columns(word) for row in cells for word in getattr(row, name).split(" "))])
             for name, least in WORDS.items()}
    for floors in (words, *NARROWEST):
        while excess > 0 and any(widths[name] > floors[name] for name in floors):
            widths[max(floors, key=lambda name: widths[name] - floors[name])] -= 1
            excess -= 1
    lines = []
    for row in (Row(*Row._fields), Row(*("-" * widths[name] for name in Row._fields)), *cells):
        parts = [_wrap(cell, widths[name], BREAKS.get(name, " ")) for name, cell in zip(Row._fields, row)]
        for number in range(max(map(len, parts))):
            line = [part[number] if number < len(part) else "" for part in parts]
            lines.append("  ".join(cell + " " * (widths[name] - _columns(cell))
                                   for name, cell in zip(Row._fields, line)).rstrip())
    return "\n".join(lines) + "\n"


def csv_text(table):
    """The rows as RFC 4180 says: a header, commas, CRLF, and quotes doubled inside quotes."""
    output = io.StringIO(newline="")
    writer = csv.writer(output)
    writer.writerow(Row._fields)
    writer.writerows(table)
    return output.getvalue()

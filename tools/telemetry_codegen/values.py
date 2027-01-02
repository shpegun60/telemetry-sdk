"""Declared values as text: numbers, ranges and defaults, spelled one way everywhere.

The inspect table, the generated constants and the comments beside them all
take their numbers from here. A float is the shortest decimal that reads back
to the same value in its own width: an f32 declared as 0.1 is "0.1", as the
client shows it, and not the 0.10000000149011612 a wider float would print.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
from decimal import ROUND_CEILING, ROUND_FLOOR, Context, Decimal
import struct
import unicodedata

BOOL, F32, F64 = 1, 10, 11
SCALAR, ENUM, STRUCT, ARRAY = 1, 2, 3, 4
INFINITY = float("inf")
# A longer array is cut in the table and in comments; the CSV and the constants keep all of it.
SHOWN_ELEMENTS = 8


def _f32_digits(value):
    """The shortest decimal that rounds to this positive f32: the nearest, then the even one, as to_chars."""
    exact = Decimal(value)
    bits, = struct.unpack("<I", struct.pack("<f", value))
    below, = struct.unpack("<f", struct.pack("<I", bits - 1))
    above, = struct.unpack("<f", struct.pack("<I", bits + 1))
    # A reader rounds to the nearest f32, so every decimal between the halfway
    # points reads back; on a halfway point itself the even mantissa wins.
    low = Decimal((below + value) / 2)
    high = Decimal((value + (above if above != INFINITY else 2.0 ** 128)) / 2)
    for digits in range(1, 10):
        near = [Context(prec=digits, rounding=mode).create_decimal(exact) for mode in (ROUND_FLOOR, ROUND_CEILING)]
        near = [item for item in near if low < item < high or (bits % 2 == 0 and item in (low, high))]
        if near:
            return min(near, key=lambda item: (abs(item - exact), item.as_tuple().digits[-1] % 2))
    raise AssertionError("nine digits always identify an f32")


def number_text(value, code):
    """One scalar the way a user types it: decimal integers, "." and an ASCII minus."""
    if code == BOOL:
        return "true" if value else "false"
    if code not in (F32, F64):
        return str(value)
    if value != value:
        return "NaN"
    sign = "-" if struct.pack("<d", value)[7] & 0x80 else ""
    value = abs(value)
    if value == INFINITY:
        return sign + "inf"
    if value == 0:
        return sign + "0"
    digits = _f32_digits(value) if code == F32 else Decimal(repr(value))
    exponent = digits.adjusted()
    # Where the client changes to an exponent: below 1e-4 and past the digits the type holds.
    if -4 <= exponent < (9 if code == F32 else 17):
        return sign + (str(int(value)) if value.is_integer() else format(digits, "f"))
    first, *rest = map(str, digits.normalize().as_tuple().digits)
    return f"{sign}{first}{'.' if rest else ''}{''.join(rest)}e{exponent:+03d}"


def number_type(types, type_id):
    """The type a range, a unit and a step are of: a number itself, or an array's element."""
    item = types[type_id]
    return item["element"] if item["kind"] == ARRAY else type_id


def innermost(types, type_id):
    """(the type inside every array level, "[]" per level)."""
    levels = ""
    while types[type_id]["kind"] == ARRAY:
        type_id, levels = types[type_id]["element"], levels + "[]"
    return type_id, levels


def _entry_text(code, name):
    return f"{name} ({code})"


def enum_text(item):
    """An enum's names and numbers: Idle (0), Run (1)."""
    return ", ".join(_entry_text(code, name) for code, name in item["entries"])


def range_text(types, type_id, bounds):
    code = types[number_type(types, type_id)]["code"]
    return " to ".join(number_text(bound, code) for bound in bounds)


def step_text(types, type_id, step):
    return number_text(step, types[number_type(types, type_id)]["code"])


def value_text(types, type_id, value, whole=True):
    """A default: 0.25, Run (1), [1, 2, 3] or {size: 512, mode: Run (1)}; not whole cuts long arrays."""
    item = types[type_id]
    if item["kind"] == SCALAR:
        return number_text(value, item["code"])
    if item["kind"] == ENUM:
        return _entry_text(value, next(name for code, name in item["entries"] if code == value))
    if item["kind"] == STRUCT:
        return "{" + ", ".join(f"{name}: {value_text(types, child, value[name], whole)}"
                               for child, name in item["members"]) + "}"
    shown = value if whole or len(value) <= SHOWN_ELEMENTS else value[:4]
    texts = [value_text(types, item["element"], element, whole) for element in shown]
    if len(shown) != len(value):
        texts.append(f"... {len(value)} values")
    return "[" + ", ".join(texts) + "]"


def decimals_text(decimals):
    """1 decimal, 2 decimals."""
    return f"{decimals} decimal" + "s" * (decimals != 1)


def ask_text(ask):
    """What is asked before a Command: its sentence in quotes, yes without one, "" when nothing is."""
    return "" if ask is None else f'"{ask["text"]}"' if ask["text"] else "yes"


def limits_text(types, type_id, limits):
    """The declared parts of one value in a line, for a comment; "" when there are none."""
    parts = []
    if "range" in limits:
        parts.append("range " + range_text(types, type_id, limits["range"]))
    if "unit" in limits:
        parts.append("unit " + limits["unit"])
    if "step" in limits:
        parts.append("step " + step_text(types, type_id, limits["step"]))
    if "decimals" in limits:
        parts.append(decimals_text(limits["decimals"]))
    if "default" in limits:
        parts.append("default " + value_text(types, type_id, limits["default"], whole=False))
    return visible(", ".join(parts))


def visible(text):
    """A device's own names may hold any character; one that would move a cursor is shown as a code."""
    return "".join(f"\\u{ord(char):04x}" if unicodedata.category(char)[0] == "C" or char in "\u2028\u2029"
                   else char for char in text)

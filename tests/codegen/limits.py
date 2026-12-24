"""Descriptors that declare units, ranges, steps and defaults, built record by record.

device() is a device a person would write: each part alone and all together, on
every kind of value that can carry one, the same struct in two Fields, two
structs of one shape with different limits, and a group that declares nothing.
hostile() has the names and the values a generator could trip over. Both are
packed here from the wire contract (WireV3, value limits) without the
generator's or the producer's code, and both can be built without the limits.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import struct
import sys

from names import ROOT, golden, golden_path

RANGE, UNIT, DEFAULT, STEP = 1, 2, 3, 4
FORMATS = {1: "?", 2: "B", 3: "b", 4: "H", 5: "h", 6: "I", 7: "i", 8: "Q", 9: "q", 10: "f", 11: "d"}
U64_MAX, S64_MIN = (1 << 64) - 1, -(1 << 63)


def pack(code, *values):
    return struct.pack("<" + FORMATS[code] * len(values), *values)


def declared(code, bounds=None, unit=None, step=None, default=None):
    """One value's items by tag; a default that is no plain number comes as its wire bytes."""
    items = {}
    if bounds is not None:
        items[RANGE] = pack(code, *bounds)
    if unit is not None:
        items[UNIT] = golden.text(unit)
    if default is not None:
        items[DEFAULT] = default if isinstance(default, bytes) else pack(code, default)
    if step is not None:
        items[STEP] = pack(code, step)
    return items


def struct_type(index, wire, members, name, limits):
    """members: (type, name, items). Each tag has a member bitmap, then the items in member order."""
    area = b""
    for tag in (RANGE, UNIT, DEFAULT, STEP):
        chosen = {number: items[tag] for number, (_, _, items) in enumerate(members) if tag in items}
        if chosen and limits:
            area += golden.attribute(tag, golden.member_items(len(members), chosen))
    return golden.struct_type(index, wire, [member[:2] for member in members], name=name, attributes=area)


def tree(types, groups, limits):
    """A GroupTree descriptor. groups: (name, depth, Fields (type, name, access, items), Commands, Services)."""
    records = [golden.type_record(0, 0, 0)]
    for code, size in enumerate((1, 1, 1, 2, 2, 4, 4, 8, 8, 4, 8), 1):
        records.append(golden.type_record(code, 1, size, bytes((code, 0, 0, 0))))
    records += types
    catalogs, families = [], ([], [], [])
    for index, (name, depth, fields, commands, services) in enumerate(groups):
        catalogs.append(golden.record(2, bytes((0, 0)) + struct.pack("<H", depth) +
                                      golden.u32(len(fields), len(commands), len(services)) + golden.text(name)))
        for local, (type_id, entry, access, items) in enumerate(fields):
            area = b"".join(golden.attribute(tag, items[tag]) for tag in sorted(items)) if limits else b""
            families[0].append(golden.record(3, golden.u32(index << 16 | local, type_id) + bytes((access, 0, 0, 0)) +
                                             golden.text(entry), area))
        for local, (request, entry) in enumerate(commands):
            families[1].append(golden.record(4, golden.u32(index << 16 | local, request) + golden.text(entry)))
        for local, (request, response, entry) in enumerate(services):
            families[2].append(golden.record(5, golden.u32(index << 16 | local, request, response) + golden.text(entry)))
    sections = [b"".join(records), b"".join(catalogs), b"".join(map(b"".join, families))]
    starts = [64, 64 + len(sections[0]), 64 + len(sections[0]) + len(sections[1])]
    counts = [count for family in families for count in (len(groups), len(family))]
    data = b"TDS3" + struct.pack("<4HIQ10I", 3, 1, 64, 1, starts[2] + len(sections[2]), 0, len(records),
                                 *counts, *starts) + b"".join(sections)
    return golden.rehash(data)


READ, WRITE = 1, 3


def device(limits=True):
    types = [
        golden.enum_type(12, 2, 1, [(0, "Idle"), (1, "Run"), (2, "Fault")], name="adc::Mode"),
        golden.type_record(13, 4, 12, golden.u32(10, 3)),
        struct_type(14, 3, [(4, "size", declared(4, (1, 4096), "samples", default=512)), (12, "mode", {})],
                    "adc::Window", limits),
        struct_type(15, 49, [
            (6, "rateHz", declared(6, (100, 10000), "Hz", 100, 1000)),
            (12, "mode", declared(2, default=1)),
            (1, "enabled", declared(1, default=True)),
            (13, "gains", declared(10, (-1.5, 10), "V/V", 0.5, pack(10, 1, 2, 3))),
            (11, "setpoint", declared(11, unit="\u00b0C")),
            (8, "counter", declared(8, (0, U64_MAX), default=(1 << 53) + 1)),
            (9, "offset", declared(9, (S64_MIN, 0), default=-9)),
            # The member's own default for the whole struct, beside those of adc::Window's members.
            (14, "window", {DEFAULT: pack(4, 256) + b"\x02"}),
            (10, "spare", {})], "adc::Config", limits),
        struct_type(16, 4, [(10, "value", declared(10, (0, 1), "V"))], "adc::Trim", limits),
        struct_type(17, 4, [(10, "value", declared(10, (-0.1, 0.1), "mV", 0.01))], "dac::Trim", limits),
        golden.type_record(18, 4, 6, golden.u32(14, 2)),
        struct_type(19, 2, [(4, "delayMs", declared(4, (1, 5000), "ms"))], "adc::Request", limits),
        struct_type(20, 10, [(10, "voltage", declared(10, (0, 300), "V")), (18, "windows", {})], "adc::Reading", limits),
        golden.type_record(21, 4, 8, golden.u32(5, 4)),
        golden.type_record(22, 4, 64, golden.u32(10, 16)),
    ]
    groups = [
        ("adc", 0, [(15, "Config", WRITE, {}), (15, "Backup", READ, {}), (16, "Trim", WRITE, {}),
                    (18, "Windows", WRITE, {})],
         [(19, "Start"), (0, "Reset")], [(19, 20, "Measure")]),
        ("channel1", 1, [
            (10, "Gain", WRITE, declared(10, (0, 10), "V/V", 0.25, 1)),
            (10, "Temperature", READ, declared(10, unit="\u00b0C")),
            (2, "Level", WRITE, declared(2, (0, 200))),
            (12, "Mode", WRITE, declared(2, default=1)),
            (1, "Enabled", WRITE, declared(1, default=False))], [], []),
        ("dac", 0, [
            (17, "Trim", WRITE, {}),
            (11, "Ratio", WRITE, declared(11, (0.1, 1e-3 + 1), "%", 1e-7, 0.3)),
            (8, "Total", READ, declared(8, ((1 << 53) + 1, U64_MAX), "counts", 10)),
            (10, "Bias", WRITE, declared(10, (-0.1, 0.1), "\"\\\u03a9*/", 0.01, 0.1)),
            (21, "Taps", WRITE, declared(5, (-512, 511), default=pack(5, 1, 2, 3, 4))),
            (22, "Samples", READ, declared(10, unit="\u00b5V", default=pack(10, *([0.5] * 16))))], [], []),
        ("status", 0, [(6, "Uptime", READ, {})], [(0, "Clear")], []),
    ]
    return tree(types, groups, limits)


def hostile(limits=True):
    """Names that meet the generator's own, and values with no plain literal."""
    nan, inf = float("nan"), float("inf")
    plain = declared(10, (0, 1), "u", 0.5, 1)
    keys = ("rateHz", "rateHz_", "range", "Range", "Range_", "unit", "step", "defaultValue", "members", "std",
            "detail", "Type_10", "string_view", "low", "__proto__", "a-b", "a b")
    types = [
        struct_type(12, 4 * len(keys), [(10, key, plain) for key in keys], "detail::Range", limits),
        golden.type_record(13, 4, 2 * 4 * len(keys), golden.u32(12, 2)),
        struct_type(14, 16 * len(keys) + 2, [
            (12, "unit", {DEFAULT: pack(10, *([0.5] * len(keys)))}),
            (13, "defaultValue", {}),
            (12, "members", {}),
            (1, "flag", {DEFAULT: b"\x00"}), (3, "range", declared(3, (-128, 127)))], "std::numeric_limits", limits),
        golden.enum_type(15, 9, 8, [(S64_MIN, "Min"), (-1, "same"), (0, "same"), ((1 << 63) - 1, "a*/b\n")],
                         name="Range"),
        golden.type_record(16, 4, 0, golden.u32(10, 0)),
        golden.type_record(17, 4, 6, golden.u32(5, 3)),
        golden.type_record(18, 4, 12, golden.u32(17, 2)),
        struct_type(19, 0, [], "Empty", False),
        struct_type(20, 12, [(18, "nested", {DEFAULT: pack(5, *range(-3, 3))}), (19, "nothing", {DEFAULT: b""}),
                             (16, "none", {DEFAULT: b""})], None, limits),
        golden.type_record(21, 4, 0, golden.u32(19, 3)),
    ]
    number = lambda name, items: (10, name, WRITE, items)  # noqa: E731
    groups = [
        ("limits", 0, [(12, "Gain", WRITE, {}), number("Gain_", plain), number("Gain__2", plain),
                       (14, "class", WRITE, {}), (20, "Unnamed", READ, {}), (16, "None", READ, {DEFAULT: b""}),
                       (21, "Nothings", READ, {DEFAULT: b""})], [(12, "request")], [(12, 14, "response")]),
        ("unit", 1, [number("range", plain), number("Range_", plain), number("types", plain)], [], []),
        ("NaN", 0, [number("Quiet", declared(10, default=nan)), number("Up", declared(10, unit="x" * 32, default=inf)),
                    (11, "Down", WRITE, declared(11, default=-inf)), number("Zero", declared(10, default=-0.0)),
                    number("Tiny", declared(10, (-1e-45, 1e-45), step=1e-45)),
                    # Its shortest decimal, 7.038531e-26, read as an f64 and then rounded is the next f32.
                    number("Twice", {DEFAULT: bytes.fromhex("fd43ae15")}),
                    number("Huge", declared(10, (-3.4028234663852886e38, 3.4028234663852886e38))),
                    (11, "Wide", WRITE, declared(11, (-1.7976931348623157e308, 1.7976931348623157e308), step=5e-324)),
                    (7, "Low", WRITE, declared(7, (-(1 << 31), (1 << 31) - 1))),
                    (9, "Lowest", WRITE, declared(9, (S64_MIN, -1), default=S64_MIN)),
                    (15, "Code", WRITE, declared(9, default=-1))], [], []),
        ("freeze", 0, [number("Infinity", plain)], [], []),
        ("api", 0, [number("undefined", plain)], [], []),
    ]
    return tree(types, groups, limits)


def goldens():
    """The reviewed table of device() and its CSV: their goldens' paths and bytes."""
    if str(ROOT) not in sys.path:
        sys.path.insert(0, str(ROOT))
    from tools.telemetry_codegen import table
    from tools.telemetry_codegen.schema import load_schema
    schema = load_schema(device())
    shown = {"inspect.txt": table.text(table.rows(schema)).encode("utf-8"),
             "inspect.csv": table.csv_text(table.rows(schema, whole=True)).encode("utf-8")}
    return {golden_path("limits", path): data for path, data in shown.items()}

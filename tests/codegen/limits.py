"""Descriptors that declare units, ranges, steps, decimals, defaults and questions, built record by record.

device() is a device a person would write: each part alone and all together, on
every kind of value that can carry one, the same struct in two Fields, two
structs of one shape with different limits, Commands that ask the person with a
sentence and without one, and a group that declares nothing of its values.
hostile() has the names and the values a generator could trip over. Both are
packed here from the wire contract (WireV3, value limits) without the
generator's or the producer's code, and both can be built without the limits.
wire_source() writes a C++ program that holds every generated constant against
the bytes the descriptor carries for it, split here a second time.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import dataclasses
import struct
import sys

from names import ROOT, golden, golden_path

RANGE, UNIT, DEFAULT, STEP, ASK, DECIMALS = 1, 2, 3, 4, 5, 6
FORMATS = {1: "?", 2: "B", 3: "b", 4: "H", 5: "h", 6: "I", 7: "i", 8: "Q", 9: "q", 10: "f", 11: "d"}
U64_MAX, S64_MIN = (1 << 64) - 1, -(1 << 63)


def pack(code, *values):
    return struct.pack("<" + FORMATS[code] * len(values), *values)


def declared(code, bounds=None, unit=None, step=None, default=None, decimals=None):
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
    if decimals is not None:
        items[DECIMALS] = bytes([decimals])
    return items


def struct_type(index, wire, members, name, limits):
    """members: (type, name, items). Each tag has a member bitmap, then the items in member order."""
    area = b""
    for tag in (RANGE, UNIT, DEFAULT, STEP, DECIMALS):
        chosen = {number: items[tag] for number, (_, _, items) in enumerate(members) if tag in items}
        if chosen and limits:
            area += golden.attribute(tag, golden.member_items(len(members), chosen))
    return golden.struct_type(index, wire, [member[:2] for member in members], name=name, attributes=area)


def type_records(types):
    """Void, the scalars, then the model's own types."""
    records = [golden.type_record(0, 0, 0)]
    for code, size in enumerate((1, 1, 1, 2, 2, 4, 4, 8, 8, 4, 8), 1):
        records.append(golden.type_record(code, 1, size, bytes((code, 0, 0, 0))))
    return records + types


def descriptor(flags, records, counts, catalogs, endpoints):
    sections = [b"".join(records), b"".join(catalogs), b"".join(endpoints)]
    starts = [64, 64 + len(sections[0]), 64 + len(sections[0]) + len(sections[1])]
    return golden.rehash(b"TDS3" + struct.pack("<4HIQ10I", 3, 1, 64, flags, starts[2] + len(sections[2]), 0,
                                               len(records), *counts, *starts) + b"".join(sections))


def tree(types, groups, limits):
    """A GroupTree descriptor. groups: (name, depth, Fields (type, name, access, items), Commands, Services).

    A Command is (request, name) and a Service (request, response, name), either with a sentence after it that is asked.
    """
    def asked(*sentence):
        return golden.attribute(ASK, sentence[0].encode("utf-8")) if sentence and limits else b""
    catalogs, families = [], ([], [], [])
    for index, (name, depth, fields, commands, services) in enumerate(groups):
        catalogs.append(golden.record(2, bytes((0, 0)) + struct.pack("<H", depth) +
                                      golden.u32(len(fields), len(commands), len(services)) + golden.text(name)))
        for local, (type_id, entry, access, items) in enumerate(fields):
            area = b"".join(golden.attribute(tag, items[tag]) for tag in sorted(items)) if limits else b""
            families[0].append(golden.record(3, golden.u32(index << 16 | local, type_id) + bytes((access, 0, 0, 0)) +
                                             golden.text(entry), area))
        for local, (request, entry, *ask) in enumerate(commands):
            families[1].append(golden.record(4, golden.u32(index << 16 | local, request) + golden.text(entry), asked(*ask)))
        for local, (request, response, entry, *ask) in enumerate(services):
            families[2].append(golden.record(5, golden.u32(index << 16 | local, request, response) + golden.text(entry),
                                             asked(*ask)))
    counts = [count for family in families for count in (len(groups), len(family))]
    return descriptor(1, type_records(types), counts, catalogs, map(b"".join, families))


READ, WRITE = 1, 3


def flat(limits=True):
    """Catalogs instead of a tree: a list of groups per family, and one name for a Field and a Command."""
    types = [struct_type(12, 4, [(10, "volts", declared(10, (0, 5), "V"))], "Request", limits)]
    families = (
        [("spare", [(10, "Idle", {})]), ("motor", [(10, "Speed", declared(10, (0, 3000), "rpm", 10, 0.1, 1)),
                                                 (12, "Config", {}), (4, "Reset", declared(4, default=7))])],
        [("motor", [(12, "Reset", {ASK: "The motor stops: 0\u00a0rpm.".encode("utf-8")})])],
        [("other", [(12, "Ask", {})]), ("motor", [(12, "Measure", {ASK: b""})])])
    catalogs, endpoints, counts = [], [], []
    for category, groups in enumerate(families, 1):
        first = 0
        for index, (group, entries) in enumerate(groups):
            catalogs.append(golden.record(2, bytes((category, 0, 0, 0)) + golden.u32(index, first, len(entries)) +
                                          golden.text(group)))
            first += len(entries)
            for local, (type_id, entry, items) in enumerate(entries):
                payload = golden.u32(index << 16 | local, type_id)
                payload += bytes((WRITE, 0, 0, 0)) if category == 1 else golden.u32(12) if category == 3 else b""
                area = b"".join(golden.attribute(tag, items[tag]) for tag in sorted(items)) if limits else b""
                endpoints.append(golden.record(category + 2, payload + golden.text(entry), area))
        counts += [len(groups), first]
    return descriptor(0, type_records(types), counts, catalogs, endpoints)


# A sentence that closes a string, a comment or a line if it is let to.
ASKED = "One \"reading\" \\ 2 s: */ 5 \u00b5V? Yes."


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
            (13, "gains", declared(10, (-1.5, 10), "V/V", 0.5, pack(10, 1, 2, 3), 1)),
            (11, "setpoint", declared(11, unit="\u00b0C", decimals=3)),
            (8, "counter", declared(8, (0, U64_MAX), default=(1 << 53) + 1)),
            (9, "offset", declared(9, (S64_MIN, 0), default=-9)),
            # The member's own default for the whole struct, beside those of adc::Window's members.
            (14, "window", {DEFAULT: pack(4, 256) + b"\x02"}),
            (10, "spare", {})], "adc::Config", limits),
        struct_type(16, 4, [(10, "value", declared(10, (0, 1), "V"))], "adc::Trim", limits),
        struct_type(17, 4, [(10, "value", declared(10, (-0.1, 0.1), "mV", 0.01))], "dac::Trim", limits),
        golden.type_record(18, 4, 6, golden.u32(14, 2)),
        struct_type(19, 2, [(4, "delayMs", declared(4, (1, 5000), "ms"))], "adc::Request", limits),
        struct_type(20, 10, [(10, "voltage", declared(10, (0, 300), "V", decimals=1)), (18, "windows", {})], "adc::Reading", limits),
        golden.type_record(21, 4, 8, golden.u32(5, 4)),
        golden.type_record(22, 4, 64, golden.u32(10, 16)),
    ]
    groups = [
        ("adc", 0, [(15, "Config", WRITE, {}), (15, "Backup", READ, {}), (16, "Trim", WRITE, {}),
                    (18, "Windows", WRITE, {})],
         [(19, "Start", ASKED), (0, "Reset")], [(19, 20, "Measure", "Ten seconds without readings.")]),
        ("channel1", 1, [
            (10, "Gain", WRITE, declared(10, (0, 10), "V/V", 0.25, 1, 2)),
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
        ("status", 0, [(6, "Uptime", READ, {})], [(0, "Clear", "")], []),
    ]
    return tree(types, groups, limits)


def hostile(limits=True):
    """Names that meet the generator's own, and values with no plain literal."""
    nan, inf = float("nan"), float("inf")
    plain = declared(10, (0, 1), "u", 0.5, 1, 0)
    keys = ("rateHz", "rateHz_", "range", "Range", "Range_", "unit", "step", "defaultValue", "members", "std",
            "decimals", "ask", "detail", "Type_10", "string_view", "low", "__proto__", "a-b", "a b")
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
                       (21, "Nothings", READ, {DEFAULT: b""})], [(12, "request", "\u2028*/"), (0, "ask", "ask")],
         [(12, 14, "response", "")]),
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


def members():
    """Structs of each of which only some members have a default, one that is its own, one of a struct, an
    array and a 64-bit end, in a struct of more than eight members; a struct that declares none; a read Field."""
    nan, inf = float("nan"), float("inf")
    wide = [(9, "lowest", declared(9, (S64_MIN, S64_MIN + 1), default=S64_MIN)), (8, "top", declared(8, default=U64_MAX)),
            (3, "small", declared(3, (-128, 127), "%", 1)), (10, "unset", declared(10, default=nan)),
            (11, "far", declared(11, default=-inf, decimals=0)), (10, "zero", declared(10, (-0.0, 1), default=-0.0)),
            (1, "on", {}), (12, "gains", declared(10, (0, 1e-45), step=1e-45, decimals=9)), (5, "last", declared(5, default=-1)),
            (14, "inner", {DEFAULT: pack(10, 0.1) + b"\x01"}), (14, "plain", {})]
    # Numbered as the SDK numbers them: a type after those it is made of, in the order they are met.
    types = [golden.type_record(12, 4, 8, golden.u32(10, 2)),
             golden.enum_type(13, 2, 1, [(0, "Off"), (1, "On")], name="Mode"),
             struct_type(14, 5, [(10, "gain", declared(10, (0, 1), "V")), (13, "mode", declared(2, default=1))], "Inner", True),
             struct_type(15, 8 + 8 + 1 + 4 + 8 + 4 + 1 + 8 + 2 + 5 + 5, wide, "Wide", True),
             golden.type_record(16, 4, 2 * 54, golden.u32(15, 2)),
             struct_type(17, 4, [(10, "value", {})], None, True)]
    return tree(types, [("all", 0, [(15, "Wide", WRITE, {}), (16, "Two", READ, {}), (17, "Plain", WRITE, {}),
                                    (12, "Gains", READ, declared(10, (-1, 1), "V", 0.5, pack(10, 0.5, -0.5), 4))],
                         [(14, "Set", ASKED), (0, "Off", ""), (0, "On")], [(17, 15, "Ask", "Sure?")])], True)


def twins(model):
    """The schema with its limits, and the one without them under the same identity: limits are part
    of the descriptor's bytes, so its size, its hashes and its header are otherwise its own."""
    from tools.telemetry_codegen.schema import load_schema
    declared, plain = load_schema(model()), load_schema(model(False))
    identity = {name: value for name, value in declared.raw.items()
                if name not in ("types", "groups", "catalogs", "endpoints", "attributes")}
    return declared, dataclasses.replace(plain, raw={**plain.raw, **identity},
                                         descriptor_sha256=declared.descriptor_sha256)


# The generated files that show the limits, and the table with its CSV.
GOLDEN_FILES = ("cpp/device_api/Types.hpp", "cpp/device_api/Endpoints.hpp", "cpp/device_api/TelemetryBindings.hpp",
                "js/device.d.ts", "js/device.limits.js", "js/device.limits.d.ts", "ts/device.limits.ts", "manifest.json")


def goldens():
    """The reviewed output for device(): its goldens' paths and bytes."""
    if str(ROOT) not in sys.path:
        sys.path.insert(0, str(ROOT))
    from tools.telemetry_codegen import table
    from tools.telemetry_codegen.cli import render
    from tools.telemetry_codegen.schema import load_schema
    schema = load_schema(device())
    files = render(schema, ("cpp", "js", "ts"), structural_metadata=True)
    shown = {path: files[path] for path in GOLDEN_FILES}
    shown["inspect.txt"] = table.text(table.rows(schema)).encode("utf-8")
    shown["inspect.csv"] = table.csv_text(table.rows(schema, whole=True)).encode("utf-8")
    return {golden_path("limits", path): data for path, data in shown.items()}


def items(schema):
    """Every declared item: (struct type ID and member index, or endpoint), value type, tag, bytes.

    What a Command asks is one too; it has no value type.
    """
    def size(value_type, tag, data):
        item = schema.types[value_type]
        number = schema.types[item["element"]]["wire"] if item["kind"] == 4 else item["wire"]
        return {RANGE: 2 * number, STEP: number, DEFAULT: item["wire"], DECIMALS: 1,
                UNIT: 4 + struct.unpack_from("<I", data + bytes(4))[0]}[tag]

    for type_id, item in enumerate(schema.types):
        for tag, value in item.get("attributes", ()):
            count = len(item["members"])
            at = (count + 7) // 8
            for index in range(count):
                if value[index // 8] >> (index % 8) & 1:
                    child = item["members"][index][0]
                    length = size(child, tag, value[at:])
                    yield (type_id, index), child, tag, value[at:at + length]
                    at += length
    families = {(("field", "command", "service")[endpoint.category - 1], endpoint.id): endpoint
                for endpoint in schema.endpoints}
    for attribute in schema.attributes:
        if attribute["record"] != "type":
            endpoint = families[attribute["record"], attribute["id"]]
            yield (endpoint, endpoint.value_type if endpoint.category == 1 else None, attribute["tag"],
                   attribute["value"])


def wire_source(schema):
    """Every generated constant encoded with the generated codec, against the descriptor's own bytes."""
    detail, rows = f"::{schema.namespace}::detail::", []
    symbols = {(endpoint.category, endpoint.id): symbol
               for endpoint, symbol in zip(schema.endpoints, schema.api_symbols)}
    for owner, value_type, tag, data in items(schema):
        if isinstance(owner, tuple):
            where = f"{detail}Type_{owner[0]}::{schema.member_names[owner[0]][owner[1]]}_"
        else:
            where = f"::{schema.namespace}::{owner.group}::{symbols[owner.category, owner.id]}_"
        name = {RANGE: "range", UNIT: "unit", STEP: "step", DEFAULT: "defaultValue", DECIMALS: "decimals",
                ASK: "ask"}[tag]
        if tag == RANGE:
            half = len(data) // 2
            rows += [(f"{where}::range.low", data[:half]), (f"{where}::range.high", data[half:])]
        elif tag == DECIMALS:
            rows.append((f"static_cast<std::uint8_t>({where}::{name})", data))
        else:
            rows.append((f"{where}::{name}", data[4:] if tag == UNIT else data))
    checks = "".join(f'\tcheck({name}, "{data.hex()}", "{name}");\n' for name, data in rows)
    return WIRE_SOURCE.replace("@NS@", schema.namespace).replace("@CHECKS@", checks)


def bindings_source(schema):
    """The limits a native Model gets from TelemetryBindings.hpp, against the descriptor's own bytes for each struct."""
    from tools.telemetry_codegen.generators.cpp import _reachable
    rows = "".join(f'\tcheck<::{schema.namespace}::detail::Type_{index}>("{area.hex()}", {index});\n'
                   for index in _reachable(schema) if schema.types[index]["kind"] == 3
                   for area in [b"".join(golden.attribute(tag, value) for tag, value in
                                         schema.types[index].get("attributes", ()))])
    return BINDINGS_SOURCE.replace("@NS@", schema.namespace).replace("@CHECKS@", rows)


BINDINGS_SOURCE = """// Generated by tests/codegen/limits.py. SPDX-License-Identifier: MIT
#include <@NS@/RpcBindings.hpp>
#include <telemetry/type/Registry.hpp>

#include <cstdio>
#include <string>
#include <string_view>

static int checks = 0, failures = 0;

template<class T> static void check(std::string_view expected, int type)
{
	std::string text;
	char part[3];
	if constexpr (::telemetry::limits_detail::writesLimits<T>())
		for (const auto byte : ::telemetry::limits_detail::StructAttributes<T>::bytes) {
			std::snprintf(part, sizeof part, "%02x", std::to_integer<unsigned>(byte));
			text += part;
		}
	++checks;
	if (text != expected) {
		++failures;
		std::printf("FAIL Type_%d: %s\\n", type, text.c_str());
	}
}

int main()
{
@CHECKS@	std::printf("limits in the bindings checks=%d failures=%d\\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
"""


WIRE_SOURCE = """// Generated by tests/codegen/limits.py. SPDX-License-Identifier: MIT
#include <@NS@/Codec.hpp>

#include <array>
#include <cstdio>
#include <string>
#include <string_view>

static int checks = 0, failures = 0;

static void compare(std::span<const std::byte> bytes, std::string_view expected, const char* name)
{
	std::string text;
	char part[3];
	for (const auto byte : bytes) {
		std::snprintf(part, sizeof part, "%02x", std::to_integer<unsigned>(byte));
		text += part;
	}
	++checks;
	if (text != expected) {
		++failures;
		std::printf("FAIL %s: %s\\n", name, text.c_str());
	}
}

template<class T> static void check(const T& value, std::string_view expected, const char* name)
{
	if constexpr (std::is_same_v<T, std::string_view>) {
		compare(std::as_bytes(std::span{value}), expected, name);
	} else {
		std::array<std::byte, @NS@::codec::wireSize<T>> bytes{};
		if (@NS@::codec::encode(value, bytes) != @NS@::codec::Status::Ok)
			expected = "encoded";
		compare(bytes, expected, name);
	}
}

int main()
{
@CHECKS@	std::printf("declared constants checks=%d failures=%d\\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
"""


def numbers():
    """"<f32 bits> <text>" lines: every power of two and its neighbours, the ends, and a spread between."""
    from tools.telemetry_codegen.values import F32, number_text
    bits = {0x15ae43fd, 1, 2, 0x007fffff, 0x7f7fffff, 0x4b800000, 0x4b800001, 0x3dcccccd}
    for exponent in range(1, 255):
        bits.update((exponent << 23) + near for near in (-1, 0, 1))
    bits.update(range(0x00000003, 0x7f800000, 0x00091e6b))
    return "".join(f"{item:08x} {number_text(struct.unpack('<f', struct.pack('<I', item))[0], F32)}\n"
                   for item in sorted(bits))

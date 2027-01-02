"""The units, ranges, steps, decimals and defaults a device declares, as constants of the generated code.

Only what is declared becomes a constant: no empty unit, no limits of the type.
Nothing generated checks a value against one; the device's setter decides.
A device that declares none gets the files it got before.

C++ puts them beside the value, in a struct of its name and an underscore:
Gain_::unit beside the Field Gain, Config::rateHz_::range beside the member
rateHz; and Reset_::ask beside a Command that asks the person first. JS and TS put them in a module of their own, device.limits, under the
names device.js uses, so a program that does not import it carries none.

naming.identifier() strips underscores from both ends of a device's own names.
A name that begins or ends with one is therefore the generator's, and nothing
here can meet a name of the device.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
import json

from ..values import (ARRAY, ENUM, F32, F64, INFINITY, SCALAR, STRUCT, ask_text, innermost, limits_text, number_text,
                      number_type, visible)


def _finite(value):
    return value == value and abs(value) != INFINITY


def cpp_constants(schema, type_id, limits, name, scope, pad=""):
    """`struct <name>_` with what is declared for one value; scope is how detail is reached from there."""
    # The absolute spelling: a device may name a type scope or a member "detail".
    ranges = f"::{schema.namespace}::detail::Range_"
    number = f"{scope}Type_{number_type(schema.types, type_id)}"
    rows = []
    if "range" in limits:
        low, high = (_cpp(schema, number_type(schema.types, type_id), bound, scope) for bound in limits["range"])
        rows.append(f"{ranges}<{number}> range{{{low}, {high}}};")
    if "unit" in limits:
        rows.append(f"std::string_view unit{{{_cpp_text(limits['unit'])}}};")
    if "step" in limits:
        rows.append(f"{number} step = {_cpp(schema, number_type(schema.types, type_id), limits['step'], scope)};")
    if "decimals" in limits:
        rows.append(f"int decimals = {limits['decimals']};")
    if "default" in limits:
        value, name_of = _cpp(schema, type_id, limits["default"], scope), f"{scope}Type_{type_id}"
        aggregate = value.startswith(name_of + "{")
        rows.append(f"{name_of} defaultValue" + (value[len(name_of):] if aggregate else " = " + value) + ";")
    return _cpp_struct(rows, name, pad)


def cpp_ask(ask, name):
    """`struct <name>_` of a Command or a Service that asks the person first: the sentence, maybe empty."""
    return _cpp_struct([] if ask is None else [f"std::string_view ask{{{_cpp_text(ask['text'])}}};"], name, "")


def _cpp_struct(rows, name, pad):
    if not rows:
        return ""
    return (f"{pad}struct {name}_ {{\n" + "".join(f"{pad}    static constexpr {row}\n" for row in rows) +
            f"{pad}}};\n")


def _cpp_text(value):
    """ASCII stays readable; other bytes are octal, whose three digits end by themselves, unlike \\x."""
    return '"' + "".join(chr(byte) if 0x20 <= byte < 0x7f and chr(byte) not in '"\\?' else f"\\{byte:03o}"
                         for byte in value.encode("utf-8")) + '"'


def _cpp(schema, type_id, value, scope):
    """A constant expression of exactly this value."""
    item, name = schema.types[type_id], f"{scope}Type_{type_id}"
    if item["kind"] == ENUM:
        codes = [code for code, _ in item["entries"]]
        return f"{name}::{schema.enum_names[type_id][codes.index(value)]}"
    if item["kind"] == STRUCT:
        return name + "{" + ", ".join(_cpp(schema, child, value[member], scope)
                                      for child, member in item["members"]) + "}"
    if item["kind"] == ARRAY:
        elements = ", ".join(_cpp(schema, item["element"], element, scope) for element in value)
        return name + ("{{" + elements + "}}" if value else "{}")
    if item["code"] not in (F32, F64):
        text = number_text(value, item["code"])
        if -(1 << 31) < value < 1 << 31:
            return text
        return "(-9223372036854775807LL - 1)" if value == -(1 << 63) else text + ("ULL" if value > 0 else "LL")
    if not _finite(value):
        special = "quiet_NaN" if value != value else "infinity"
        return ("-" if value == -INFINITY else "") + f"std::numeric_limits<{name}>::{special}()"
    text = number_text(value, item["code"])
    return text + ("" if "." in text or "e" in text else ".0") + ("f" if item["code"] == F32 else "")


def cpp_includes(body):
    """The standard headers the constants of a file need."""
    return "".join(f"#include <{header}>\n" for header, name in
                   (("limits", "std::numeric_limits<"), ("string_view", "std::string_view ")) if name in body)


def cpp_range(schema, types):
    """The Range_ template, when a member of these types or a Field declares a range."""
    if not any("range" in limits for limits in
               [limits for index in types for limits in schema.member_limits(index).values()] +
               [schema.field_limits(endpoint) for endpoint in schema.endpoints]):
        return ""
    return "// A declared range: both bounds are values the device offers.\ntemplate<class T> struct Range_ { T low, high; };\n"


def _quote(value):
    return json.dumps(value, ensure_ascii=True)


def _key(name):
    """An object literal's key; __proto__ written plainly would set the prototype instead."""
    return f"[{_quote(name)}]" if name == "__proto__" else _quote(name)


def _js(schema, type_id, value):
    """A JS literal of the value the codec decodes for it."""
    item = schema.types[type_id]
    if item["kind"] == ENUM:
        return _js(schema, item["underlying"], value)
    if item["kind"] == STRUCT:
        return "{" + ", ".join(f"{_key(name)}: {_js(schema, child, value[name])}"
                               for child, name in item["members"]) + "}"
    if item["kind"] == ARRAY:
        return "[" + ", ".join(_js(schema, item["element"], element) for element in value) + "]"
    text = number_text(value, item["code"])
    if item["code"] in (F32, F64) and not _finite(value):
        # A device may have a group called NaN or Infinity, which would hide the plain name.
        return "/* @__PURE__ */ Number('NaN')" if value != value else f"{'-' if value < 0 else ''}1e999 /* {text} */"
    if item["code"] == F32 and float(text) != value:
        # A decoded f32 0.1 is 0.10000000149011612; the plain 0.1 would not compare equal to it. Not
        # Math.fround(0.1): a bundler keeps a call, and rounding twice puts 7.038531e-26 one step off.
        return f"{number_text(value, F64)} /* {text} */"
    return text + ("n" if item["code"] in (8, 9) else "")


def web_comment(schema, type_id, limits, where=""):
    """The declared limits as the comment an editor shows with the member or the Field in device.ts."""
    return _declared(limits_text(schema.types, type_id, limits), where)


def web_ask_comment(ask, where):
    """The same for a Command or a Service that asks the person first."""
    if ask is None:
        return ""
    return _declared("asks before it runs" + (": " + visible(ask_text(ask)) if ask["text"] else ""), where)


def _declared(text, where):
    if not text:
        return ""
    return "/** Declared: " + text.replace("*/", "*\\/") + f". Constants: device.limits.js{where}. */"


class _Web:
    """The device.limits module: a node for each value that declares something, or holds one that does."""

    def __init__(self, schema):
        self.schema, self.types = schema, schema.types
        self.holds, self.used = {}, set()
        self.children, self.endpoints = {}, {}
        for group in schema.api_groups:
            self.children.setdefault(group.parent, []).append(group)
        for endpoint, group, symbol in zip(schema.endpoints, schema.api_group_of, schema.api_symbols):
            self.endpoints.setdefault(group, []).append((endpoint, symbol))

    def declares(self, type_id):
        """True for a struct with a declaration on a member, at any depth, and for an array of one."""
        if type_id not in self.holds:
            item, limits = self.types[type_id], self.schema.member_limits(type_id)
            children = ([item["element"]] if item["kind"] == ARRAY else
                        [child for child, _ in item["members"]] if item["kind"] == STRUCT else [])
            self.holds[type_id] = bool(limits) or any(map(self.declares, children))
        return self.holds[type_id]

    def struct(self, type_id):
        """The members of a struct, written once for the type and referred to: (value, type)."""
        self.used.add(type_id)
        return f"_type_{type_id}", f"_Type_{type_id}"

    def value(self, type_id, limits):
        """One value's own limits, and under `members` those of the struct it is or holds."""
        number, fields = number_type(self.types, type_id), []
        if "range" in limits:
            low, high = (_js(self.schema, number, bound) for bound in limits["range"])
            fields.append(("range", f"{{low: {low}, high: {high}}}",
                           f"Readonly<{{low: _api.Type_{number}; high: _api.Type_{number}}}>"))
        if "unit" in limits:
            fields.append(("unit", _quote(limits["unit"]), "string"))
        if "step" in limits:
            fields.append(("step", _js(self.schema, number, limits["step"]), f"_api.Type_{number}"))
        if "decimals" in limits:
            fields.append(("decimals", str(limits["decimals"]), "number"))
        if "default" in limits:
            fields.append(("defaultValue", _js(self.schema, type_id, limits["default"]), f"_api.Type_{type_id}"))
        inner, _ = innermost(self.types, type_id)
        if self.declares(inner):
            fields.append(("members", *self.struct(inner)))
        return ("{" + ", ".join(f"{key}: {value}" for key, value, _ in fields) + "}",
                "Readonly<{" + "; ".join(f"{key}: {kind}" for key, _, kind in fields) + "}>")

    def endpoint(self, endpoint):
        """A struct Field is its members; a Command and a Service have them under request and response, beside ask."""
        if endpoint.category == 1:
            limits, inner = self.schema.field_limits(endpoint), innermost(self.types, endpoint.value_type)[0]
            if self.types[endpoint.value_type]["kind"] == STRUCT:
                return self.struct(inner) if self.declares(inner) else None
            return self.value(endpoint.value_type, limits) if limits or self.declares(inner) else None
        ask = self.schema.ask(endpoint)
        sides = [] if ask is None else [("ask", f"{{text: {_quote(ask['text'])}}}", "Readonly<{text: string}>")]
        sides += [(key, *self.struct(type_id)) for key, type_id in
                  (("request", endpoint.request_type), ("response", endpoint.response_type)) if self.declares(type_id)]
        return ("{" + ", ".join(f"{key}: {value}" for key, value, _ in sides) + "}",
                "Readonly<{" + "; ".join(f"{key}: {kind}" for key, _, kind in sides) + "}>") if sides else None

    def group(self, group, pad):
        """The group's subgroups and endpoints under the symbols device.js gives them."""
        entries = [(child.symbol, self.group(child, pad + "  ")) for child in self.children.get(group.index, ())]
        entries += [(symbol, self.endpoint(endpoint)) for endpoint, symbol in self.endpoints.get(group.index, ())]
        entries = [(symbol, *node) for symbol, node in entries if node]
        if not entries:
            return None
        return ("{\n" + "".join(f"{pad}  {symbol}: {value},\n" for symbol, value, _ in entries) + pad + "}",
                "Readonly<{\n" + "".join(f"{pad}  {symbol}: {kind};\n" for symbol, _, kind in entries) + pad + "}>")

    def structs(self):
        """The structs in use, a nested one before the struct that holds it: (type ID, value, type)."""
        rows, done = {}, False
        while not done:  # rendering a struct may bring another one into use
            pending = self.used - set(rows)
            done = not pending
            for type_id in pending:
                limits, members = self.schema.member_limits(type_id), []
                for index, (child, name) in enumerate(self.types[type_id]["members"]):
                    if index in limits or self.declares(child):
                        members.append((name, *self.value(child, limits.get(index, {}))))
                rows[type_id] = ("{\n" + "".join(f"  {_key(name)}: {value},\n" for name, value, _ in members) + "}",
                                 "Readonly<{\n" + "".join(f"  {_quote(name)}: {kind};\n" for name, _, kind in members) +
                                 "}>")
        return [(type_id, *rows[type_id]) for type_id in sorted(rows)]


ABOUT = """// What the device declares for its values: ranges, units, steps, decimals, defaults. SPDX-License-Identifier: MIT.
// And what a person is asked before a Command is called: your program asks, nothing here does.
// Under the names device.js uses, and only where declared. Advice: nothing generated checks a value against it.
"""


def web_module(schema, target):
    """js/device.limits.js with its .d.ts, or ts/device.limits.ts; no file when nothing is declared."""
    web = _Web(schema)
    roots = [(group.symbol, web.group(group, "")) for group in web.children.get(None, ())]
    roots = [(symbol, *node) for symbol, node in roots if node]
    if not roots:
        return {}
    structs = web.structs()
    types = "".join(f"type _Type_{type_id} = {kind};\n" for type_id, _, kind in structs)
    declarations = "".join(f"export declare const {symbol}: {kind};\n" for symbol, _, kind in roots)
    imports = "import type * as _api from './device.js';\n" if "_api." in types + declarations else ""

    def runtime(typed):
        a = (lambda annotation: annotation) if typed else (lambda annotation: "")
        return (f"function _freeze{a('<T>')}(value{a(': T')}){a(': T')} {{\n"
                "  if (value !== null && typeof value === 'object') {\n"
                "    for (const child of Object.values(value)) _freeze(child);\n"
                "    Object.freeze(value);\n  }\n  return value;\n}\n" +
                "".join(f"const _type_{type_id}{a(f': _Type_{type_id}')} = {value};\n" for type_id, value, _ in structs) +
                # A bundler drops a group nobody uses only when told that the call has no other effect.
                "".join(f"export const {symbol}{a(': ' + kind)} = /* @__PURE__ */ _freeze({value});\n"
                        for symbol, value, kind in roots))
    if target == "ts":
        return {"ts/device.limits.ts": ABOUT + imports + types + runtime(True)}
    return {"js/device.limits.js": ABOUT + runtime(False), "js/device.limits.d.ts": ABOUT + imports + types + declarations}

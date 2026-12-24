"""The first lines of a program for this very device: include the code, read one value.

It only reads. Somebody's motor may be connected, so an example never writes a
Field and never calls a Command or a Service. The connection is not in it: the
generator makes none, and the text says so. tests/codegen/run.py compiles and
runs what this gives for the test devices.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

from .generators.handles import handle_tree
from .naming import KEYWORDS, identifier

# printf's conversion for a scalar type, and the cast that makes it the same on every compiler.
WHOLE = {2: ("%u", "unsigned"), 3: ("%d", "int"), 4: ("%u", "unsigned"), 5: ("%d", "int"),
         6: ("%lu", "unsigned long"), 7: ("%ld", "long"),
         8: ("%llu", "unsigned long long"), 9: ("%lld", "long long")}
REAL = (10, 11)
# KEYWORDS leaves out three reserved words: in the generated code a name is a property, which may be one.
JS_TAKEN = KEYWORDS | {"extends", "finally", "typeof",
                       "device", "client", "bindDevice", "console", "undefined", "arguments", "eval"}


def first_value(schema):
    """The Field to read: one number, floating point before whole; else any; None without one."""
    leaves = [leaf for leaf in handle_tree(schema)[1] if leaf.registered and leaf.endpoint.category == 1]
    for kinds in (REAL, tuple(WHOLE)):
        for leaf in leaves:
            if leaf.endpoint.value_type in kinds:
                return leaf
    return leaves[0] if leaves else None


def _inside(text, quote):
    """The text as it stands inside a literal of C++ (") or JavaScript ('): only what must be is escaped."""
    result = []
    for char in text:
        if char in ("\\", quote):
            result.append("\\" + char)
        elif char.isprintable():
            result.append(char)
        elif quote == '"':
            result += (f"\\{byte:03o}" for byte in char.encode("utf-8"))
        else:
            result.append("".join(f"\\u{ord(unit):04x}" for unit in _units(char)))
    return "".join(result)


def _cpp_text(text):
    return '"' + _inside(text, '"') + '"'


def _js_text(text):
    return "'" + _inside(text, "'") + "'"


def _units(char):
    """UTF-16 as JavaScript counts it: a character beyond the first plane is two."""
    data = char.encode("utf-16-le")
    return [chr(int.from_bytes(data[index:index + 2], "little")) for index in range(0, len(data), 2)]


def _cpp(schema, leaf):
    include = "#include <" + schema.namespace.replace("::", "/") + "/ClientBindings.hpp>\n"
    about = f"// `device` is {schema.namespace}::client::Device on your open connection.\n"
    if leaf is None:
        return include + "\n" + about
    number = leaf.endpoint.value_type
    if number in WHOLE or number in REAL:
        conversion, cast = WHOLE.get(number, ("%g", ""))
        value = f"static_cast<{cast}>(result.value())" if cast else "result.value()"
        unit = schema.field_limits(leaf.endpoint).get("unit", "")
        before, after = (_inside(part.replace("%", "%%"), '"') for part in (leaf.path + " = ", unit and " " + unit))
        show = f'std::printf("{before}{conversion}{after}\\n", {value});'
    else:
        show = f"std::puts({_cpp_text(leaf.path + ' was read: result.value() holds it')});"
    return (include + "#include <cstdio>\n\n" + about +
            f"const auto sent = device.read<{_cpp_text(leaf.path)}>(\n"
            "    [](const auto& result) noexcept {\n"
            "        if (result.hasValue())\n"
            f"            {show}\n"
            "    });\n"
            "if (!sent)\n"
            '    std::puts("The request was not sent");\n')


def _web(schema, leaf, target):
    result = (f"import {{bindDevice}} from './{target}/handles.js';\n\n"
              "// `client` is a DeviceClient on your open connection.\n"
              "const device = bindDevice(client);\n")
    if leaf is None:
        return result
    name = identifier(leaf.endpoint.name)
    name = name.lower() if name.isupper() else name[0].lower() + name[1:]
    if name in JS_TAKEN:
        name = "value"
    unit = schema.field_limits(leaf.endpoint).get("unit", "")
    tail = ", " + _js_text(unit) if unit else ""
    return result + (f"const {name} = await device.read({_js_text(leaf.path)});\n"
                     f"if ({name}.value !== undefined)\n"
                     f"    console.log({_js_text(leaf.path + ' =')}, {name}.value{tail});\n")


def example(schema, target):
    """For one language: the lines, the Field they read and the folder a program has to know."""
    leaf = first_value(schema)
    code = _cpp(schema, leaf) if target == "cpp" else _web(schema, leaf, target)
    return {"code": code, "reads": leaf.path if leaf else None, "folder": target}

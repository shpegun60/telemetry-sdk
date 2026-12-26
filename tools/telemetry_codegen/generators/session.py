"""The device with its types over a connection of a Qt program: <namespace>::Device.

Two files, only with --qt-session. Device.hpp has a member for each value, Command and
Service, `device.room.Limit`, which reads, writes and calls through the program's
qt::ConnectionSession and answers in the same shape as by name. Description.cpp holds the
description the types were made from; compiled into the program, it is what every connection
is compared with. The runtime behind both is lib/integration/qt/detail/TypedDevice.hpp.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""
from ..naming import allocate
from . import cpp
from .handles import Leaf, handle_tree

# Qt gives these words a meaning of its own everywhere, unless a program switches that off
# (QT_NO_KEYWORDS): `device.signals` would read `device.public`. No other symbol ends with an
# underscore, so signals_ is nobody else's.
QT_WORDS = ("signals", "slots", "emit", "foreach", "forever")


def member(symbol):
    """The name a value or a group has in the typed device."""
    return symbol + "_" if symbol in QT_WORDS else symbol


def accesses(schema):
    """The chain of members of every endpoint, in the descriptor's order: room.Limit."""
    return tuple(".".join(map(member, leaf.access.split("."))) for leaf in handle_tree(schema)[1])


def _text(value):
    plain = value.isascii() and value.isprintable() and not set('"\\?') & set(value)
    return f'"{value}"' if plain else cpp._string(value)


def _type(schema, endpoint):
    def of(type_id):
        return f"detail::Type_{type_id}" if type_id else "void"
    if endpoint.category == 1:
        kind = "Field" if endpoint.capabilities == 3 else "ReadOnlyField"
        return f"qt_::detail::{kind}<Types, {of(endpoint.value_type)}>"
    return f"qt_::detail::Callable<Types, {of(endpoint.request_type)}, {of(endpoint.response_type)}>"


def _kind(endpoint):
    if endpoint.category == 1:
        return "ReadAndWritten" if endpoint.capabilities == 3 else "OnlyRead"
    return "Command" if endpoint.category == 2 else "Service"


def _structures(members, outer):
    """The names of the structs of the groups among these members. outer is the class they stand in.

    A struct has neither the name of that class, nor of a member beside it, nor of one inside it.
    """
    groups = [(symbol, child) for symbol, child in members if not isinstance(child, Leaf)]
    taken = {outer, *(symbol for symbol, _ in members), *(symbol for _, child in groups for symbol, _ in child.members)}
    return iter(allocate(["In_" + symbol for symbol, _ in groups], taken))


def _group(symbol, name, node, places, pad):
    """A group: a struct of its values and of the groups in it, and the member that holds it."""
    rows, starts = [], []
    structures = _structures(node.members, name)
    for inner, child in node.members:
        if isinstance(child, Leaf):
            rows.append(f"{pad}    device_::At<{places[id(child)]}>::Type {member(inner)};\n")
            starts.append(f"{member(inner)}{{session, device_::places[{places[id(child)]}]}}")
        else:
            rows.append(_group(inner, next(structures), child, places, pad + "    "))
            starts.append(f"{member(inner)}{{session}}")
    start = f"{pad}    explicit {name}(qt_::ConnectionSession& session)"
    start += (f"\n{pad}        : " + f",\n{pad}          ".join(starts) + " {}\n") if starts else " { (void)session; }\n"
    return f"{pad}struct {name} {{\n{start}{''.join(rows)}{pad}}};\n{pad}{name} {member(symbol)};\n"


SUPPORT = r"""
namespace qt_ = ::telemetry::integration::qt;
// What the class below stands on; a program uses the class.
namespace device_ {
struct Types {
    static constexpr std::uint64_t fingerprint = schema::fingerprint;
    template<class T> static constexpr std::size_t wireSize = codec::wireSize<T>;
    template<class T> static bool encode(const T& value, std::span<std::byte> bytes) noexcept {
        return static_cast<std::uint8_t>(codec::encode(value, bytes)) == 0;
    }
    template<class T> static bool decode(std::span<const std::byte> bytes, T& value) noexcept {
        return static_cast<std::uint8_t>(codec::decode(bytes, value)) == 0;
    }
};
using Kind = qt_::detail::TypedPlace::Kind;
inline constexpr qt_::detail::TypedPlace places[] = {
@PLACES@};
template<std::size_t> struct At;
@MEMBERS@// Whether this device has something at the path P, and what can be done with it.
template<qt_::detail::TypedPath P> inline constexpr std::size_t place = qt_::detail::placeOf(places, P);
template<qt_::detail::TypedPath P> concept IsInThisDevice = place<P> < std::size(places);
template<qt_::detail::TypedPath P> concept CanBeRead = IsInThisDevice<P> &&
    (places[place<P>].kind == Kind::OnlyRead || places[place<P>].kind == Kind::ReadAndWritten);
template<qt_::detail::TypedPath P> concept CanBeWritten = IsInThisDevice<P> &&
    places[place<P>].kind == Kind::ReadAndWritten;
template<qt_::detail::TypedPath P> concept CanBeCalled = IsInThisDevice<P> &&
    (places[place<P>].kind == Kind::Command || places[place<P>].kind == Kind::Service);
template<qt_::detail::TypedPath P> using Member = typename At<place<P>>::Type;
} // namespace device_

"""

METHODS = r"""
    // The same by the path a panel shows, which the compiler looks up:
    //   device.read<"room/Limit">(this, done);
    template<qt_::detail::TypedPath P, class F> requires(device_::CanBeRead<P>)
    void read(const ::QObject* asker, F&& done, std::uint32_t timeoutMs = 30000) const {
        device_::At<device_::place<P>>::of(*this).read(asker, std::forward<F>(done), timeoutMs);
    }
    template<qt_::detail::TypedPath P, class F = qt_::detail::Unheard> requires(device_::CanBeWritten<P>)
    void write(const ::QObject* asker, qt_::detail::GivenFor<typename device_::Member<P>::Value> value,
               F&& done = {}, std::uint32_t timeoutMs = 30000) const {
        device_::At<device_::place<P>>::of(*this).write(asker, value, std::forward<F>(done), timeoutMs);
    }
    template<qt_::detail::TypedPath P, class F = qt_::detail::Unheard>
        requires(device_::CanBeCalled<P> && std::is_void_v<typename device_::Member<P>::Request>)
    void call(const ::QObject* asker, F&& done = {}, std::uint32_t timeoutMs = 30000) const {
        device_::At<device_::place<P>>::of(*this).call(asker, std::forward<F>(done), timeoutMs);
    }
    template<qt_::detail::TypedPath P, class F = qt_::detail::Unheard>
        requires(device_::CanBeCalled<P> && !std::is_void_v<typename device_::Member<P>::Request>)
    void call(const ::QObject* asker, const typename device_::Member<P>::Request& request, F&& done = {},
              std::uint32_t timeoutMs = 30000) const {
        device_::At<device_::place<P>>::of(*this).call(asker, request, std::forward<F>(done), timeoutMs);
    }
"""

DESCRIPTION = """// Generated from a validated Telemetry Descriptor v3. Do not edit.
// Descriptor SHA-256: @SHA@
// SPDX-License-Identifier: MIT
// The description the types of @NS@ were made from, as a part of the program: every connection
// of a ConnectionSession is compared with it.
#include <integration/qt/DeviceTypes.hpp>

// Where the project keeps the description; the build says it, in a Debug build only.
#if __has_include("ProjectFile.hpp")
#include "ProjectFile.hpp"
#endif
#ifndef TELEMETRY_TYPES_SOURCE
#define TELEMETRY_TYPES_SOURCE ""
#endif

namespace {
constexpr unsigned char description[] = {
@BYTES@};
const ::telemetry::integration::qt::detail::DeviceTypesEntry entry{"@NS@", description, TELEMETRY_TYPES_SOURCE};
} // namespace

// Device.hpp calls this: with it typed code brings the object above along.
namespace @NS@::device_ {
struct Types;
}
namespace telemetry::integration::qt::detail {
template<class Types> void DescriptionOf<Types>::isAPartOfThisProgram() noexcept {}
template struct DescriptionOf<::@NS@::device_::Types>;
} // namespace telemetry::integration::qt::detail
"""


def _description(schema):
    data = schema.descriptor
    rows = (",".join(map(str, data[at:at + 32])) + ",\n" for at in range(0, len(data), 32))
    return (DESCRIPTION.replace("@SHA@", schema.descriptor_sha256).replace("@NS@", schema.namespace)
            .replace("@BYTES@", "".join(rows)))


def _device(schema):
    roots, leaves = handle_tree(schema)
    chains = accesses(schema)
    places = {id(leaf): index for index, leaf in enumerate(leaves)}
    # Two endpoints of a flat descriptor may have one path: each has its member, neither the path.
    rows = "".join(f"    {{{_text(leaf.path)}, 0x{leaf.endpoint.id:08x}u, Kind::{_kind(leaf.endpoint)}, "
                   f"{'true' if leaf.registered else 'false'}}},\n" for leaf in leaves)
    members = "".join(
        f"template<> struct At<{index}> {{\n    using Type = {_type(schema, leaf.endpoint)};\n"
        f"    template<class D> static const Type& of(const D& device) noexcept {{ return device.{chain}; }}\n}};\n"
        for index, (leaf, chain) in enumerate(zip(leaves, chains)))
    symbols = [symbol for symbol, _ in roots]
    name = allocate(["Device"], symbols)[0]
    structures = _structures(roots, name)
    groups = "".join(_group(symbol, structure, node, places, "    ")
                     for (symbol, node), structure in zip(roots, structures))
    starts = ",\n          ".join(f"{member(symbol)}{{session}}" for symbol in symbols)
    # An array has at least one element; one that is not known is at no path.
    begin = " { qt_::detail::DescriptionOf<device_::Types>::isAPartOfThisProgram(); (void)session; }\n"
    support = SUPPORT.replace("@PLACES@", rows or '    {"", 0, Kind::OnlyRead, false},\n').replace("@MEMBERS@", members)
    guard = "".join(f'#pragma push_macro("{word}")\n#undef {word}\n' for word in QT_WORDS)
    return (
        "// Generated from a validated Telemetry Descriptor v3. Do not edit.\n"
        f"// Descriptor SHA-256: {schema.descriptor_sha256}\n"
        "// SPDX-License-Identifier: MIT\n"
        "//\n"
        "// The device's values, Commands and Services with their types, over a connection:\n"
        f"//   {schema.namespace}::{name} device{{session}};   // a telemetry::integration::qt::ConnectionSession\n"
        "//   device.<group>.<name>.read(this, [this](const auto& now) { if (now) show(now.value()); });\n"
        "// Each call takes who asks first and answers in the shape of qt/Answer.hpp. May still change.\n"
        "#pragma once\n\n"
        "#include <integration/qt/detail/TypedDevice.hpp>\n\n"
        "#include <cstddef>\n#include <cstdint>\n#include <iterator>\n#include <span>\n#include <type_traits>\n"
        "#include <utility>\n\n"
        "// A group or a value of the device may have one of Qt's words for its name.\n" + guard +
        '\n#include "Codec.hpp"\n\n'
        f"namespace {schema.namespace} {{" + support +
        f"class {name} {{\npublic:\n"
        f"    explicit {name}(qt_::ConnectionSession& session)" +
        (f"\n        : {starts}" if starts else "") + begin + "\n" + groups + METHODS +
        f"}};\n}} // namespace {schema.namespace}\n\n" +
        "".join(f'#pragma pop_macro("{word}")\n' for word in QT_WORDS))


def generate(schema):
    for part in schema.namespace.split("::"):
        if part in QT_WORDS:
            raise ValueError(f"{part} is a word of Qt: a set of types needs another name")
    folder = "cpp/" + schema.namespace.replace("::", "/")
    return {folder + "/Device.hpp": _device(schema), folder + "/Description.cpp": _description(schema)}

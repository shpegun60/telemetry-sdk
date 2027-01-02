"""Deeply immutable validated schema and deterministic public symbol allocation.

Type IDs remain the descriptor's original positional IDs, including when a
backend emits only reachable definitions. No native C++ offsets are inferred.
Named types live in a dedicated `types` scope, nested by their own
scope (`adc::Config` -> `types::adc::Config`). Endpoints have one form, the
group form (`api_groups`, `api_symbols`): every group is a nested scope that
holds its subgroups and endpoints side by side. A GroupTree descriptor gives
its own groups; a flat descriptor's catalogs of one name are one
root group of all three families, and two endpoints of different families
sharing a name there take a kind suffix (`Reset_Field`, `Reset_Command`), as
their path names neither. An endpoint's `symbol` is its symbol in its group.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

from dataclasses import dataclass
import hashlib
import struct
from types import MappingProxyType
from typing import Mapping, Optional

from .naming import SUPPORT_NAMES, allocate, validate_namespace
from .parser import Limits, parse


# Names the type scope cannot take although they are not C++/JS support names:
# `std` would shadow the standard library inside `detail`, `codecs`/`enums`
# are read inside the TS `types` namespaces, and the rest are JS object hazards.
TYPE_SCOPE_RESERVED = ("std", "codecs", "enums", "then", "toJSON", "prototype")
# Names a type may have in C++ and not in TypeScript. naming.KEYWORDS does not
# have them: there they would rename C++ types and Fields that programs use.
WEB_TYPE_RESERVED = ("arguments", "eval", "extends", "finally", "typeof")


def _freeze(value):
    if isinstance(value, dict):
        return MappingProxyType({key: _freeze(item) for key, item in value.items()})
    if isinstance(value, (list, tuple)):
        return tuple(_freeze(item) for item in value)
    return value


@dataclass(frozen=True)
class Endpoint:
    category: int
    id: int
    catalog_index: int
    catalog_name: str
    name: str
    group: str
    symbol: str
    value_type: int = 0
    request_type: int = 0
    response_type: int = 0
    capabilities: int = 0
    value_alias: str = ""
    request_alias: str = ""
    response_alias: str = ""


@dataclass(frozen=True)
class TypeSymbol:
    """Public symbol of one named type: `scope` is "" for a name without a scope.

    The web spelling is another one only for a symbol of WEB_TYPE_RESERVED.
    """
    name: str
    scope: str
    symbol: str
    web_scope: str
    web_symbol: str

    @property
    def detail(self):
        """C++ spelling inside `<ns>::detail`, where the type is defined."""
        return f"{self.scope}::{self.symbol}" if self.scope else self.symbol

    @property
    def cpp(self):
        """C++ spelling relative to the generated namespace."""
        return "types::" + self.detail

    @property
    def js(self):
        """JS/TS spelling relative to the generated module."""
        return "types." + (f"{self.web_scope}.{self.web_symbol}" if self.web_scope else self.web_symbol)


@dataclass(frozen=True)
class Group:
    """One group of a GroupTree descriptor, in pre-order."""
    index: int
    name: str
    path: str
    depth: int
    parent: Optional[int]
    symbol: str
    qualified: str  # the C++ path of symbols from the root, "adc::channel1"

    @property
    def js(self):
        return self.qualified.replace("::", ".")


@dataclass(frozen=True)
class Schema:
    raw: Mapping
    namespace: str
    descriptor_sha256: str
    endpoints: tuple[Endpoint, ...]
    member_names: tuple[tuple[str, ...], ...]
    enum_names: tuple[tuple[str, ...], ...]
    # Type names and the tree; empty or None when the descriptor has none.
    type_symbols: tuple[Optional[TypeSymbol], ...] = ()
    groups: Optional[tuple[Group, ...]] = None
    tree_symbols: tuple[str, ...] = ()  # per endpoint: its symbol among its group's siblings
    # The group form of the generated API, for every descriptor: a tree's own
    # groups, or one root group per catalog name of a catalog descriptor.
    api_groups: tuple[Group, ...] = ()
    api_group_of: tuple[int, ...] = ()  # per endpoint: its index in api_groups
    api_symbols: tuple[str, ...] = ()  # per endpoint: its symbol in its api group
    descriptor: bytes = b""  # the descriptor itself, for a program that carries it

    @property
    def types(self):
        return self.raw["types"]

    @property
    def fingerprint(self):
        return self.raw["fingerprint"]

    @property
    def minor(self):
        """The descriptor minor: always 1 (v3.1), as the parser refuses any other."""
        return self.raw["minor"]

    @property
    def tree(self):
        """True for a GroupTree descriptor: one shared tree of nested groups."""
        return self.raw["groups"] is not None

    @property
    def attributes(self):
        """Every attribute of the descriptor, raw: record, id, category, offset, tag, value bytes."""
        return self.raw["attributes"]

    def member_limits(self, type_id):
        """What a struct type declares for its members, by member index: range, unit, step, decimals, default."""
        return self.types[type_id].get("limits", {})

    def field_limits(self, endpoint):
        """What a Field declares for its own value; a struct Field never does, its type's members do."""
        return self._record(endpoint).get("limits", {}) if endpoint.category == 1 else {}

    def ask(self, endpoint):
        """The sentence a person is asked before this Command or Service is called, maybe empty; None: not asked."""
        return self._record(endpoint).get("ask")

    def _record(self, endpoint):
        first = self.raw["catalogs"][endpoint.category - 1][endpoint.catalog_index]["first"]
        return self.raw["endpoints"][endpoint.category - 1][first + (endpoint.id & 0xffff)]

    def type_symbol(self, type_id):
        return self.type_symbols[type_id] if self.type_symbols else None

    def endpoint_path(self, endpoint):
        """The section-15 path of an endpoint: group/.../endpoint, flat names escaped."""
        from .parser import escape_segment
        if self.groups is not None:
            return self.groups[endpoint.catalog_index].path + "/" + endpoint.name
        return escape_segment(endpoint.catalog_name) + "/" + escape_segment(endpoint.name)

    @property
    def descriptor_header(self):
        """Reproduce the exact declared header from the already validated IR."""
        counts = []
        for catalogs, endpoints in zip(self.raw["catalogs"], self.raw["endpoints"]):
            counts.extend((len(catalogs), len(endpoints)))
        return struct.pack("<4sHHHHIQ10I", b"TDS3", 3, self.minor, 64, self.raw["flags"], self.raw["total"],
                           self.fingerprint, len(self.types), *counts, *self.raw["offsets"])


def _web_spelling(symbol, scope):
    """A word of WEB_TYPE_RESERVED with the first number that no C++ symbol of its scope has; any other as it is.

    JavaScript has the C++ symbols too, so a number of one of those would name two types.
    """
    number = 2
    while f"{symbol}_{number}" in scope:
        number += 1
    return f"{symbol}_{number}" if symbol in WEB_TYPE_RESERVED else symbol


def _type_symbols(raw):
    """Allocate `types::scope::Name` symbols: scopes and unscoped names share one scope.

    Support names are not protected here (a struct called Status stays Status);
    keywords, macros, `Type_N` and TYPE_SCOPE_RESERVED are.
    """
    named = [(item["id"], item["name"]) for item in raw["types"] if item.get("name")]
    if not named:
        return ()
    top, inner = [], {}
    for type_id, name in named:
        scope, _, own = name.rpartition("::")
        key = ("scope", scope) if scope else ("type", own)
        if key not in top:
            top.append(key)
        if scope:
            inner.setdefault(scope, []).append((type_id, own))
    top_symbols = dict(zip(top, allocate((wire for _, wire in top), TYPE_SCOPE_RESERVED,
                                         protect_support=False)))
    beside = set(top_symbols.values())
    result = [None] * len(raw["types"])
    for type_id, name in named:
        scope, _, own = name.rpartition("::")
        if not scope:
            symbol = top_symbols[("type", own)]
            result[type_id] = TypeSymbol(name, "", symbol, "", _web_spelling(symbol, beside))
    for scope, rows in inner.items():
        symbols = allocate((own for _, own in rows), TYPE_SCOPE_RESERVED, protect_support=False)
        above = top_symbols[("scope", scope)]
        for (type_id, _), symbol in zip(rows, symbols):
            result[type_id] = TypeSymbol(raw["types"][type_id]["name"], above, symbol,
                                         _web_spelling(above, beside), _web_spelling(symbol, set(symbols)))
    return tuple(result)


def _group_tree(raw):
    """Symbols of a GroupTree: each group is a scope holding its subgroups, then its
    Fields, Commands and Services, all allocated together (they are siblings)."""
    groups = raw["groups"]
    held = {}
    for index, group in enumerate(groups):
        held.setdefault(group["parent"], []).append(("group", index, group["name"]))
    for category, rows in enumerate(raw["endpoints"]):
        for local, row in enumerate(rows):
            held.setdefault(row["id"] >> 16, []).append(("endpoint", (category, local), row["name"]))
    symbols = {}
    for items in held.values():
        for (kind, key, _), symbol in zip(items, allocate(name for _, _, name in items)):
            symbols[(kind, key)] = symbol
    result = []
    for index, group in enumerate(groups):
        own = symbols[("group", index)]
        parent = group["parent"]
        qualified = own if parent is None else result[parent].qualified + "::" + own
        result.append(Group(index, group["name"], group["path"], group["depth"], parent, own, qualified))
    return tuple(result), symbols


def load_schema(data: bytes, namespace="device_api", limits=Limits()):
    """Validate before naming, then publish only recursively immutable values."""
    namespace = validate_namespace(namespace)
    if not isinstance(data, bytes):
        raise TypeError("load_schema requires immutable bytes")
    raw = parse(data, limits)
    groups, tree_symbols = None, {}
    catalog_names = ()
    if raw["groups"] is not None:
        groups, tree_symbols = _group_tree(raw)
        group_symbols = None
    else:
        catalog_names = tuple(dict.fromkeys(
            catalog["name"] for catalogs in raw["catalogs"] for catalog in catalogs))
        group_symbols = dict(zip(catalog_names, allocate(catalog_names)))
    pending, siblings = [], []
    for category, catalogs in enumerate(raw["catalogs"], 1):
        for catalog in catalogs:
            rows = raw["endpoints"][category - 1][catalog["first"]:
                                                    catalog["first"] + catalog["count"]]
            group = (groups[catalog["group"]].qualified if groups is not None
                     else group_symbols[catalog["name"]])
            for local, row in enumerate(rows):
                pending.append(dict(
                    category=category, id=row["id"], catalog_index=catalog["group"],
                    catalog_name=catalog["name"], name=row["name"],
                    group=group, symbol="",  # its symbol in its group, set below
                    value_type=row["type"] if category == 1 else 0,
                    request_type=row["type"] if category != 1 else 0,
                    response_type=row.get("response", 0),
                    capabilities=row.get("capabilities", 0)))
                if groups is not None:
                    siblings.append(tree_symbols[("endpoint", (category - 1, catalog["first"] + local))])
    # All endpoint aliases coexist in group::types, irrespective of category.
    alias_scopes = {}
    for item in pending:
        requests, locations = alias_scopes.setdefault(item["group"], ([], []))
        if item["category"] == 1:
            requests.append(item["name"])
            locations.append((item, "value_alias"))
        else:
            requests.append(item["name"] + "Request")
            locations.append((item, "request_alias"))
            if item["category"] == 3:
                requests.append(item["name"] + "Response")
                locations.append((item, "response_alias"))
    for requests, locations in alias_scopes.values():
        for (item, key), alias in zip(locations, allocate(requests, SUPPORT_NAMES)):
            item[key] = alias
    member_names = tuple(allocate((name for _, name in item.get("members", ())),
                                  (f"Type_{item['id']}",), protect_support=False)
                         for item in raw["types"])
    enum_names = tuple(allocate((name for _, name in item.get("entries", ())),
                                (f"Type_{item['id']}",))
                       for item in raw["types"])
    if groups is not None:
        api_groups, api_group_of, api_symbols = groups, tuple(
            item["catalog_index"] for item in pending), tuple(siblings)
    else:
        api_groups, api_group_of, api_symbols = _catalog_groups(catalog_names, group_symbols, pending)
    # One form: an endpoint's public symbol is the one beside its group's other items.
    for item, symbol in zip(pending, api_symbols):
        item["symbol"] = symbol
    return Schema(_freeze(raw), namespace, hashlib.sha256(data).hexdigest(),
                  tuple(Endpoint(**item) for item in pending), member_names, enum_names,
                  _type_symbols(raw), groups, tuple(siblings), api_groups, api_group_of, api_symbols, data)


KIND_WORDS = ("", "Field", "Command", "Service")


def _catalog_groups(catalog_names, group_symbols, pending):
    """The group form of a catalog descriptor: one root group per catalog name.

    A group holds the endpoints of all three families in family order, as a
    tree group does. A name that endpoints of two families share is ambiguous
    as a path (RuntimeSchema::findEndpoint refuses it too), so each of them
    takes its kind as a suffix before the symbols are allocated.
    """
    from .parser import escape_segment
    index = {name: position for position, name in enumerate(catalog_names)}
    api_groups = tuple(Group(position, name, escape_segment(name), 0, None, group_symbols[name],
                             group_symbols[name]) for position, name in enumerate(catalog_names))
    api_group_of = tuple(index[item["catalog_name"]] for item in pending)
    members = {}
    for number, item in enumerate(pending):
        members.setdefault(api_group_of[number], []).append(number)
    api_symbols = [""] * len(pending)
    for numbers in members.values():
        families = {}
        for number in numbers:
            families.setdefault(pending[number]["name"], set()).add(pending[number]["category"])
        bases = [pending[number]["name"] + "_" + KIND_WORDS[pending[number]["category"]]
                 if len(families[pending[number]["name"]]) > 1 else pending[number]["name"]
                 for number in numbers]
        for number, symbol in zip(numbers, allocate(bases)):
            api_symbols[number] = symbol
    return api_groups, api_group_of, tuple(api_symbols)

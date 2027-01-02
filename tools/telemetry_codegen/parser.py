"""Bounded production Descriptor v3.1 parser; no C++ producer code is imported.

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
C++ producer goldens and the independent JS consumer validate this parser.
Descriptor v3.1 is the only version read; a v3.0 descriptor (minor 0) is
refused with VERSION_REFUSAL. Its optional parts are a unique type name on
Enum/Struct records, a skippable attribute area after any record payload, and
the GroupTree mode: one shared tree of group records in pre-order replaces the
three family catalogs.
Attributes are validated and kept raw beside the model, as (record, tag,
bytes): a descriptor with attributes yields the model of the same bytes
without them, plus its `attributes` list. The SDK tags Range (0x01), Unit
(0x02), Default (0x03), Step (0x04) and Decimals (0x06) are checked against the record
that carries them and decoded into `limits`: on a struct type, by member index; on a
Field, for the Field's own value (WireV3, value limits). Ask (0x05) is the `ask` of a
Command or a Service, {'text': the sentence, which may be empty}; none where nothing is asked.
"""
from dataclasses import dataclass
import struct


# Descriptor contract refusal raised by every bounded parser check.
class InvalidDescriptor(ValueError):
    pass


# The one refusal of a descriptor v3.0 (header minor 0), worded as the C++
# (ParseError::Version) and JS decoders word it.
VERSION_REFUSAL = 'Descriptor v3.0 is not supported: this SDK reads descriptor v3.1 only'


# Immutable parser ceilings checked before slicing strings or allocating record lists.
@dataclass(frozen=True)
class Limits:
    descriptor_bytes: int = 4194304
    types: int = 4096
    members: int = 256
    array_elements: int = 65536
    string_bytes: int = 4096
    enum_entries: int = 65536
    catalogs: int = 65536
    endpoints: int = 65536
    wire_bytes: int = 1048576
    depth: int = 32
    expanded_nodes: int = 262144
    # Group-tree ceilings: hosts are lenient (a producer's defaults are 8/64/256).
    group_depth: int = 255
    name_bytes: int = 4096
    path_bytes: int = 4096


TYPE_NAMED = 1
RECORD_ATTRIBUTES = 1
HEADER_GROUP_TREE = 1
GROUP_CATEGORY = 0
PATH_CHARACTERS = '/.[]\\'
ATTRIBUTE_HEADER_BYTES = 5  # u8 tag, u32 length


def require(condition, reason):
    if not condition:
        raise InvalidDescriptor(reason)


def fingerprint(data):
    result = 0xCBF29CE484222325
    for index, byte in enumerate(data):
        result = ((result ^ (0 if 16 <= index < 24 else byte)) * 0x100000001B3) & 0xffffffffffffffff
    return result


def type_name_shape_valid(name):
    """[scope "::"] name: at most one "::", each part nonempty, without ':' or / . [ ] \\."""
    parts = name.split('::', 1) if '::' in name else [name]
    return all(part and not any(c in part for c in ':/.[]\\') for part in parts)


def tree_name_valid(name):
    """A group or endpoint name of a tree is a path segment: no / . [ ] or backslash."""
    return not any(c in name for c in PATH_CHARACTERS)


def escape_segment(name):
    """A flat descriptor's name in a path: backslash before / . [ ] and backslash."""
    return ''.join('\\' + c if c in PATH_CHARACTERS else c for c in name)


def split_path(path):
    """group/.../endpoint[.member|[i]]... -> (segments, member suffix); None if malformed.

    A backslash escapes the next character, so a flat name keeps any UTF-8.
    """
    segments, current, i = [], '', 0
    while i < len(path):
        c = path[i]
        if c == '\\':
            if i + 1 == len(path):
                return None
            current += path[i + 1]
            i += 2
            continue
        if c == '/':
            if not current:
                return None
            segments.append(current)
            current = ''
        elif c in '.[':
            break
        elif c == ']':
            return None
        else:
            current += c
        i += 1
    if not current:
        return None
    segments.append(current)
    return segments, path[i:]


def group_path(groups, index):
    """The path of one group, group/.../group, escaped for a flat descriptor."""
    parts = []
    while index is not None:
        parts.append(escape_segment(groups[index]['name']))
        index = groups[index]['parent']
    return '/'.join(reversed(parts))


def endpoint_path(model, category, endpoint):
    """group/.../endpoint in a tree, escaped group/endpoint in a flat descriptor."""
    group = endpoint['id'] >> 16
    if model['groups'] is not None:
        return model['groups'][group]['path'] + '/' + endpoint['name']
    return escape_segment(model['catalogs'][category][group]['name']) + '/' + escape_segment(endpoint['name'])


def find_group(model, path):
    """The group record of a tree at path, or None."""
    split = split_path(path)
    if model['groups'] is None or split is None or split[1]:
        return None
    parent = None
    found = None
    for segment in split[0]:
        found = next((i for i, g in enumerate(model['groups'])
                      if g['parent'] == parent and g['name'] == segment), None)
        if found is None:
            return None
        parent = found
    return model['groups'][found]


def find_endpoint(model, path):
    """(category, endpoint, member suffix) for group/.../endpoint[.member[i]], or None.

    In a tree the path alone is unique. In a flat descriptor the group is one
    escaped segment, and a path naming endpoints of two families is ambiguous.
    """
    split = split_path(path)
    if split is None or len(split[0]) < 2:
        return None
    segments, suffix = split
    matches = []
    if model['groups'] is not None:
        group = find_group(model, '/'.join(escape_segment(s) for s in segments[:-1]))
        if group is None:
            return None
        index = model['groups'].index(group)
        for category in range(3):
            for endpoint in model['endpoints'][category]:
                if endpoint['id'] >> 16 == index and endpoint['name'] == segments[-1]:
                    matches.append((category, endpoint))
    elif len(segments) == 2:
        for category in range(3):
            for catalog in model['catalogs'][category]:
                if catalog['name'] != segments[0]:
                    continue
                for endpoint in model['endpoints'][category][catalog['first']:catalog['first'] + catalog['count']]:
                    if endpoint['name'] == segments[1]:
                        matches.append((category, endpoint))
    return (*matches[0], suffix) if len(matches) == 1 else None


def attribute_tag_class(tag):
    """Reserved, advisory (SDK), application or critical, per the v3.1 u8 tag table."""
    if 0x01 <= tag <= 0x3F:
        return 'advisory'
    if 0x40 <= tag <= 0x7F:
        return 'application'
    if 0x81 <= tag <= 0xBF:
        return 'critical'
    return 'reserved'  # 0x00, 0x80, 0xC0..0xFF


# Bounded cursor over one descriptor section or record payload.
# API: take/number consume bytes; zeros/text validate content; record creates a
# bounded child reader; done requires exact payload exhaustion or, when the
# record header flags an attribute area, a valid area that runs to its end.
class Reader:
    def __init__(self, data, begin, end, limits):
        self.data, self.pos, self.end, self.limits = data, begin, end, limits
        self.attributes = False
        self.items = ()  # (tag, value bytes) of a record's attribute area, kept raw

    def take(self, count):
        require(0 <= count <= self.end - self.pos, 'truncated record')
        start = self.pos
        self.pos += count
        return self.data[start:self.pos]

    def number(self, size):
        return int.from_bytes(self.take(size), 'little')

    def zeros(self, size):
        require(all(x == 0 for x in self.take(size)), 'reserved bytes')

    def text(self):
        size = self.number(4)
        # Check before slicing/decoding/allocation of a Python string.
        require(0 < size <= self.limits.string_bytes, 'string budget')
        raw = self.take(size)
        require(0 not in raw, 'embedded NUL')
        try:
            return bytes(raw).decode('utf-8', errors='strict')
        except UnicodeDecodeError as error:
            raise InvalidDescriptor('invalid UTF-8') from error

    def record(self, kind):
        begin = self.pos
        require(self.number(1) == kind, 'record kind/order')
        require(self.number(1) == 1, 'record version')
        flags = self.number(2)
        # The record flags define bit 0 only.
        require(flags in (0, RECORD_ATTRIBUTES), 'reserved bytes')
        size = self.number(4)
        require(size <= self.end - self.pos, 'record length')
        result = Reader(self.data, self.pos, self.pos + size, self.limits)
        result.attributes = flags == RECORD_ATTRIBUTES
        self.pos += size
        result.offset = begin
        return result

    def done(self):
        """End a record: exact payload, or a canonical attribute area to its end.

        Each attribute is u8 tag, u32 length, value; tags ascend strictly, so a
        tag appears at most once per record and its value describes the whole
        record. A value is skipped by its length; Range, Unit and Default are
        checked by the record's caller, against the record (value limits).
        """
        if not self.attributes:
            require(self.pos == self.end, 'extra or missing payload bytes')
            return
        require(self.pos < self.end, 'attribute area: flag without attribute')
        previous = None
        items = []
        while self.pos < self.end:
            require(self.end - self.pos >= ATTRIBUTE_HEADER_BYTES, 'attribute area: header cut short')
            tag, length = struct.unpack_from('<BI', self.data, self.pos)
            self.pos += ATTRIBUTE_HEADER_BYTES
            require(length <= self.end - self.pos, 'attribute area: value past the record')
            items.append((tag, bytes(self.data[self.pos:self.pos + length])))
            self.pos += length
            require(previous is None or previous < tag, 'attribute area: tag out of order or repeated')
            previous = tag
            category = attribute_tag_class(tag)
            require(category != 'reserved', 'reserved attribute tag')
            # No SDK critical tag is defined: every critical tag is unknown here.
            require(category != 'critical', 'unknown critical attribute tag')
        self.items = tuple(items)


RANGE_TAG, UNIT_TAG, DEFAULT_TAG, STEP_TAG, ASK_TAG, DECIMALS_TAG = 0x01, 0x02, 0x03, 0x04, 0x05, 0x06
MAX_UNIT_BYTES, MAX_ASK_BYTES, MAX_DECIMALS = 32, 120, 9
SCALAR_FORMATS = {1: '<?', 2: '<B', 3: '<b', 4: '<H', 5: '<h', 6: '<I', 7: '<i', 8: '<Q', 9: '<q',
                  10: '<f', 11: '<d'}


def number_code(types, type_id):
    """The scalar code Range and Unit apply to: a number, or an array of numbers; 0 otherwise."""
    item = types[type_id]
    if item['kind'] == 4:
        item = types[item['element']]
    return item['code'] if item['kind'] == 1 and item['code'] != 1 else 0


def limit_value(types, type_id, data, offset):
    """A default's canonical bytes as a value; refuses bool other than 0/1 and unknown enum codes."""
    item = types[type_id]
    kind = item['kind']
    if kind == 1:
        if item['code'] == 1:
            require(data[offset] <= 1, 'value limits: default not a value of its type')
            return data[offset] == 1
        return struct.unpack_from(SCALAR_FORMATS[item['code']], data, offset)[0]
    if kind == 2:
        code = types[item['underlying']]['code']
        value = struct.unpack_from(SCALAR_FORMATS[code], data, offset)[0]
        require(any(entry == value for entry, _ in item['entries']), 'value limits: default not a value of its type')
        return value
    if kind == 4:
        child = types[item['element']]
        return [limit_value(types, item['element'], data, offset + i * child['wire']) for i in range(item['count'])]
    result = {}
    for child_id, name in item['members']:
        result[name] = limit_value(types, child_id, data, offset)
        offset += types[child_id]['wire']
    return result


def plain_text(raw, what):
    """UTF-8 without a control character; what: the words of the refusal before "with" or "that is"."""
    require(all(c >= 0x20 and c != 0x7f for c in raw), what + ' with a control character')
    try:
        return raw.decode('utf-8', errors='strict')
    except UnicodeDecodeError as error:
        raise InvalidDescriptor(what + ' that is not UTF-8') from error


def limit_item(types, tag, type_id, data, offset, end):
    """One item of one tag for a value of type_id: (size, decoded)."""
    if tag == RANGE_TAG:
        code = number_code(types, type_id)
        require(code != 0, 'value limits: a range on a value that is not a number')
        width = struct.calcsize(SCALAR_FORMATS[code])
        require(offset + 2 * width <= end, 'value limits: item past its attribute')
        low, high = struct.unpack_from('<' + SCALAR_FORMATS[code][1] * 2, data, offset)
        require(code not in (10, 11) or all(x == x and abs(x) != float('inf') for x in (low, high)),
                'value limits: a bound that is not finite')
        require(low <= high, 'value limits: low above high')
        return 2 * width, (low, high)
    if tag == STEP_TAG:
        code = number_code(types, type_id)
        require(code != 0, 'value limits: a step on a value that is not a number')
        width = struct.calcsize(SCALAR_FORMATS[code])
        require(offset + width <= end, 'value limits: item past its attribute')
        step = struct.unpack_from(SCALAR_FORMATS[code], data, offset)[0]
        require(code not in (10, 11) or (step == step and abs(step) != float('inf')),
                'value limits: a step that is not finite')
        require(step > 0, 'value limits: a step that is not above zero')
        return width, step
    if tag == UNIT_TAG:
        require(number_code(types, type_id) != 0, 'value limits: a unit on a value that is not a number')
        require(offset + 4 <= end, 'value limits: item past its attribute')
        length = int.from_bytes(data[offset:offset + 4], 'little')
        require(1 <= length <= MAX_UNIT_BYTES and offset + 4 + length <= end, 'value limits: a unit of 1 to 32 bytes')
        return 4 + length, plain_text(bytes(data[offset + 4:offset + 4 + length]), 'value limits: a unit')
    if tag == DECIMALS_TAG:
        require(number_code(types, type_id) in (10, 11), 'value limits: decimals of a value that is not a float')
        require(offset + 1 <= end, 'value limits: item past its attribute')
        require(data[offset] <= MAX_DECIMALS, 'value limits: 0 to 9 decimals')
        return 1, data[offset]
    wire = types[type_id]['wire']
    require(offset + wire <= end, 'value limits: item past its attribute')
    return wire, limit_value(types, type_id, data, offset)


def default_inside(value, bounds):
    values = value if isinstance(value, list) else [value]
    return all(bounds[0] <= v <= bounds[1] for v in values)


LIMIT_KEYS = {RANGE_TAG: 'range', UNIT_TAG: 'unit', DEFAULT_TAG: 'default', STEP_TAG: 'step', DECIMALS_TAG: 'decimals'}
SDK_TAGS = frozenset((*LIMIT_KEYS, ASK_TAG))  # those this reader knows; another one is kept raw


def field_limits(types, type_id, items):
    """A Field record's limits: each value one item of the Field's type."""
    result = {}
    for tag, value in items:
        if tag not in LIMIT_KEYS:
            continue
        require(tag != DEFAULT_TAG or types[type_id]['kind'] != 3, 'value limits: a default on a struct Field')
        size, decoded = limit_item(types, tag, type_id, value, 0, len(value))
        require(size == len(value), 'value limits: attribute length')
        result[LIMIT_KEYS[tag]] = decoded
    if 'range' in result and 'default' in result:
        require(default_inside(result['default'], result['range']), 'value limits: default outside its range')
    return result


def struct_limits(types, item, items):
    """A Struct Type record's limits: a member bitmap, then one item per member set."""
    members = item['members']
    count = len(members)
    size = (count + 7) // 8
    result = {}
    for tag, value in items:
        if tag not in LIMIT_KEYS:
            continue
        require(size > 0 and len(value) >= size, 'value limits: member bitmap')
        bitmap = value[:size]
        require(any(bitmap), 'value limits: an empty member bitmap')
        require(count % 8 == 0 or bitmap[-1] >> (count % 8) == 0, 'value limits: a bit past the last member')
        at = size
        for index, (child_id, _) in enumerate(members):
            if bitmap[index >> 3] >> (index & 7) & 1:
                used, decoded = limit_item(types, tag, child_id, value, at, len(value))
                at += used
                result.setdefault(index, {})[LIMIT_KEYS[tag]] = decoded
        require(at == len(value), 'value limits: attribute length')
    for limits in result.values():
        if 'range' in limits and 'default' in limits:
            require(default_inside(limits['default'], limits['range']), 'value limits: default outside its range')
    return result


def parse(data, limits=Limits()):
    # Generation profiles may tighten the default ceilings, never widen them.
    require(isinstance(limits, Limits), 'invalid parser limits')
    for name, ceiling in vars(Limits()).items():
        value = getattr(limits, name)
        require(type(value) is int and 0 <= value <= ceiling, 'invalid parser limits')
    # Reject untrusted sizes/counts before creating record lists. memoryview
    # borrows input storage and does not duplicate a whole descriptor.
    require(64 <= len(data) <= limits.descriptor_bytes, 'descriptor budget')
    data = memoryview(data)
    require(bytes(data[:4]) == b'TDS3', 'magic')
    major, minor, header, flags, total, stored_hash, *tail = struct.unpack_from('<4HIQ10I', data, 4)
    # Descriptor v3.0 (minor 0) has a refusal of its own; any other minor but
    # v3.1's is an unknown header. The header flags define bit 0, GroupTree, only.
    require(major != 3 or minor != 0, VERSION_REFUSAL)
    require(major == 3 and minor == 1 and header == 64 and flags in (0, HEADER_GROUP_TREE),
            'header version/flags')
    tree = flags == HEADER_GROUP_TREE
    require(total == len(data), 'total length')
    type_count, fc, fe, cc, ce, sc, se, type_start, cat_start, ep_start = tail
    cat_counts, ep_counts = (fc, cc, sc), (fe, ce, se)
    # In a tree every family's catalog count is the group count G.
    require(not tree or fc == cc == sc, 'header: group tree catalog counts differ')
    records = fc if tree else sum(cat_counts)
    require(12 <= type_count <= limits.types, 'type budget')
    require(records <= limits.catalogs, 'catalog budget')
    require(sum(ep_counts) <= limits.endpoints, 'endpoint budget')
    require(all(c <= 65536 for c in cat_counts), 'group index capacity')
    require(type_start == 64 <= cat_start <= ep_start <= total, 'section offsets')
    require(type_count * 20 <= cat_start - type_start, 'type count/bytes')
    require(records * 29 <= ep_start - cat_start, 'catalog count/bytes')
    require(sum(ep_counts) * 21 <= total - ep_start, 'endpoint count/bytes')
    require(stored_hash == fingerprint(data), 'fingerprint')

    attributes = []

    def keep(row, item, record, ident, category=None):
        """Keep one record's attribute area raw, as (record, tag, bytes).

        inspect lists it and the C++ bindings refuse a model that carries one.
        The value limits are also decoded, as `limits`, and Ask as `ask`; host outputs
        read those and no other tag.
        """
        require(record not in ('type', 'field') or all(tag != ASK_TAG for tag, _ in row.items),
                'ask: on a Type or a Field')
        if row.items:
            item['attributes'] = row.items
            attributes.extend(dict(record=record, id=ident, category=category, offset=row.offset,
                                   tag=tag, value=value) for tag, value in row.items)

    reader = Reader(data, type_start, cat_start, limits)
    types = []
    type_names = set()
    enum_total = 0
    scalar_sizes = (0, 1, 1, 1, 2, 2, 4, 4, 8, 8, 4, 8)

    def reference(type_id, current, nonvoid=True):
        require(0 <= type_id < current and (type_id != 0 or not nonvoid), 'backward type reference')
        return types[type_id]

    for index in range(type_count):
        row = reader.record(1)
        require(row.number(4) == index, 'positional type ID')
        kind = row.number(1)
        type_flags = row.number(1)
        require(type_flags in (0, TYPE_NAMED), 'reserved bytes')
        row.zeros(2)
        wire = row.number(4)
        require(wire <= limits.wire_bytes, 'value wire budget')
        require((index == 0 and kind == 0) or (1 <= index <= 11 and kind == 1) or
                (index >= 12 and kind in (2, 3, 4)), 'type kind/builtin position')
        require(not row.attributes or kind >= 2, 'type kind: attributes on Void/Scalar')
        item = dict(id=index, kind=kind, wire=wire, offset=row.offset, depth=0, nodes=0)
        if type_flags == TYPE_NAMED:
            require(kind in (2, 3), 'type kind: name on a type other than Enum/Struct')
            name = row.text()
            require(type_name_shape_valid(name), 'type kind: type name shape')
            require(all(len(part.encode()) <= limits.name_bytes for part in name.split('::')) and
                    len(name.encode()) <= limits.path_bytes, 'name budget')
            require(name not in type_names, 'duplicate type name')
            type_names.add(name)
            item['name'] = name
        expected_wire = 0
        if kind == 1:
            code = row.number(1)
            row.zeros(3)
            require(code == index, 'builtin scalar code')
            expected_wire = scalar_sizes[code]
            item.update(code=code, nodes=1)
        elif kind == 2:
            underlying_id = row.number(4)
            underlying = reference(underlying_id, index)
            require(underlying['kind'] == 1 and 2 <= underlying['code'] <= 9, 'enum underlying integer')
            count = row.number(4)
            enum_total += count
            require(enum_total <= limits.enum_entries, 'enum budget')
            expected_wire = underlying['wire']
            require(count * (expected_wire + 5) <= row.end - row.pos, 'enum count/bytes')
            entries, previous = [], None
            signed = underlying['code'] in (3, 5, 7, 9)
            for _ in range(count):
                value = int.from_bytes(row.take(expected_wire), 'little', signed=signed)
                require(previous is None or previous < value, 'enum code order/duplicate')
                previous = value
                entries.append((value, row.text()))
            item.update(underlying=underlying_id, entries=entries, nodes=1)
        elif kind == 3:
            count = row.number(4)
            require(count <= limits.members, 'struct member budget')
            require(count * 9 <= row.end - row.pos, 'member count/bytes')
            members, names = [], set()
            depth, nodes = 1, 1
            for _ in range(count):
                child_id = row.number(4)
                child = reference(child_id, index)
                name = row.text()
                require(not tree or len(name.encode()) <= limits.name_bytes, 'name budget')
                require(name not in names, 'duplicate member name')
                names.add(name)
                members.append((child_id, name))
                expected_wire += child['wire']
                nodes += child['nodes']
                depth = max(depth, 1 + child['depth'])
            item.update(members=members, depth=depth, nodes=nodes)
        elif kind == 4:
            child_id = row.number(4)
            child = reference(child_id, index)
            count = row.number(4)
            require(count <= limits.array_elements, 'array element budget')
            expected_wire = count * child['wire']
            item.update(element=child_id, count=count, depth=1 + child['depth'],
                        nodes=1 + count * child['nodes'])
        require(wire == expected_wire, 'wire size mismatch')
        require(item['depth'] <= limits.depth, 'type depth budget')
        require(item['nodes'] <= limits.expanded_nodes, 'expanded node budget')
        row.done()
        keep(row, item, 'type', index)
        types.append(item)
        if any(tag in LIMIT_KEYS for tag, _ in row.items):
            require(kind == 3, 'value limits on a type other than Struct')
            item['limits'] = struct_limits(types, item, row.items)
    reader.done()

    reader = Reader(data, cat_start, ep_start, limits)
    catalogs = [[], [], []]
    groups = [] if tree else None
    firsts = [0, 0, 0]
    for index in range(fc if tree else 0):
        # One group of the shared tree, in pre-order.
        row = reader.record(2)
        require(row.number(1) == GROUP_CATEGORY, 'catalog category/order')
        row.zeros(1)
        depth = row.number(2)
        counts = (row.number(4), row.number(4), row.number(4))
        name = row.text()
        require(depth < limits.group_depth, 'group depth budget')
        require(depth <= (groups[-1]['depth'] + 1 if groups else 0), 'catalog: group depth outline')
        require(tree_name_valid(name), 'catalog: tree name character')
        parent = None
        if depth:
            parent = next(i for i in range(index - 1, -1, -1) if groups[i]['depth'] == depth - 1)
        item = dict(name=name, depth=depth, parent=parent, counts=counts, first=tuple(firsts),
                    offset=row.offset)
        groups.append(item)
        path = group_path(groups, index)
        item['path'] = path
        require(len(name.encode()) <= limits.name_bytes and len(path.encode()) <= limits.path_bytes,
                'name budget')
        for category in range(3):
            require(counts[category] <= 65536 and counts[category] <= ep_counts[category] - firsts[category],
                    'catalog entry count')
            catalogs[category].append(dict(group=index, first=firsts[category], count=counts[category],
                                           name=name, offset=row.offset))
            firsts[category] += counts[category]
        row.done()
        keep(row, item, 'group', index)
    if tree:
        require(tuple(firsts) == ep_counts, 'catalog total entries')
    for category, count in enumerate(() if tree else cat_counts):
        first, names = 0, set()
        for group in range(count):
            row = reader.record(2)
            require(row.number(1) == category + 1, 'catalog category/order')
            row.zeros(3)
            require(row.number(4) == group, 'catalog group index')
            require(row.number(4) == first, 'catalog first entry')
            entries = row.number(4)
            require(entries <= 65536 and entries <= ep_counts[category] - first, 'catalog entry count')
            name = row.text()
            require(name not in names, 'duplicate catalog name')
            names.add(name)
            catalogs[category].append(dict(group=group, first=first, count=entries, name=name, offset=row.offset))
            first += entries
            row.done()
            keep(row, catalogs[category][-1], 'catalog', group, category + 1)
        require(first == ep_counts[category], 'catalog total entries')
    reader.done()

    reader = Reader(data, ep_start, total, limits)
    endpoints = [[], [], []]
    for category in range(3):
        for catalog in catalogs[category]:
            names = set()
            for local in range(catalog['count']):
                row = reader.record(category + 3)
                packed = row.number(4)
                require(packed == catalog['group'] << 16 | local, 'endpoint positional ID')
                primary = row.number(4)
                require(primary < len(types), 'endpoint type reference')
                kind = types[primary]['kind']
                item = dict(id=packed, type=primary, offset=row.offset)
                if category == 0:
                    require(primary != 0, 'Void Field')
                    caps = row.number(1)
                    require(caps in (1, 3), 'Field capabilities')
                    row.zeros(3)
                    item['capabilities'] = caps
                else:
                    require(kind in (0, 3), 'request must be Void/Struct')
                    if category == 2:
                        response = row.number(4)
                        require(response < len(types) and types[response]['kind'] in (0, 3), 'response must be Void/Struct')
                        item['response'] = response
                name = row.text()
                require(name not in names, 'duplicate endpoint name')
                if tree:
                    require(tree_name_valid(name), 'endpoint: tree name character')
                    path = groups[catalog['group']]['path'] + '/' + name
                    require(len(name.encode()) <= limits.name_bytes and len(path.encode()) <= limits.path_bytes,
                            'name budget')
                names.add(name)
                item['name'] = name
                row.done()  # only a flagged, skippable attribute area may follow the name
                keep(row, item, ('field', 'command', 'service')[category], packed)
                if any(tag in LIMIT_KEYS for tag, _ in row.items):
                    require(category == 0, 'value limits on a Command or Service')
                    item['limits'] = field_limits(types, primary, row.items)
                for tag, value in row.items:
                    if tag == ASK_TAG:
                        require(len(value) <= MAX_ASK_BYTES, 'ask: a sentence of at most 120 bytes')
                        item['ask'] = {'text': plain_text(bytes(value), 'ask: a sentence')}
                endpoints[category].append(item)
    reader.done()
    if tree:
        # Names are unique among everything one group holds, like a folder:
        # its subgroups and the endpoints of all three families.
        held = {}
        for index, group in enumerate(groups):
            held.setdefault(group['parent'], []).append(group['name'])
        for category in range(3):
            for endpoint in endpoints[category]:
                held.setdefault(endpoint['id'] >> 16, []).append(endpoint['name'])
        for names in held.values():
            require(len(names) == len(set(names)), 'duplicate sibling name')
    return dict(fingerprint=stored_hash, total=total, minor=minor, flags=flags, types=types,
                catalogs=catalogs, endpoints=endpoints, groups=groups,
                offsets=(type_start, cat_start, ep_start), attributes=tuple(attributes))

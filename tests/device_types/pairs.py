"""Pairs of descriptions made at random, one after another, for the two comparisons.

    python pairs.py <count> <seed> <file>

The second of a pair is the first one changed in a few places: another number type, a list
of names of another size, a member more, less or moved, another count, an array in an array,
another default, another question before a Command. So most names stay and the bytes behind them do not, which is where a
comparison may cut one description by the sizes of the other. The file has each
description behind its length (u32). The wire builder is tests/codegen's, not the generator's.
MIT."""
import copy
from pathlib import Path
import random
import struct
import sys

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parent / 'codegen')]
import limits as wire  # noqa: E402
from names import golden  # noqa: E402

WHOLE = (2, 3, 4, 5, 6, 7, 8, 9)
SIZES = {1: 1, 2: 1, 3: 1, 4: 2, 5: 2, 6: 4, 7: 4, 8: 8, 9: 8, 10: 4, 11: 8}
NAMES = ['Off', 'On', 'Eco', 'Run', 'Fault', 'Hold', 'Trip', 'Idle', 'Test', 'Warm']


class Maker:
    """Types as trees: ('number', code), ('list', name, code, {code: name}), ('array', of, count),
    ('struct', name, [[member, type, limits seed]]). A named one is one type wherever it stands."""

    def __init__(self, seed):
        self.random = random.Random(seed)
        self.lists = {name: self.list_of(name) for name in ('Mode', 'State')}
        self.structs = {}
        for name in ('Part', 'Plan', 'Set'):
            self.structs[name] = self.struct_of(name)
        self.fields = [self.field(name) for name in 'ABCDEFGH'[:self.random.randint(2, 8)]]
        self.asks = [self.ask(), self.ask()]

    def ask(self):
        """Nothing, or the sentence after a Command's name, which may be empty."""
        return self.random.choice(((), ('',), ('Sure?',), ('It stops: 0\u00a0rpm.',)))

    def list_of(self, name):
        code = self.random.choice(WHOLE)
        low = -3 if code % 2 and self.random.random() < .6 else 0
        codes = sorted(self.random.sample(range(low, low + 14), self.random.randint(1, 10)))
        return [name, code, dict(zip(codes, self.random.sample(NAMES, len(codes))))]

    def struct_of(self, name):
        return [name, [self.member(member) for member in self.random.sample('abcdefghijkl', self.random.randint(1, 12))]]

    def member(self, name):
        return [name, self.type(), self.random.random()]

    def field(self, name):
        return [name, self.type(), self.random.choice((1, 3)), self.random.random()]

    def type(self, depth=0):
        kind = self.any_type(depth)
        return kind if self.size(kind) <= 600 else ('number', 6)

    def any_type(self, depth):
        kind = self.random.random()
        if kind < .3:
            return ('number', self.random.choice(list(SIZES)))
        if kind < .5:
            return ('list', self.random.choice(list(self.lists)))
        if kind < .75 and self.structs:
            return ('struct', self.random.choice(list(self.structs)))
        return ('array', self.type(depth + 1), self.random.choice((1, 2, 3, 9, 20))) if depth < 3 else ('number', 10)

    def change(self):
        """One or a few things, the names mostly kept."""
        for _ in range(self.random.randint(1, 4)):
            what = self.random.randrange(10)
            if what == 0:
                chosen = self.random.choice(list(self.lists.values()))
                codes = [code for code in WHOLE if min(chosen[2]) >= 0 or code % 2]
                chosen[1] = self.random.choice(codes)
            elif what == 1:
                self.lists['Mode'] = self.list_of('Mode')
            elif what in (2, 3, 4):
                # Nothing refers to a later struct, so no type can come to hold itself.
                names = list(self.structs)
                at = self.random.randrange(len(names))
                members = self.structs[names[at]][1]
                later, self.structs = self.structs, {name: self.structs[name] for name in names[:at]}
                spot = self.random.randrange(len(members))
                if what == 2 and len(members) > 1:
                    del members[spot]
                elif what == 3:
                    free = [name for name in 'mnopqr' if name not in {member[0] for member in members}]
                    members.insert(spot, self.member(free[0]))
                else:
                    members[spot][1] = self.type()
                    self.random.shuffle(members) if self.random.random() < .3 else None
                self.structs = later
            elif what == 5:
                self.random.choice(self.fields)[1] = self.type()
            elif what == 6:
                self.random.choice(self.fields)[3] = self.random.random()
            elif what == 7:
                # One goes to another place, in a struct or among the Fields.
                row = self.random.choice([*(members for _, members in self.structs.values()), self.fields])
                row.insert(self.random.randrange(len(row)), row.pop(self.random.randrange(len(row))))
            elif what == 8:
                field = self.random.choice(self.fields)
                field[2] = 4 - field[2]
            else:
                self.asks[self.random.randrange(2)] = self.ask()

    def small(self):
        """A few changes of a struct may make what holds it too large for a description."""
        return all(self.size(kind) <= 20000 for kind in
                   (*(field[1] for field in self.fields), *(('struct', name) for name in self.structs)))

    # The bytes.

    def pack(self):
        self.records, self.known = [], {}
        rows = [(self.number(kind), name, access, self.items(kind, seed)) for name, kind, access, seed in self.fields]
        first = [self.number(('struct', name)) for name in list(self.structs)[:2]]
        return wire.tree(self.records, [('g', 0, rows, [(first[0], 'Go', *self.asks[0])],
                                         [(0, first[1], 'Ask', *self.asks[1])])], True)

    def number(self, kind):
        """The type id, its record made the first time."""
        if kind[0] == 'number':
            return kind[1]
        key = repr(kind)
        if key not in self.known:
            if kind[0] == 'list':
                name, code, entries = self.lists[kind[1]]
                make = lambda at: golden.enum_type(at, code, SIZES[code], [
                    (entry & ((1 << 8 * SIZES[code]) - 1), text) for entry, text in entries.items()], name=name)
            elif kind[0] == 'array':
                of = self.number(kind[1])
                make = lambda at: golden.type_record(at, 4, self.size(kind), golden.u32(of, kind[2]))
            else:
                name, members = self.structs[kind[1]]
                rows = [(self.number(of), member, self.items(of, seed, True)) for member, of, seed in members]
                make = lambda at: wire.struct_type(at, self.size(kind), rows, name, True)
            self.known[key] = 12 + len(self.records)
            self.records.append(make(self.known[key]))
        return self.known[key]

    def size(self, kind):
        if kind[0] == 'number':
            return SIZES[kind[1]]
        if kind[0] == 'list':
            return SIZES[self.lists[kind[1]][1]]
        if kind[0] == 'array':
            return kind[2] * self.size(kind[1])
        return sum(self.size(of) for _, of, _ in self.structs[kind[1]][1])

    def value(self, kind, of):
        """A value's bytes. Mostly small and alike, so that two texts often read the same."""
        if kind[0] == 'number':
            code = kind[1]
            if code == 1:
                return bytes((of.random() < .2,))
            odd = of.random() < .04
            return wire.pack(code, of.choice((-0.0, float('nan'), 2.5, -1.0)) if odd and code > 9 else int(odd))
        if kind[0] == 'list':
            _, code, entries = self.lists[kind[1]]
            return wire.pack(code, sorted(entries)[-1 if of.random() < .1 else 0])
        if kind[0] == 'array':
            return b''.join(self.value(kind[1], of) for _ in range(kind[2]))
        return b''.join(self.value(inner, of) for _, inner, _ in self.structs[kind[1]][1])

    def items(self, kind, seed, member=False):
        """What is declared for a value; the same seed and type declare the same."""
        of = random.Random(seed)
        code = kind[1] if kind[0] == 'number' else kind[1][1] if kind[0] == 'array' and kind[1][0] == 'number' else 1
        declared = {}
        if code != 1:
            if of.random() < .3:
                declared[wire.RANGE] = wire.pack(code, *sorted(of.sample((0, 1, 2, 3), 2)))
            if of.random() < .3:
                declared[wire.UNIT] = golden.text(of.choice(('V', 'mV', '\u00b0C')))
            if of.random() < .3:
                declared[wire.STEP] = wire.pack(code, of.choice((1, 2)))
            if code > 9 and of.random() < .4:
                declared[wire.DECIMALS] = bytes([of.randrange(4)])
        if (wire.RANGE not in declared and of.random() < .7 and (member or kind[0] != 'struct')
                and self.size(kind) <= 1500):
            declared[wire.DEFAULT] = self.value(kind, of)
        return declared


def pairs(count, seed):
    for number in range(count):
        first = Maker(f'{seed}/{number}')
        second = copy.deepcopy(first)
        second.change()
        yield first.pack(), (second if second.small() else first).pack()


def write(file, made):
    with open(file, 'wb') as out:
        for pair in made:
            for description in pair:
                out.write(struct.pack('<I', len(description)) + description)


if __name__ == '__main__':
    write(sys.argv[3], pairs(int(sys.argv[1]), sys.argv[2]))

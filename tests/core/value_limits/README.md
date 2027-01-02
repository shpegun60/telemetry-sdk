# Value limits: ranges, units, defaults, steps and decimals, and a question before a Command

[`run.py`](run.py) holds [Value limits](../../../doc/user/ValueLimits.md) and the
[WireV3 contract](../../../doc/WireV3.md#value-limits-range-unit-default-and-step), and with them what is
[asked before a Command](../../../doc/user/Commands.md#ask-before-it-runs), to
what the producer writes and what the three decoders read. No board is used.

- [`Producer.cpp`](Producer.cpp), built and run: a Model whose structs write
  limits in `TypeReflection<T>::limits` (numbers of every width, a `u64` up to
  its largest value, an `s64` from its smallest, a float array, a unit beyond
  ASCII, `defaults()` and `defaults("trim")`, a nested struct, a Command's
  request struct, a step on an integer and on a float array, decimals of a float array and a
  `double`) and whose
  Fields take `range()`, `unit()`, `defaultValue()`, `step()` and `decimals()` (a float,
  an array, an enum, a `bool`, a `u64`, a read-only variable; decimals beside the others and alone), and
  whose Commands and Service ask with a sentence, without one and not at all. `RuntimeSchema::limits()` must read back every one by path -
  members, elements (the element's part of the default), nested members - and
  refuse a path that names nothing. A Service's reply is read by its type,
  `limits(responseTypeId, member)`: a member, an element, a member inside an
  element, and the names the reply does not have. The same Model without limits must have
  another fingerprint. Built again with `TELEMETRY_VALUE_LIMITS=0` the
  descriptor must be byte for byte the Model's without limits, and the questions must still be there. Read
  piece by piece, in pieces of every size up to 39 bytes, and made at run time it is the packed one. It writes the
  descriptor and its reading of 27 paths, of 6 values of the reply and of 4 questions.
- The Python parser and [`Check.mjs`](Check.mjs) (the JS decoder) must read
  the same range, unit, default, step and decimals for every path and reply value, and the same questions.
- From those bytes `run.py` writes 58 damaged or varied descriptors - each attribute
  area replaced, the record, the header and the fingerprint made consistent
  again, so that the refusal is the limits' own: bounds reversed, NaN or
  infinite; a unit empty, too long, with a control character or not UTF-8;
  a default outside its range, a `bool` default 2, an unknown enum code; an
  item too short or too long; a range on a `bool`, a unit on an enum, a
  default on a struct Field; a step zero, negative, NaN, infinite, cut
  short, on a `bool` Field or on a `bool` member; a member bitmap empty, with a bit past the last
  member, selecting a `bool` for a range, or with bytes left over; a struct
  default outside its range; limits on an Enum or Array type and on a
  Command; an attribute of no byte; ten decimals, decimals cut short, too long or on what is no float; a sentence of 121 bytes, with a
  line end or not UTF-8, and one on a Field or a type. C++, JS and Python must refuse every one, and accept the
  variants with a later advisory and an application tag, reading the same
  limits, and a sentence of 120 bytes and of none.
- [`released_readers.py`](released_readers.py), with `--released v1.0.0 v1.7.0`: the C++, the Python and the JS reader of each of those
  releases, taken out of git, read the same descriptor and must find in it what this SDK finds, but for the decimals and
  the questions, which they do not know. It needs the history and the tags, and CI runs it once, with the oldest and the newest release.
- [`Negative.cpp`](Negative.cpp), compiled: `CASE=0` holds the accepted forms
  and must build, with `-Wconversion` too, as a firmware may; each of 39 refused
  cases must fail with its own message - a
  misspelt member, a range on a `bool`, a unit on an enum, a bound that does
  not fit, low above high, a unit too long or with a control character, a
  default outside its range, a limit written twice, and the Field options on
  a `bool`, a struct, out of range or reversed, a default written before the
  range it is outside of, also where only the last element of an array is, a
  step of zero and a step on a `bool`; an enum default that is no entry of its dictionary (in a struct, in
  an array inside a struct, and as a Field option); a 64-bit bound of exactly
  2^63 or 2^64; a step of 2^63; decimals of an integer, ten, fewer than none, written twice or of no member; a sentence of 121
  bytes, with a line end or not UTF-8; and a `std::array` of a Field with decimals and one without, whose message must name the
  difference. Built with `TELEMETRY_VALUE_LIMITS=0`,
  `Producer.cpp` also holds a Field with options to the size of the same Field
  without them. The group-tree suite holds the path indices that overflow
  `std::size_t` (host and ARM).

- [`Kept.cpp`](Kept.cpp), compiled: a Field keeps the bytes of its options once, in the size written
  there; whatever options it has it is of one type, so that Fields with other options stand in one array or come
  from one function, and only `decimals()` makes it another, with six bytes more; a Command that does not ask keeps
  nothing for it; and the bytes are the same in whatever order the options are written, or written again.
  A struct without initialisers that gives its defaults as `initial` has the same bytes as one that has them.
- [`random_models.py`](random_models.py): sixty random Models, compiled - trees of groups with numbers of every
  width, `bool`, enums, arrays, nested arrays and structs with limits of their members, on variables, read-only
  and as `setting()`, with the options in any order and some written twice, and Commands and Services that ask or do not. Every attribute area of their
  descriptors has to be what an encoder in Python makes of the same choices. On its own it takes `--models`
  and `--seed`.

## The same descriptors as before

[`same_descriptors.py`](same_descriptors.py) is for a change of how the library makes or keeps a description. It
marks the Models at namespace scope in a copy of `examples/` and `tests/`, compiles them with this library and with
that of another revision, and compares every byte, with random Models beside them. It lists what it could not reach,
and a Model with options that it did not reach is an error. It is not part of CI, since a wanted change of a
description would fail it.

```sh
python3 tests/core/value_limits/same_descriptors.py --base origin/main --build-dir /tmp/same --random 400 \
  --include /path/to/Qt/include --include /path/to/Qt/include/QtCore --include /path/to/Qt/include/QtNetwork \
  --include /path/to/cobs/src
```

## What the options cost

[`cost.py`](cost.py) measures what [FlashCost](../../../doc/FlashCost.md) says: it links a `DeviceServer` for a Cortex-M7 with a plain
Field, with one and with twenty more, plain and with each option, and the same with Commands, and tells from the images' symbols what each Field takes and
what is paid once. It checks nothing and is not part of CI.

```sh
python3 tests/core/value_limits/cost.py --cxx arm-none-eabi-g++ --build-dir /tmp/option-cost
```

`--types` and `--options` take a part of it; `--lto`, `--optimization=-O2`, `--served streamed` (a `Descriptor` read piece by piece) and
`--define TELEMETRY_VALUE_LIMITS=0` measure other builds; `summary.json` has every image.

## The check

```sh
python3 tests/core/value_limits/run.py --cxx g++ --build-dir /tmp/value-limits
python3 tests/core/value_limits/run.py --cxx clang++-18 --sanitize --build-dir /tmp/value-limits-san
python3 tests/core/value_limits/run.py --released v1.0.0 v1.7.0 --build-dir /tmp/value-limits-released
```

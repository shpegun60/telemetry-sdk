# Value limits: ranges, units, defaults and steps

[`run.py`](run.py) holds [Value limits](../../../doc/user/ValueLimits.md) and the
[WireV3 contract](../../../doc/WireV3.md#value-limits-range-unit-default-and-step) to
what the producer writes and what the three decoders read. No board is used.

- [`Producer.cpp`](Producer.cpp), built and run: a Model whose structs write
  limits in `TypeReflection<T>::limits` (numbers of every width, a `u64` up to
  its largest value, an `s64` from its smallest, a float array, a unit beyond
  ASCII, `defaults()` and `defaults("trim")`, a nested struct, a Command's
  request struct, a step on an integer and on a float array) and whose
  Fields take `range()`, `unit()`, `defaultValue()` and `step()` (a float,
  an array, an enum, a `bool`, a `u64`, a read-only variable). `RuntimeSchema::limits()` must read back every one by path -
  members, elements (the element's part of the default), nested members - and
  refuse a path that names nothing. A Service's reply is read by its type,
  `limits(responseTypeId, member)`: a member, an element, a member inside an
  element, and the names the reply does not have. The same Model without limits must have
  another fingerprint. Built again with `TELEMETRY_VALUE_LIMITS=0` the
  descriptor must be byte for byte the Model's without limits. It writes the
  descriptor and its reading of 24 paths and of 6 values of the reply.
- The Python parser and [`Check.mjs`](Check.mjs) (the JS decoder) must read
  the same range, unit, default and step for every path and reply value.
- From those bytes `run.py` writes 32 damaged or varied descriptors - each attribute
  area replaced, the record, the header and the fingerprint made consistent
  again, so that the refusal is the limits' own: bounds reversed, NaN or
  infinite; a unit empty, too long, with a control character or not UTF-8;
  a default outside its range, a `bool` default 2, an unknown enum code; an
  item too short or too long; a range on a `bool`, a unit on an enum, a
  default on a struct Field; a step zero, negative, NaN, infinite, cut
  short, on a `bool` Field or on a `bool` member; a member bitmap empty, with a bit past the last
  member, selecting a `bool` for a range, or with bytes left over; a struct
  default outside its range; limits on an Enum or Array type and on a
  Command. C++, JS and Python must refuse every one, and accept the two
  variants with a later advisory and an application tag, reading the same
  limits.
- [`Negative.cpp`](Negative.cpp), compiled: `CASE=0` holds the accepted forms
  and must build; each of 25 refused cases must fail with its own message - a
  misspelt member, a range on a `bool`, a unit on an enum, a bound that does
  not fit, low above high, a unit too long or with a control character, a
  default outside its range, a limit written twice, and the Field options on
  a `bool`, a struct, out of range or reversed, a step of zero and a step on
  a `bool`; an enum default that is no entry of its dictionary (in a struct, in
  an array inside a struct, and as a Field option); a 64-bit bound of exactly
  2^63 or 2^64; and a step of 2^63. Built with `TELEMETRY_VALUE_LIMITS=0`,
  `Producer.cpp` also holds a Field with options to the size of the same Field
  without them. The group-tree suite holds the path indices that overflow
  `std::size_t` (host and ARM).

## What the options cost

[`cost.py`](cost.py) measures what [FlashCost](../../../doc/FlashCost.md) says: it links a `DeviceServer` for a Cortex-M7 with a plain
Field, with one and with twenty more, plain and with each option, and tells from the images' symbols what each Field takes and
what is paid once. It checks nothing and is not part of CI.

```sh
python3 tests/core/value_limits/cost.py --cxx arm-none-eabi-g++ --build-dir /tmp/option-cost
```

`--lto`, `--optimization=-O2`, `--served streamed` (a `Descriptor` read piece by piece) and
`--define TELEMETRY_VALUE_LIMITS=0` measure other builds; `summary.json` has every image.

## The check

```sh
python3 tests/core/value_limits/run.py --cxx g++ --build-dir /tmp/value-limits
python3 tests/core/value_limits/run.py --cxx clang++-18 --sanitize --build-dir /tmp/value-limits-san
```

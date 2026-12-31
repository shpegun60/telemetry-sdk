# What a Field and its options cost in flash

[Value limits](user/ValueLimits.md) · [Fields bound to variables](user/FieldsBoundToVariables.md) ·
[how it is measured](../tests/core/value_limits/README.md#what-the-options-cost)

For whoever writes firmware and has little flash left. All figures are bytes of flash on a Cortex-M7, measured in the
linked image with STM32CubeIDE's GCC 14.3.1 at `-Os`, 31 December 2026.

- **A Field on a variable costs 79 bytes**, whatever its type: its row, its record in the description and its name, here of
  three letters; each letter more is two bytes.
- **The first of `unit()`, `range()`, `defaultValue()` and `step()` on a number costs about 125 bytes, every further one
  only 9 to 13**, for what the description says.
- **On an array the first one costs about 120 bytes and twice the array**: 630 on a `float[64]`, for every such Field.
- **Written for a struct's members they cost 24 to 40 bytes, once for the type**, and nothing for each Field of it.
- **`check()` and `onWrite()` cost 4 bytes a Field**, and their code once.

## The table

"Each" is what every Field takes, "once" what the first one takes beside it. The rows after the first are what the option
adds to that Field.

| | `float`: each | once | `float[64]`: each | once | struct of four numbers: each | once |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `ts::field("Name", variable)` | 79 | 0 | 79 | 0 | 79 | 0 |
| `.unit("V")` | 126 | 0 | 630 | 0 | 0 | 28 |
| `.range(0, 10)` | 129 | 0 | 633 | 0 | 0 | 40 |
| `.defaultValue(...)` | 125 | 0 | 881 | 0 | 0 | 24 |
| `.step(0.5f)` | 125 | 0 | 629 | 0 | 0 | 24 |
| all four | 157 | 0 | 913 | 0 | 0 | 108 |
| `.check(&check)` | 4 | 80 | 4 | 168 | 4 | 88 |
| `.onWrite(&applied)` | 4 | 40 | 4 | 120 | 4 | 56 |
| `setting<0, 10>`, one range for all | 129 | 47 | 633 | 175 | - | - |
| `setting<...>`, each its own range | 175 | 0 | 874 | 0 | - | - |

- A struct has the first four through its type, `TypeReflection<T>::limits`, here for all four of its members.
- The code of `check` and `onWrite` themselves is yours and comes on top.
- "Once" is once for a type of value in a group; groups with the same kinds of Fields share it too. Where it is 0 to 3 bytes the
  table says 0.

## Where the bytes are

An option leaves bytes in two places:

- **In the description**, which is what the client reads: 5 bytes and the value for each. A unit is 9 and its text, a
  range 5 and two numbers, a step 5 and one, a default 5 and the value, so 261 for a `float[64]`.
- **In the Model**, beside the Field's name and its variable. There every option has its place as soon as one is written:
  the two bounds, the step, the unit, a default and a prepared piece of the description with room for all four and a unit of
  32 bytes. For a `float` that is 116 bytes, of which `.unit("V")` uses 18. An array has room for its default twice, once as it is
  and once prepared. The device never reads them at run time when a `DeviceServer` serves it: the description is a table of
  its own by then.

| Type of the Field | In the Model, with one option or all |
| --- | ---: |
| `bool`, an enum of a byte, `std::uint8_t` | 108 |
| 16 bits | 112 |
| 32 bits, `float` | 116 |
| 64 bits, `double` | 148 |
| `std::array<float, 4>` | 140 |
| `std::array<float, 16>` | 236 |
| `std::array<float, 64>` | 620 |

What is made anew as code: reading and writing a value, for each type; a check of a range, for each pair of bounds, 46 bytes for a
`float` and 242 for a `float[64]`; a `check()` or `onWrite()`, for each type.

## When flash is short

1. **Put an array with limits into a struct.** `struct Samples { std::array<float, 64> values; };` with
   `telemetry::unit("values", "V")` in its `TypeReflection` takes 12 bytes once, where `.unit("V")` on the array takes 630 for
   each Field. The struct itself takes about 110 bytes, once too. A client finds the values under the Field's name and the
   member's, `Spectrum.values` for `ts::field("Spectrum", samples)`: a change for it. The same goes for a row of
   numbers with the same limits: one struct says them once.

   **A range there is only shown.** An array that was a `setting()` needs a `.check()` of its own on the struct's Field, or the
   device stores 50 and NaN and answers `Applied`. With it a Field takes 4 bytes, and the code of the check is there once.
2. **Say everything of a Field that has one option.** The second to the fourth cost only what the description says.
3. **Give settings the same range where it does not matter.** `setting<0, 100>` ten times shares its check; ten ranges are
   ten checks.
4. **`TELEMETRY_VALUE_LIMITS` 0** in `telemetry_config.hpp` leaves the four out of the image and of the description, without a
   change of the Model. `setting()` still refuses what is outside its range. It is another description for a client.

Of a whole device: the [bench device](../examples/nucleo_h7s3l8/bench/README.md) of the NUCLEO example takes 62,338 bytes. With the
switch at 0 it takes 6,456 less: 697 of the description and 5,732 of the Model. These figures are of its own build, as its page
says, once as it is and once with the switch in its `telemetry_config.hpp`; the tables above are what `cost.py` prints.

## How sure the figures are

- Link-time optimization, `-O2` and Ubuntu's GCC 13.2 give the same data to the byte. Their code differs from the table's by
  up to 50 bytes, 13.2's by up to 110.
- A device that serves its description with a [`DescriptorFile` over a `Descriptor`](user/DescriptorAndValues.md), made piece by piece as it is
  read, keeps no packed table. There a plain Field takes 64 bytes; an option on a `float` 124 whatever it is, and all four
  together 124 as well; on a `float[64]` 628.
- Measured with Fields on variables. One with a getter and a setter has code of its own for each, as every pair is another
  function; its options cost the same.
- Nothing was run and no time was measured: `unit()`, `range()`, `defaultValue()` and `step()` do nothing on the device.

To measure again, or your own compiler: [`cost.py`](../tests/core/value_limits/README.md#what-the-options-cost).

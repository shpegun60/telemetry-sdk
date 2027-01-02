# What a Field and its options cost in flash

[Value limits](user/ValueLimits.md) · [Fields bound to variables](user/FieldsBoundToVariables.md) ·
[how it is measured](../tests/core/value_limits/README.md#what-the-options-cost)

For whoever writes firmware and has little flash left. All figures are bytes of flash on a Cortex-M7, measured in the
linked image with STM32CubeIDE's GCC 14.3.1 at `-Os`, 31 December 2026, those of `decimals()` and `ask()` on 2 January 2027.

- **A Field on a variable costs 79 bytes**, whatever its type: its row, its record in the description and its name, here of
  three letters; each letter more is two bytes.
- **The first of `unit()`, `range()`, `defaultValue()` and `step()` on a number costs about 85 bytes, every further one
  only 9 to 13**, for what the description says.
- **`decimals()` beside one of them costs 10 bytes**, and as the only option 86, like the others. A Field without it pays nothing for it.
- **A question before a Command costs its sentence twice and 7 bytes**, 83 for one of 38 letters, and 9 without a sentence. A Command that does not
  ask pays nothing.
- **On an array the first one costs about 80 bytes and the array once more**: 338 on a `float[64]`, for every such Field.
- **A default of a `bool` or an enum costs 14 bytes.**
- **Written for a struct's members they cost 24 to 40 bytes, once for the type**, and nothing for each Field of it.
- **`check()` and `onWrite()` cost 4 bytes a Field**, and their code once.

## The table

"Each" is what every Field takes, "once" what the first one takes beside it. The rows after the first are what the option
adds to that Field.

| | `float`: each | once | `float[64]`: each | once | struct of four numbers: each | once |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| `ts::field("Name", variable)` | 79 | 0 | 79 | 0 | 79 | 0 |
| `.unit("V")` | 86 | 0 | 338 | 0 | 0 | 28 |
| `.range(0, 10)` | 89 | 0 | 341 | 0 | 0 | 40 |
| `.defaultValue(...)` | 85 | 0 | 589 | 0 | 0 | 24 |
| `.step(0.5f)` | 85 | 0 | 337 | 0 | 0 | 24 |
| all four | 117 | 0 | 621 | 0 | 0 | 108 |
| `.decimals(1)` | 86 | 0 | 338 | 0 | 0 | 8, of three members |
| `.unit("V").decimals(1)` | 96 | 0 | 348 | 0 | - | - |
| `.check(&check)` | 4 | 80 | 4 | 168 | 4 | 88 |
| `.onWrite(&applied)` | 4 | 40 | 4 | 120 | 4 | 56 |
| `setting<0, 10>`, one range for all | 89 | 47 | 341 | 175 | - | - |
| `setting<...>`, each its own range | 135 | 0 | 582 | 0 | - | - |

- A struct has the first four and `decimals` through its type, `TypeReflection<T>::limits`, here for all four of its members.
- The code of `check` and `onWrite` themselves is yours and comes on top.
- "Once" is once for a type of value in a group; groups with the same kinds of Fields share it too. Where it is 0 to 3 bytes the
  table says 0.

## A Command

| | each | once |
| --- | ---: | ---: |
| `ts::command<&run>("Run")`, a name of three letters | 75 | 0 |
| `.ask("All settings go back to the factory's.")`, 38 bytes | 83 | 0 |
| `.ask()` | 9 | 0 |

- 16 of the 75 are code, a call of the function; the function itself is yours and comes on top. Measured with Commands; a Service
  keeps its question in the same way.
- The sentence stands in the Model and in the description, so each byte of it is two of flash.
- [`TELEMETRY_VALUE_LIMITS`](#when-flash-is-short) 0 leaves the questions in.

## Where the bytes are

An option leaves bytes in two places:

- **In the description**, which is what the client reads: 5 bytes and the value for each. A unit is 9 and its text, a
  range 5 and two numbers, a step 5 and one, a default 5 and the value, so 261 for a `float[64]`, decimals 6.
- **In the Model**, beside the Field's name and its variable: the same bytes again, prepared for the description, with room for
  all four options and a unit of 32 bytes as soon as one is written, and for decimals only where they are. For a `float` that is 76 bytes, of which `.unit("V")` uses
  10. An array has room for a default whether it has one or not. The device never reads them at run time when a
  `DeviceServer` serves it: the description is a table of its own by then.

| Type of the Field | In the Model, with one option or all |
| --- | ---: |
| `bool`, an enum of a byte | 8 |
| `std::uint8_t`, `std::int8_t` | 64 |
| 16 bits | 68 |
| 32 bits, `float` | 76 |
| 64 bits, `double` | 92 |
| `std::array<float, 4>` | 88 |
| `std::array<float, 16>` | 136 |
| `std::array<float, 64>` | 328 |

What is made anew as code: reading and writing a value, for each type; a check of a range, for each pair of bounds, 46 bytes for a
`float` and 242 for a `float[64]`; a `check()` or `onWrite()`, for each type.

## When flash is short

1. **Put an array with limits into a struct.** `struct Samples { std::array<float, 64> values; };` with
   `telemetry::unit("values", "V")` in its `TypeReflection` takes 12 bytes once, where `.unit("V")` on the array takes 338 for
   each Field. The struct itself takes about 110 bytes, once too. A client finds the values under the Field's name and the
   member's, `Spectrum.values` for `ts::field("Spectrum", samples)`: a change for it. The same goes for a row of
   numbers with the same limits: one struct says them once.

   **A range there is only shown.** An array that was a `setting()` needs a `.check()` of its own on the struct's Field, or the
   device stores 50 and NaN and answers `Applied`. With it a Field takes 4 bytes, and the code of the check is there once.
2. **Say everything of a Field that has one option.** The second to the fourth cost only what the description says.
3. **Give settings the same range where it does not matter.** `setting<0, 100>` ten times shares its check; ten ranges are
   ten checks.
4. **`TELEMETRY_VALUE_LIMITS` 0** in `telemetry_config.hpp` leaves the four and the decimals out of the image and of the description, without a
   change of the Model. What is asked before a Command stays: it is no limit of a value. `setting()` still refuses what is outside its range. It is another description for a client.

Of a whole device: the [bench device](https://github.com/shpegun60/telemetry-sdk/blob/v1.6.0/examples/nucleo_h7s3l8/bench/README.md)
of SDK 1.6.0's NUCLEO example, the [showcase](../examples/nucleo_h7s3l8/showcase/README.md) of today, takes 59,802 bytes. With the
switch at 0 it takes 3,920 less: 697 of the description and 3,224 of the Model. These figures are of its own build, as its page
says, once as it is and once with the switch in its `telemetry_config.hpp`; the tables above are what `cost.py` prints.

## Before and after

Up to 1.5.0 a Field kept its options twice, as numbers and as the prepared bytes. The same firmware, built again:

| | 1.5.0 | 1.6.0 |
| --- | ---: | ---: |
| a `float` with one option, each | 126 | 86 |
| a `float[64]` with one option, each | 630 | 338 |
| a `bool` with a default, each | 114 | 14 |
| the NUCLEO's [my_device](../examples/nucleo_h7s3l8/my_device/README.md) | 39,256 | 39,168 |
| the NUCLEO's [bench device](https://github.com/shpegun60/telemetry-sdk/blob/v1.6.0/examples/nucleo_h7s3l8/bench/README.md), as it was then | 62,354 | 59,802 |

For a `constexpr` Model keeping them once changes no instruction of an image and none of its RAM, compared image by image, so a
request takes the time it took. One that the device builds at its start, because a bound or a text comes from a function,
takes a few hundred bytes more code for that, and less stack. The description is the same to the byte: a client sees the
same device.

## What could still be saved

All four were tried on prototypes and none is built in.

**Only with a break of what compiles.** The two larger ones make a Field's type say which options it has. Then Fields with
other options are of other types: a function that returns one or the other, or an array of both, compiles today and would
not. The bytes on the wire stay as they are. Whether that is worth a break is a question for the protocol review (PR-1).

- **Room for the written options alone:** `.unit("V")` on a `float` would take 54 bytes and not 86, `.range(0, 10)` 29 and
  not 89, the bench device 2,184 less. The price: no two Fields with different options stand together.
- **Room for an array's default only where one is written**, which is a part of the first: the bench device 1,568 less. The
  price: only Fields on arrays, one with a default and one without, no longer stand together.

**Without one,** as far as the prototypes show:

- **The bounds of a `setting()` as numbers** beside the variable and not in its type: one check would serve every range.
  Settings with ranges of their own, 97 bytes each and not 135, on a `float[64]` 349 and not 582; settings that share a range
  8 more.
- **Reading and writing shared by all groups.** Two groups have a copy each when their Fields differ in kind or number. The bench
  device, built without link-time optimization, would be 232 bytes smaller; with it, 32.

## How sure the figures are

- Link-time optimization, `-O2` and Ubuntu's GCC 13.2 give the same data to the byte. Their code differs from the table's by
  up to 50 bytes, 13.2's by up to 110.
- A device that serves its description with a [`DescriptorFile` over a `Descriptor`](user/DescriptorAndValues.md), made piece by piece as it is
  read, keeps no packed table. There a plain Field takes 64 bytes; an option on a `float` 84 whatever it is, and all four
  together 84 as well, with decimals 88; on a `float[64]` 336. A Command takes 64, and 60 more for asking with those 38 bytes,
  which stand there once.
- That a device which uses neither `decimals()` nor `ask()` pays nothing was seen on whole images, built with the library before them and with
  this one: twenty plain Fields, twenty with all four options, and twenty Commands. Where the description is packed they are the same byte for
  byte, where it is made as it is read 64 bytes smaller.
- Measured with Fields on variables. One with a getter and a setter has code of its own for each, as every pair is another
  function; its options cost the same.
- Nothing was run on a board, and no time was measured there. `unit()`, `range()`, `defaultValue()` and `step()` do nothing on
  the device.

To measure again, or your own compiler: [`cost.py`](../tests/core/value_limits/README.md#what-the-options-cost).

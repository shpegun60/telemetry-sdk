# Value limits: ranges, units, defaults and steps

[Fields](Fields.md) · [Fields bound to variables](FieldsBoundToVariables.md) ·
[WireV3: value limits](../WireV3.md#value-limits-range-unit-default-and-step) ·
[the check](../../tests/core/value_limits/README.md)

A device can say, in its descriptor, which values a Field or a member
accepts, in which unit, what its default is, by how much an editor
steps it and how many decimals to show of it. A client then shows "Enter a number from 100 to 10000", puts "Hz"
beside the value, offers Reset to default and moves the value by its step on
the arrow keys - before anything is sent. The limits are **advisory metadata
for clients**. Nothing on the device checks a value against them: a Field
refuses a value only where its own code does - a setter, or `.check()` on a
Field bound to a variable. A Field bound to a variable with a `range()` and
no `.check()` stores a value outside the range and answers `Applied`.

They cost flash, on an array more than one expects: [what a Field's options cost](../FlashCost.md).

Nothing is invented. A limit exists only where it is written; with
`TELEMETRY_VALUE_LIMITS` set to 0 in the project's `telemetry_config.hpp`
none reaches the image, and the descriptor is that of the same model
without them. What a person is [asked before a Command](Commands.md#ask-before-it-runs) is
no limit of a value: it stays, whatever the switch is. The Field options (`range()`, `unit()`, `step()`,
`decimals()`, `defaultValue()`) still run their checks then and keep nothing, so a project
keeps one source for both builds and the Model is the size of the same Model
without options. One check is not made with the switch at 0: a default against
a range written in another option, since the range is not kept to compare
with. A build with the switch at 1 makes it.

## A struct's members

Write the limits once, beside the struct, in the branch file:

```cpp
namespace adc {
enum class Mode : std::uint8_t { Idle, Run };
struct Config {
	std::uint32_t rateHz = 1000;
	Mode mode = Mode::Run;
	std::array<float, 4> gains{1, 1, 1, 1};
};
} // namespace adc

template<>
struct telemetry::reflection::TypeReflection<adc::Config> {
	static constexpr auto limits = telemetry::memberLimits(
	    telemetry::range("rateHz", 100, 10000), telemetry::unit("rateHz", "Hz"),
	    telemetry::step("rateHz", 100),
	    telemetry::range("gains", 0.0, 10.0), telemetry::unit("gains", "V/V"),
	    telemetry::step("gains", 0.5), telemetry::decimals("gains", 1), telemetry::defaults());
};
```

- `range(member, low, high)` - both bounds included. The member is a number
  (any integer or floating type, not `bool`) or a `std::array` of numbers,
  whose every element the range covers. Each bound must be exactly a value
  of the member's type: `range("level", 0, 300)` on a `std::uint8_t` is a
  build error, and so is `low` above `high`.
- `unit(member, text)` - 1 to 32 bytes of UTF-8 without a control
  character, shown beside the value: `"Hz"`, `"°C"`, `"V/V"`.
- `step(member, value)` - the increment an editor moves the value by, on
  the same members as `range()`. It is exactly a value of the member's type
  and greater than zero; `step("rateHz", 0.5)` on a `std::uint32_t` is a
  build error. It is a convenience and no grid: a value between steps is
  still accepted, and the step need not divide the range.
- `decimals(member, count)` - how many digits behind the point are shown, 0 to 9, of a
  `float`, a `double` or a `std::array` of them; on anything else, an integer for one, it is a
  build error ([more](#how-many-decimals-to-show)).
- `defaults()` - the initialisers are the defaults: every member's value in
  `T{}`. `defaults("rateHz", "mode")` takes only the members named. Any
  member type has a default, structs and enums included; a default outside
  its member's range is a build error. So is an enum code that is no entry
  of that enum's dictionary, at any depth in arrays and structs
  (`enumDefaultNotInDictionary<E>`, naming the enum): a host refuses a
  descriptor whose default is not one of the dictionary's codes. A member
  value-initialised to "no fault" = 0 is that case: give it an initialiser
  that is an enumerator, or add the code to the dictionary
  (`telemetry::enumEntries`, or `enumCodes` for a named code outside the
  automatic scan range of -128..127).
- `initial`, beside `limits` and not inside it - for a struct that has no initialisers and
  cannot be given any, such as one of a vendor's header or of generated code:
  `static constexpr adc::Config initial{1000, adc::Mode::Run};`. `defaults()` then reads
  that instead of `T{}`. Each such struct that says `defaults()` needs its own: the values of
  a member that is one too come from the outer struct's `initial`, and are zeros without it,
  whatever the inner one's `initial` says. It
  [may still change](../ReleaseNotes.md#what-may-still-change).

Member names are checked against the struct's own: a misspelt name, a range
on a `bool` or an enum, a limit written twice, all fail the build with the
reason in the compiler's message (`limitNamesNoMember`, `limitOnNonNumber`,
`boundDoesNotFitType`, `rangeLowAboveHigh`, `unitNotValid`,
`stepNotPositive`, `decimalsNotValid`, `decimalsOnNonFloat`, `defaultOutsideRange`, `limitWrittenTwice`). The same specialisation may
also set the struct's type name (`name = typeName("...")`).

Every Field, Command or Service argument of that type carries these limits:
they belong to the type.

## A Field of its own

A Field of a number takes options, after any binding form:

```cpp
ts::field("Gain", gain).range(0, 10).unit("V/V").defaultValue(1).step(0.25).decimals(2)
ts::field<&getTrim, &setTrim>("Trim").range(-100, 100)
ts::field("Taps", taps).range(-512, 511).defaultValue(std::array<std::int16_t, 4>{1, 2, 3, 4})
ts::field("Mode", mode).defaultValue(adc::Mode::Run)
```

**`range()` only shows the limits; `setting()` also refuses.** A Field with
`.range(0, 10)` and nothing more takes 50, and NaN, when a client sends it, and
answers `Applied`: a variable stores it, a setter that returns nothing is called with
it. The range is what the client's editor offers, and another client need not ask.
For a number the device must keep within its range, write the range once, in
`setting<low, high>()`:

```cpp
ts::field("Gain", gain).range(0, 10)                // shown; the device stores any value
ts::setting<0, 10>("Gain", gain)                    // shown, and the device refuses the rest
ts::setting<100, 5000>("BlinkPeriod", blinkPeriodMs).unit("ms").defaultValue(500)
ts::setting<0.1f, 5.0f>("Level", level).onWrite(&levelChanged)
ts::setting<-512, 511>("Taps", taps)                // every element of the array

// Behind a getter and a setter, the range first as well:
ts::setting<0, 3000, &Motor::speed, &Motor::setSpeed>("Speed", motor)   // methods of a class
ts::setting<0, 100, &readLevel, &setLevel>("Level")                     // functions
ts::setting<0, 100>("Level", getter, setter)                            // lambdas, objects, slots
```

A write outside the range, NaN included, answers `InvalidValue`. The variable
stays as it was and `onWrite()` is not called; a setter is not called, so the class
stays as it was and need not know of the range. Inside the range a setter's own
answer counts: one that returns `WriteResult` may still refuse, one that returns
nothing is `Applied`. The range stands in front of the client's writes only; your own
code that calls `motor.setSpeed()` goes past it.

Both bounds belong to the range and are taken in the value's own type, so `0.1` for a
`float` is `0.1f`, for the client and for the device alike. `setting()` takes a number
or a `std::array` of numbers; a variable must be one that can be written, also as
`ts::guarded(variable, guard)`. A second `.range()` or a `.check()` after it does not
compile. The range stays in force with `TELEMETRY_VALUE_LIMITS` 0, where no client is
told of it. A fraction as a bound (`0.1f`) needs Clang 18 or newer; GCC and MSVC take
it.

Whatever else decides is code. A Field with a setter checks in the setter; a
Field bound to a variable takes a check
([a check before, a notification after](FieldsBoundToVariables.md#a-check-before-a-notification-after)):

```cpp
inline ts::WriteResult checkTrim(const float& value) noexcept
{
	if (motorRuns())
		return ts::WriteResult::Busy;
	return value >= -5.0f && value <= 5.0f ? ts::WriteResult::Applied : ts::WriteResult::InvalidValue;
}
ts::field("Trim", trim).range(-5.0f, 5.0f).unit("%").check(&checkTrim)
```

Here the range tells the client what to offer and the check keeps the device
honest; write both, with the same numbers.

`range()`, `unit()` and `step()` take a number or an array of numbers, `decimals()` a
`float`, a `double` or an array of them;
`defaultValue()` takes any Field that is not a struct (a struct Field's
defaults are its type's). A number default is converted exactly, like a
bound; an enum, a `bool` or an array is given as the Field's own type. An
enum default must be an entry of the enum's dictionary, as for a struct's.

The options are `constexpr` and every check in them is a build error when
the Model is constant-initialised (`inline constexpr`, `constinit`). A Model
that is not - built in a function or a class, or a static the compiler
initialises dynamically - runs them at start-up, and a limit written wrong
becomes `std::abort()` there instead of a build error. Declare the Model
`constexpr`.

## How many decimals to show

A `float` of 230.1 is 230.100006 when all of it is written. `.decimals(1)` says that one digit
behind the point is enough for a person:

```cpp
ts::field("Voltage", std::cref(voltage)).unit("V").decimals(1)      // 230.1 V
ts::field("Phases", std::cref(phases)).unit("A").decimals(2)        // every element
telemetry::decimals("gain", 0)                                      // a member, in its struct's limits
```

- **It is for the eye.** Nothing in the SDK rounds: the device sends the whole number, and a client reads, compares,
  judges against the range and records the whole number. Whoever draws it uses the count, and shows all of it where a person edits it or
  copies it.
- The count is of the digits behind the point, 0 to 9: 0 shows a whole number. It is not how exact the value is, and it scales nothing.
- It takes 10 bytes of flash beside a unit, and nothing in a device that does not use it ([figures](../FlashCost.md)). That is why it is the
  one option that makes the Field another type: **one `std::array` does not take a Field with `decimals()` and one without**, nor does a
  function return one or the other. The compiler then says that no such array can be made of two types, whose names end in `WithDecimals` and
  `WithoutDecimals`. Give all of them decimals, or none. In a `ts::group(...)` they stand side by side as any two Fields do.
- It [may still change](../ReleaseNotes.md#what-may-still-change).

## What a client reads

| | C++ | JS | Python |
| --- | --- | --- | --- |
| Reader | `schema.limits("adc/Config.rateHz")` | `valueLimits(model, "adc/Config.rateHz")` | `parse(data)`: `limits` on the struct type (by member index) and on the Field |
| By type | `schema.limits(service->responseTypeId, "voltage")` | `typeLimits(model, service.responseTypeId, "voltage")` | the same `limits` on the struct type |
| Range | `low`, `high`: the bounds' bytes, `number`: their scalar code | `range: {low, high}` (BigInt for 64-bit) | `'range': (low, high)` |
| Unit | `unit` | `unit` | `'unit'` |
| Default | `defaultValue`: its wire bytes; `type` decodes them | `defaultValue`, decoded | `'default'`, decoded |
| Step | `step`: its bytes, `number`: its scalar code; `hasStep()` | `step` (BigInt for 64-bit) | `'step'` |
| Decimals | `decimals`: 0 to 9, -1 when not said; `hasDecimals()` | `decimals` | `'decimals'` |

A program built for one device does not read them at run time: the
[generated SDK](../codegen/CodeGenerator.md) has them as constants,
`Config::rateHz_::range.high` in
[C++](../codegen/GeneratedCppApi.md#units-ranges-steps-and-defaults) and
`limits.adc.Config.rateHz.range.high` in
[JS/TS](../codegen/GeneratedTsJsApi.md#units-ranges-steps-and-defaults). To look at them,
`telemetry-codegen inspect descriptor.bin --table`
[prints a line for each value](../codegen/CodeGenerator.md#read-a-descriptor-inspect).

A path names a Field, a member or an element: `adc/Config.gains[2]` has the
range, unit, step and decimals of `gains` and the third of its defaults. A value without
limits reads as empty limits.

A Service has two values and one path: the path reads its request. Its reply is
read by type, since `TypeReflection<T>::limits` of the reply's struct travels
with that struct: the member or element is named without the dot that would
follow an endpoint (`voltage`, `phase[1].rms`). The same call reads any value
known only by its type. A type alone declares nothing - the limits belong to the
struct's member or to the Field - so an empty member gives empty limits.

A client or a tool made with SDK 1.7.0 or an older one does not know of decimals, nor of what is asked before a Command, and reads the rest as
before. **Generated C++ is made anew with the new generator:** of a device that has either, an older one makes a `TelemetryBindings.hpp`, and with
it a `RpcBindings.hpp`, that stops the build with an `#error` which names the tags `0x05` and `0x06`. All the other files it makes as before.

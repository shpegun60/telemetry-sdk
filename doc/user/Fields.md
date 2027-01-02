# Fields: values, reading and writing

[API Overview](APIOverview.md) · [Native reference](NativeApi.md) ·
[Native-only example](../../examples/user_guide/NativeOnly.cpp)

> **One form - a tree of groups, paths and handles.** In a Model of groups the
> same endpoint is declared inside `ts::group(...)` and called by its path:
> `ts::endpoint<model, "adc/Config">` and then `.read()` and `.write(value)`, a member as `ts::read<model, "adc/Config.rateHz">()`. The path is the same on the device, in Static C++, in TS/JS and in the Dynamic
> client: [one operation in four places](APIOverview.md#одна-операція-в-чотирьох-місцях).
> The flat form with catalog tables, the public `makeId` and typed access by ID
> are [gone](APIOverview.md#прибрано): runtime IDs are handled by `model.fields()`,
> `model.commands()` and `model.services()`, and the catalogs mean exactly those. The signatures,
> results and lifetime rules of Field, Command and Service themselves do not depend on the form of the Model.

A `Field` exposes one application value through a getter and, if needed, a
setter. It may be a voltage, a counter, a mode, an array of coefficients or a
whole settings struct. The type is defined by the C++ signature of the getter.
The setter accepts exactly that type and decides whether a new value can be
applied.

One Field may contain many struct members. Reflection describes their shape for
the codec and the descriptor; no separate getter or setter appears for each
member automatically. For an atomic application-level update of several settings
it is convenient to expose one struct and check all of it before writing.

This reference describes the current C++20 API. In the examples `ts` is the local
alias `namespace ts = telemetry;`. The common include is
[`<telemetry/Telemetry.hpp>`](../../lib/telemetry/Telemetry.hpp).
Names and bindings are part of the declaration. The range, unit and default are
described by options after the binding (below, [Value limits](ValueLimits.md)).
Persistence and synchronization are decided by the application.

A native FieldDefinition or a local `FieldTable` works without a Model or
Workspace; a catalog is needed only for global IDs. The public family headers are
[`<telemetry/field/FieldTable.hpp>`](../../lib/telemetry/field/FieldTable.hpp) and
[`<telemetry/field/FieldCatalogs.hpp>`](../../lib/telemetry/field/FieldCatalogs.hpp).
The compile-time supported-type and reflection requirements stay in force; see
the [Native access dependencies](NativeApi.md).

<a id="1-повний-приклад-з-native-та-encoded-доступом"></a>

## 1. A complete example with native and encoded access

This small program can be included in the same build as the examples of the
[guide](../../examples/user_guide/README.md). It shows an exact write, a borrowed
read of a struct and an explicit conversion:

```cpp
#include <telemetry/Telemetry.hpp>
#include <array>
#include <cassert>
#include <cmath>

namespace ts = telemetry;

struct Config {
    float limit;
    bool enabled;
};

struct Meter {
    Config config{250.0f, true};

    float readLimit() const noexcept { return config.limit; }
    const Config& readConfig() const noexcept { return config; }

    ts::WriteResult setLimit(float value) noexcept {
        if (!std::isfinite(value) || value < 1.0f || value > 1000.0f)
            return ts::WriteResult::InvalidValue;
        config.limit = value;
        return ts::WriteResult::Applied;
    }

    ts::WriteResult setConfig(const Config& next) noexcept {
        if (!std::isfinite(next.limit) || next.limit < 1.0f || next.limit > 1000.0f)
            return ts::WriteResult::InvalidValue;
        config = next;
        return ts::WriteResult::Applied;
    }
};

inline Meter meter;
inline constexpr ts::FieldTable localFields{
    ts::field<&Meter::readLimit, &Meter::setLimit>("Limit", meter),
    ts::field<&Meter::readConfig, &Meter::setConfig>("Config", meter),
};
// The same two Fields in a group of the device's Model, for the encoded path.
inline constexpr ts::Model model{ts::group("meter",
    ts::field<&Meter::readLimit, &Meter::setLimit>("Limit", meter),
    ts::field<&Meter::readConfig, &Meter::setConfig>("Config", meter))};

int main() {
    assert(localFields.write<0>(240.0f) == ts::WriteResult::Applied);
    assert((localFields.readAs<double, 0>() == 240.0));
    assert(localFields.writeAs<0>(245) == ts::WriteResult::Applied);

    const auto view = localFields.read<1>();
    assert(view && view.valueOrNull() == &meter.config);
    const auto copy = localFields.readAs<Config, 1>();
    assert(copy && copy->limit == 245.0f);

    std::array<std::byte, model.maxScratch()> scratch{};
    ts::Workspace workspace{scratch};
    std::array<std::byte, ts::wireSize<Config>> bytes{};
    constexpr auto configId = ts::idOf<model, "meter/Config">();
    const auto result = model.fieldIndex().readEncoded(configId, bytes, workspace);
    assert(result.dispatch == ts::DispatchStatus::Ok);
    assert(result.written == bytes.size());
    assert(workspace.used() == 0);
}
```

The `read<1>()` above keeps a pointer to `meter.config`. `readAs<Config, 1>()`
creates a separate copy. If the owner changes the config afterwards, the view
sees the current object, while the copy keeps the value from the moment of
copying.

Ready runnable examples of all the forms are in
[Native.cpp](../../examples/user_guide/Native.cpp),
[Encoded.cpp](../../examples/user_guide/Encoded.cpp) and
[QuickStart.cpp](../../examples/user_guide/QuickStart.cpp).

<a id="2-сигнатури-getter-і-setter"></a>

## 2. Getter and setter signatures

The notation `T` below means one supported native type:
`bool`, 8/16/32/64-bit integers, `float`, `double`, a supported scoped enum, a
`std::array` or an aggregate struct with supported members. Dynamic containers,
pointers, reference members, native packed structs and `void` as a Field value
are not supported. The rules and the resource ceilings are defined by
[Type](../../lib/telemetry/type/Traits.hpp); the canonical format is described in
[WireV3](../WireV3.md).

| Callback | Supported signature | Endpoint result |
| --- | --- | --- |
| Owning getter | `T get() noexcept` | `read()` returns `std::optional<T>` |
| Borrowed getter | `const T& get() noexcept` | `read()` returns `BorrowedValue<T>` |
| Setter by value | `WriteResult set(T value) noexcept` | An exact native write |
| Setter by const reference | `WriteResult set(const T& value) noexcept` | An exact native write that does not require copying the argument into the setter |
| Setter that returns nothing | `void set(T value) noexcept` or `void set(const T& value) noexcept` | The same write, always `Applied` |
| Const owner getter | `T Owner::get() const noexcept` or `const T& Owner::get() const noexcept` | A const owner can be bound |
| Lvalue-qualified method | `T Owner::get() & noexcept` or a compatible `const &` method | Called on a live lvalue owner |

A getter has no arguments. A setter has one argument of the getter's exact type
and returns `telemetry::WriteResult` by value, or nothing. A mutable reference
`T&`, an rvalue reference `T&&`, a volatile payload, a pointer payload, variadic
callbacks, volatile owner methods and rvalue-qualified methods are rejected at
compile time, with a message that names the way out: a small function or lambda
that calls yours. `noexcept` is asked for only where exceptions are on
([`noexcept` and exceptions](NativeApi.md#noexcept-and-exceptions)). A top-level const on a by-value
parameter does not create a separate native type.

### A setter that returns nothing

An ordinary class often has `void setSpeed(float)`. It is bound as it is, and a
write through it is `Applied` always, as a `void` Command is `Executed`: the
library knows only that the setter ran. So a class that clamps or ignores a
value this way says nothing about it - the client is told `Applied`, and the
next read shows what the class kept. To say it, return `WriteResult`: from the
class, or from a function beside it that leaves the class alone:

```cpp
ts::field("Speed",
          []() noexcept -> float { return motor.speed(); },
          [](float next) noexcept {
              if (!(next >= 0.0f && next <= 3000.0f))
                  return ts::WriteResult::InvalidValue;
              motor.setSpeed(next);
              return ts::WriteResult::Applied;
          });
```

[OrdinaryClass.cpp](../../examples/user_guide/OrdinaryClass.cpp) is a complete
program with such a class.

When all there is to refuse is a number outside a range, the class need not change
and no lambda is needed: `setting<low, high, getter, setter>()` shows the range to the
client and refuses the rest, NaN included, before the setter is called
([Value limits](ValueLimits.md#a-field-of-its-own)):

```cpp
ts::setting<0, 3000, &Motor::speed, &Motor::setSpeed>("Speed", motor)
```

`read()` contains no application validation. The getter has to form the needed
value itself or return a live const reference. The setter has to check the
application limits and perform the needed side effects. For example, `Applied`
may mean writing the config and starting a recalculation of the coefficients; a
generic Field does not decide this.

<a id="3-усі-форми-declaration"></a>

## 3. All declaration forms

The factory is `telemetry::field`. It creates a `FieldDefinition` with the types
deduced. In the table `getFree`/`setFree` are free functions of the needed
signatures, `owner` is a live object, `getter`/`setter` are compatible callable
objects.

| Form | Example | What is stored |
| --- | --- | --- |
| Known free getter | `field<&getFree>("Value")` | The target in the binding type |
| Known free getter and setter | `field<&getFree, &setFree>("Value")` | Two known targets |
| Known owner getter | `field<&Meter::readLimit>("Limit", meter)` | A borrowed owner address |
| Known owner getter and setter | `field<&Meter::readLimit, &Meter::setLimit>("Limit", meter)` | A borrowed owner and two method targets |
| Owner wrapper | `field<&Meter::readLimit>("Limit", std::cref(meter))` | The borrowed underlying object |
| Rebindable owner | `field<&Meter::readLimit>("Limit", ownerSlot)` | A borrowed `OwnerSlot<Meter>` |
| Runtime function pointer | `field("Value", &getFree)` | A copy of the exact function pointer |
| Runtime function pointer pair | `field("Value", &getFree, &setFree)` | Copies of both pointers |
| Capture-free lambda | `field("Value", []() noexcept -> float { return 1.0f; })` | A copy of the converted native function pointer |
| Named functor or capturing lambda | `field("Value", getter)` | A borrowed callable lvalue |
| Callable wrapper | `field("Value", std::ref(getter))` | The borrowed underlying callable |
| Getter and setter of different binding kinds | `field("Value", getter, setter)` | Each side chooses its own binding form |
| Callable slot | `field("Value", getterSlot)` | A borrowed slot address |
| Getter/setter slots | `field("Value", getterSlot, setterSlot)` | Two independently selected targets |
| A variable or a struct member | `field("Config", config)`, `field("Serial", std::cref(serial))` | The borrowed address of the variable: read through a const reference, write by assignment; const or `std::cref` makes it read-only |
| A variable with a check and a notification | `field("Config", config, &check, &applied)`, `field("Config", config, nullptr, &applied)` | The variable's address and the binding of each hook |
| A number kept within a range | `setting<100, 5000>("Period", periodMs)` | The variable's address; the range is written once, shown to the client and kept by the device |
| The same behind a setter | `setting<0, 3000, &Motor::speed, &Motor::setSpeed>("Speed", motor)`, `setting<0, 100>("Level", getter, setter)` | What `field()` stores; the setter is not called outside the range |
| A variable under the application's guard | `field("Samples", guarded(samples, irq))` | The addresses of the variable and the guard; read is a copy under `lock()`/`unlock()` |

A Field with no getter and no setter - bound straight to a variable, live or a
snapshot under a guard, with a check before the assignment and a notification
after it - is described in [Fields bound to variables](FieldsBoundToVariables.md).
A Field gets its range, unit and default value through the options `.range()`,
`.unit()` and `.defaultValue()` after any binding form, and how many decimals are shown of it
through [`.decimals()`](ValueLimits.md#how-many-decimals-to-show). `.range()` only shows the
limits to a client; `setting<low, high>()` also refuses what is outside -
[Value limits](ValueLimits.md#a-field-of-its-own).

An owner is an actual object lvalue of the matching class, or a derived object
with an accessible base adjustment. Pass a pointer or a smart pointer as
`*pointer` only after your own lifetime check; a pointer variable is not an owner
binding. A const object admits only a method that is callable on it. A temporary
owner, a conversion proxy to an owner and a temporary capturing closure cannot
create a borrowed definition.

A runtime function pointer is copied: a later change of the source pointer
variable does not change the definition. For a dynamic target use a slot. A
stateless callable must have an unambiguous nothrow conversion to a function
pointer; an ordinary stateful callable an unambiguous compatible `operator()`. For
a generic or overloaded callable choose an explicit typed adapter or an exact slot
signature. For an overloaded method an explicit cast to the needed member pointer
can be passed.

The name is a non-null, nonempty UTF-8 C string within the string ceiling. The
name storage is borrowed and has to stay immutable. An invalid declaration name is
a contract violation: constexpr construction gives a diagnostic, runtime
construction ends in `abort` and does not return a `WriteResult`.

<a id="slot-форми"></a>

### Slot forms

For an owning getter choose `Sig = T() noexcept`; for a borrowed getter
`Sig = const T&() noexcept`. A setter slot has the signature
`WriteResult(T) noexcept` or `WriteResult(const T&) noexcept`, or the same with
`void`.

| Slot | Declaration and bind | Ownership |
| --- | --- | --- |
| `OwnerSlot<Meter>` | `field<&Meter::readLimit>("Limit", slot)`; `slot.bind(meter)` | Borrows the owner |
| `FunctionSlot<Sig>` | `field("Value", slot)`; `slot.bind(&getFree)` | Stores the function pointer |
| `ContextFunctionSlot<Sig>` | `field("Value", slot)`; `slot.bind(callback, context)` | Borrows the context; the callback gets an extra first `void*` |
| `DelegateRefSlot<Sig>` | `slot.bind<&getFree>()`, `slot.bind<&Meter::readLimit>(meter)` or `slot.bind(getter)` | Borrows a named callable or owner, or stores a free function target |
| `DelegateSlot<Sig, Bytes, Align>` | `slot.bind([&meter]() noexcept -> float { return meter.readLimit(); })` | Owns the closure in bounded inline storage |

All slots have `bind`, `reset`, `available`, `explicit operator bool` and `get`;
callable slots also have `invoke` with the precondition of an engaged target.
They are noncopyable and nonmovable. The default `DelegateSlot` capacity is 32
bytes, the alignment `alignof(std::max_align_t)`. Closure construction, movement,
destruction and invocation have to be nothrow and fit the given size and
alignment; no heap fallback is used. An lvalue closure is copied into the owning
slot, an rvalue closure is moved. Closure ownership does not extend the lifetime
of its reference captures.

A slot signature adds no numeric conversion: the getter and setter value types
have to match. Binding a generic or overloaded callable is allowed when the slot
can resolve its exact signature unambiguously. The detailed bind overloads and the
rules for delegate targets are in the [slot guide](../../lib/common/Slots.md).

An empty getter gives an empty native read. An empty declared setter gives
`Unavailable`. A missing setter declaration gives `ReadOnly`. Rebinding or reset
does not change the declared writable capability or the descriptor fingerprint.
An endpoint snapshots the target once per operation; bind and reset have to be
serialized with the calls.

<a id="4-fielddefinition-native-api"></a>

## 4. FieldDefinition: the native API

| Member | Result type | Meaning |
| --- | --- | --- |
| `Value` | Native `T` | The getter's type after stripping the const reference |
| `ReadResult` | `optional<T>` or `BorrowedValue<T>` | The owning or borrowed read contract |
| `borrowsValue` | `static constexpr bool` | The getter returns an exact `const T&` |
| `writable` | `static constexpr bool` | A setter is declared, regardless of slot availability |
| `name()` | `const char*` | The borrowed name |
| `read()` | `ReadResult` | One getter invocation; an empty result if the target is unavailable |
| `write(value)` | `WriteResult` | The exact `T`; argument category forwarded |
| `readAs<To>()` | `std::optional<To>` | An owning copy or a checked numeric conversion |
| `readAsResult<To>()` | `FieldReadResult<To>` | The same owning operation with the reason for a failure |
| `writeAs(value)` | `WriteResult` | An explicit conversion to `T`, then the setter |

The exact `write` admits only the same native type after stripping cv and ref;
`int` does not stand in for `float`, even when ordinary C++ would allow an
implicit cast. The explicit `writeAs` exists for that. A const structural `T` can
be passed by const reference; a mutable volatile object is rejected.

### BorrowedValue

| API | Meaning |
| --- | --- |
| `BorrowedValue<T>{}` | An empty view |
| `BorrowedValue<T>::from(value)` | Borrows an exact non-volatile `T` lvalue; a temporary or proxy is rejected |
| `hasValue()`, `explicit operator bool` | Check that a value is present |
| `valueOrNull()` | `const T*`; safe on an empty view |
| `value()`, `operator*()` | `const T&`; precondition `hasValue()` |
| `operator->()` | `const T*`; dereferencing requires engagement |

Copying a view copies only the pointer. The object the getter returned has to live
and stay stable for all later view accesses. A const view limits access through
that view; it does not block owner mutations and creates no snapshot.

<a id="runtime-borrowed-read-та-причина-відмови"></a>

### Runtime borrowed read and the reason for a failure

`local.readBorrowed<T>(position)` and `catalogs.readBorrowed<T>(id)` return a
`BorrowedValue<T>` only for a declared exact `Value == T` with `borrowsValue`. An
alias of the same `T` fits; another struct with the same members does not. A
numeric conversion and an owning getter create no view: the result is empty and
the getter is not called. An invalid position or ID and an unavailable borrowed
getter also give an empty view. The dispatch contains only the functions for the
requested `T`: no copy of `T`, no Workspace and no universal value storage here.

The static `readBorrowed<T, Position>()` / `readBorrowed<T, Id>()` keeps the same
exact borrowed contract; an incompatible declaration gives a diagnostic. All the
table and catalog borrowed forms require an lvalue table. A view does not extend
the lifetime of the owner, the slot or the getter-returned object.

`readAsResult<T>` is an explicit owning convenience API with the same conversion
rules as `readAs<T>`. The runtime lookup tells four failure reasons apart:

| `FieldReadStatus` | Meaning |
| --- | --- |
| `Ok` | The requested owning `T` is ready |
| `NotFound` | The position or ID is invalid at its original width, or the row is absent |
| `TypeMismatch` | The declared shape does not admit the exact type or the numeric conversion |
| `Unavailable` | The shape fits, but the getter binding is not resolved |
| `ConversionFailed` | The getter was called, but the numeric value is not representable |

The checks go in the order lookup → declared shape → binding → conversion. A
shape mismatch does not call the getter, even if its slot is unavailable. A
successful read and a failed conversion call the getter exactly once. The static
`readAsResult<T, Position/Id>()` and the definition's `readAsResult<T>()` check
the declared shape at compile time, so the runtime `NotFound` and `TypeMismatch`
do not arise in them.

```cpp
const auto view = localFields.readBorrowed<Config>(position);
if (view)
    consume(view.value()); // the owner must live until consume finishes

const auto result = localFields.readAsResult<double>(position);
if (result.hasValue())
    consume(result.value());
else
    report(result.status());
```

`FieldReadResult<T>` owns the requested `T` only on `Ok`; `hasValue()` and the
explicit `operator bool` check this state. `value()` / `operator*` require
`hasValue()`, and `valueOrNull()` returns null on a failure. `operator->` returns
the same owned pointer. A failure does not default-construct `T`; an exact owning
success builds `T` with no intermediate value container. `successFrom(factory)`
requires an exact `T` result and builds it in its final storage;
`failure(status)` requires one of the four failure statuses. The result wrapper
has storage for `T`, so for a large payload without an owning copy choose
`readBorrowed<T>`. These native statuses are not wire codes and do not change
encoded dispatch.

A pointer or reference from a `FieldReadResult<T>` borrows **its own** payload.
Keep the named result alive until the last use of the pointer:

```cpp
const auto result = localFields.readAsResult<double>(position);
if (const double* value = result.valueOrNull())
    consume(*value); // the result is still alive.
```

`valueOrNull()` and `operator->()` are available only for an lvalue result: `&`
returns `T*`, `const&` returns `const T*`. Their `&&` / `const&&` overloads are
explicitly deleted. So `localFields.readAsResult<Config>(position)->limit` does
not compile, even if this immediate-use expression used to fit within the
result's lifetime. The recommended form with a failure check:

```cpp
const auto result = localFields.readAsResult<Config>(position);
if (result)
    consume(result->limit); // the result is still alive.
```

This is only a compile-time restriction of pointer access, with no runtime checks
and no change to storage or layout. `value()` and `operator*()` keep their return
categories: an lvalue gives `T&` / `const T&`, a mutable rvalue `T&&`, a const
rvalue uses the existing `const&` overload and gives `const T&`. For a known
successful result an immediate-use `factory().value().member` or
`(*factory()).member` stays allowed. For a move-out keep a non-const result and
create your own object through `auto value = std::move(result).value();`; a
stored reference does not extend the payload's lifetime by itself. This differs
from `BorrowedValue<T>`: there T itself belongs to an external owner, so pointer
access on a temporary view stays allowed while the backing object is alive.

<a id="правила-readas--writeas"></a>

### The `readAs` / `writeAs` rules

| Conversion | Behavior |
| --- | --- |
| Exact structural `T` | `readAs<T>` creates an owning copy; `writeAs(T)` passes the exact value |
| Different structural types | The compile-time selected API gives a diagnostic; the runtime selected API returns an empty read / `InvalidValue` without the getter or setter |
| Integer → integer | Range and sign checked in the integer representation; overflow and negative-to-unsigned are refused |
| Numeric → bool | Zero → false, nonzero → true; floating NaN and infinity are refused |
| Integer → float/double | The range of the supported integers fits; precision may be rounded |
| Float/double → integer | A finite representable truncated value; a fraction truncates toward zero, NaN, infinity and overflow are refused |
| Float → double | The value, NaN and infinity carry over |
| Double → float | A finite overflow is refused; rounding and underflow are possible; NaN and infinity keep their category |
| Enum ↔ numeric / enum | Conversion through the exact underlying integer; dictionary membership is not validation |

For example, `12.75` may be converted to the integer `12`. For an unsigned
destination the fractional `-0.5` may truncate to `0`; this is a representation
rule, not permission for the application to take a negative setpoint. If such a
policy is undesirable, check it before `writeAs` or in a separate application
command.

A numeric conversion does not guarantee that every bit of precision is kept. An
exact native read or write keeps the declared type. An unnamed but representable
enum code may pass the codec and the conversion; the setter has to check the
permitted modes itself. Fast-math, finite-math-only and `/fp:fast` are not
supported for the checked conversion.

A failed readAs does not explain the reason: an unavailable target, an invalid
runtime ID, a structural mismatch and a range failure all give `nullopt`. A
failed numeric writeAs gives `InvalidValue` before the setter. Runtime selection
of an absent Field gives `NotFound`; a read-only declaration gives `ReadOnly`
before the conversion or the callback. For the reason of a read failure use
`readAsResult`; the `readAs` contract stays `optional<To>`.

<a id="5-local-table-catalogs-та-ids"></a>

## 5. The local table, catalogs and IDs

`FieldTable` owns the declarations and the erased rows, but not the owners or the
values. A local position is the declaration order from zero; the local API accepts
an integer or a scoped position enum. `model.fields()` is the model's catalogs
(the internal engine under the tree, one row per group); the catalog size is the
number of groups, not of Fields.

A global `PackedId` has the high 16 bits for the group and the low 16 bits for the
local position: `ts::idOf<model, "meter/Config">()` gives the second Field of the
group `meter`. The declaration order defines the identity; names take no part in
the runtime lookup.

A Model from a tree of groups (`Model{adc::tlm::branch, ...}`) gives the same
access by path instead of by position: `telemetry::endpoint<model,
"adc/channel1/Gain">` declares a handle (`gain1.read()`, `gain1.write(2.5f)`), and
`telemetry::read<model, "adc/Config.rateHz">()` reads once. The path is resolved
at compile time into the same PackedId and does not change when declarations are
reordered; a wrong path is a build error. See
[Model: group tree](Model.md#group-tree-модель-із-файлів-гілок).

| API | Type / result | Purpose |
| --- | --- | --- |
| `local.get<Position>()` | `const FieldDefinition&` | The exact declaration; an invalid static position gives a diagnostic |
| `local.read<Position>()` | The definition's `ReadResult` | An exact native read |
| `local.write<Position>(value)` | `WriteResult` | An exact native write |
| `local.readAs<To, Position>()` | `optional<To>` | Static selection, explicit conversion |
| `local.readBorrowed<T, Position>()` | `BorrowedValue<T>` | A static exact borrowed declaration |
| `local.readAsResult<To, Position>()` | `FieldReadResult<To>` | A static owning read with a native status |
| `local.writeAs<Position>(value)` | `WriteResult` | Static selection, explicit conversion |
| `local.readAs<To>(position)` | `optional<To>` | Checked runtime local selection |
| `local.readBorrowed<T>(position)` | `BorrowedValue<T>` | A checked exact borrowed runtime read |
| `local.readAsResult<To>(position)` | `FieldReadResult<To>` | A checked owning read with the reason for a failure |
| `local.writeAs(position, value)` | `WriteResult` | Checked runtime local selection |
| `model.fields().readAs<To>(id)`, `writeAs(id, value)` | An owning read / `WriteResult` | Checked runtime global conversion access |
| `model.fields().readBorrowed<T>(id)` | `BorrowedValue<T>` | A checked runtime exact borrowed read |
| `model.fields().readAsResult<To>(id)` | `FieldReadResult<To>` | A checked runtime owning read with a native status |
| `size()`, `empty()` | `size_t`, `bool` | The entry count for a local table; the group count for a catalog table |
| `data()`, `begin()`, `end()` | Borrowed row pointers | Erased iteration, without a getter invocation |
| `operator[](i)` | `const FieldEntry&` or `const FieldCatalog&` | Unchecked; the caller requires `i < size()` |
| `forEach(visitor)` | `void` | Typed declaration traversal |
| `forEachWhile(visitor)` | `bool` | Typed traversal until an exact-`bool` false; true means a full walk |
| `model.fields().forEachEntry(visitor)` | `void` | The packed ID, the group name and the erased FieldEntry |
| `model.fields().forEachEntryWhile(visitor)` | `bool` | The same erased walk until an exact-`bool` false |
| `visit(position_or_id, visitor)` | `bool` | Checked typed selection; the callback's return is ignored |
| `model.fieldIndex()` | `FieldIndex` | A copyable borrowed runtime view |

There is no typed access by a compile-time packed ID (`read<Id>()`, `get<Id>()`):
a path or a handle provides it. `FieldTable` has no `index()`: for a local encoded
row use `local[position].readEncoded/writeEncoded`; for a checked global lookup
`model.fieldIndex()`. Runtime packed IDs accept integral values, not a local
enum. They are checked before narrowing: a negative or wide invalid ID cannot wrap
into another valid endpoint. The ID of a known endpoint is given by
`ts::idOf<model, "path">()` or the handle's `.id`; there is no public `makeId`.
`tryGroupOf`/`tryIndexOf` return optional components; `groupOf`/`indexOf` require
a valid u32 packed input. The validity of a component does not yet prove that the
row exists in a particular Model.

A local `forEach` accepts an ordinary `visitor(definition)` or, if the callable
supports it, the form `visitor.template operator()<Position>(definition)`. A
global `forEach` passes `catalogName, definition` to an ordinary callback or
`operator()<Group, Entry>(catalogName, definition)` to a typed callback. The local
and the global `visit` both call only `visitor(definition)`: the catalog name and
the compile-time position parameters are not passed there. The callback has to
compile for every possible definition. For different request or value types use
`if constexpr`. Traversal callbacks may throw exceptions if they are enabled;
endpoint callbacks stay noexcept. `forEachWhile` has the same typed visitor forms
but requires an exact `bool`. `forEachEntry` gives metadata, not live values. An
empty walk ends with true; a false from the last visitor also means a requested
stop. The full signatures and examples are in
[Tables and catalogs](../TablesAndCatalogs.md#обійти-definitions-або-metadata).

The public `RootTypes` holds one value type per Field in declaration order;
repeats are intentional. `RootTypes::size` is the number of fields, so
`ValuesFile` keeps a separate token for each field, even with the same type.
`RegistryRootTypes` holds only unique types in order of first occurrence: this is
a separate compile-time input for the Registry, not a list of table rows. The
catalog has both aliases and keeps the order of groups and of fields inside
groups. `staticSize` is the number of rows of a local table or of groups in a
catalog; `TypeStorage<Registry>` keeps positional TypeIds for all rows.
`Model::typeId<T>()`, `model.view().fieldTypeId(id)` and `model.types()` allow
checking a native type against the registry. A TypeId is the identity of a type in
a particular complete Model, and a packed Field ID is the identity of an
endpoint; these are different spaces.

<a id="6-encoded-runtime-api"></a>

## 6. The encoded runtime API

The encoded boundary receives only the canonical value payload, caller-owned byte
spans and a `Workspace&`. Framing, the operation code, the peer, Bind, request
correlation and the retry policy stay in the transport. The full path is shown in
the [TransportWalkthrough](TransportWalkthrough.md); the byte layout is in
[WireV3](../WireV3.md).

| API | Result | Meaning |
| --- | --- | --- |
| `FieldEntry::readEncoded(output, workspace)` | `EncodedReadResult` | A checked read of one erased row |
| `FieldEntry::writeEncoded(input, workspace)` | `EncodedWriteResult` | A checked write of one erased row |
| `FieldIndex::find(id)` | `const FieldEntry*` | `nullptr` if the ID is invalid or absent |
| `FieldIndex::readEncoded(id, output, workspace)` | `EncodedReadResult` | Lookup + checked read |
| `FieldIndex::writeEncoded(id, input, workspace)` | `EncodedWriteResult` | Lookup + checked write |
| `FieldIndex::catalogs()`, `count()` | A catalog pointer, `uint32_t` | The borrowed catalog array and the group count |
| `readFieldEncoded(modelView, id, output, workspace)` | `EncodedReadResult` | The compiled ModelView adapter |
| `writeFieldEncoded(modelView, id, input, workspace)` | `EncodedWriteResult` | The compiled ModelView adapter |

`FieldEntry` holds `name`, `wireBytes`, `readScratchBytes`, `writeScratchBytes`,
contexts and the raw operation pointers. The public raw pointers serve the ABI and
implementation boundary: use the checked methods and do not call `read`/`write`
without the length and overlap preflight. An index built by hand from pointers and
a count requires coherent live rows; `find` checks the ID, not the validity of
forged backing pointers.

The read output must hold at least `wireBytes`; writes require an input length of
exactly `wireBytes`. A read-only write returns a successful dispatch with
`ReadOnly` before the input is decoded. An encoded bool admits only the byte 0 or
1; a malformed representation does not call the setter. A borrowed getter needs no
owning value storage: `readScratchBytes == 0`; the setter of the same large
struct may need a Workspace, so the read and write bounds are independent.

When an operation needs scratch, the payload span must not overlap the Workspace
storage. A borrowed getter's encoding also requires the payload being written to
be disjoint from the native object the getter returned; an alias refusal may occur
after the getter invocation. Keep the buffers disjoint from the application's
objects. `model.maxFieldScratch()` gives sufficient fresh Workspace capacity for
one Field read or write, including the alignment margin. All lease lifetimes are
LIFO; nested or concurrent operations need a separate Workspace or a budget for
all the leases alive at once. Details: [Workspace](../../lib/telemetry/codec/Workspace.hpp).

<a id="результати-та-помилки"></a>

### Results and errors

| `WriteResult` | Code | Meaning |
| --- | --- | --- |
| `Applied` | 0 | The setter applied the change |
| `NotFound` | 1 | Runtime native selection did not find the Field; a callback may also return this supported status |
| `ReadOnly` | 2 | No setter is declared, or the callback refused with this status |
| `InvalidValue` | 3 | The conversion or the application validation refused the value |
| `Busy` | 4 | The application owner does not accept a write now |
| `Unavailable` | 5 | The declared late-bound setter or owner is absent, or the application returned this status |

| `DispatchStatus` | Code | Encoded meaning |
| --- | --- | --- |
| `Ok` | 0 | The read payload is ready or the write endpoint status was delivered |
| `NotFound` | 4 | The index lookup did not find the row |
| `InvalidPayload` | 5 | A length, representation or overlap refusal |
| `BufferTooSmall` | 6 | The read output is insufficient |
| `WorkspaceTooSmall` | 7 | Not enough aligned scratch |
| `InternalError` | 8 | The setter returned an undefined status code |
| `Unavailable` | 9 | The getter, setter or owner binding is not resolved |

`EncodedReadResult` has `dispatch` and `written`. On `Ok` written equals the
value's wire size; only this prefix may be used. `EncodedWriteResult` has
`dispatch` and `endpointStatus`; the application status is meaningful only when
`dispatch == Ok`. `Ok + InvalidValue` means the setter ran and refused;
`InvalidPayload` means the encoded boundary refused. Native calls return the
callback status directly; encoded writes additionally reject an unknown status
through `InternalError`.

<a id="7-lifetime-threads-і-прикладні-гарантії"></a>

## 7. Lifetime, threads and application guarantees

Local and catalog tables are noncopyable and nonmovable: erased contexts may refer
to their own declarations. Row pointers, `get`, traversal and the index borrowing
APIs require an lvalue table. Owners, callable lvalues, names, slots and tables
must live at stable addresses until the last use. A Model, an index or a view
copies pointers, not objects or values.

Serialize owner updates, telemetry access and slot bind, reset and destruction.
A Field has no locks, no automatic atomic snapshots and no cross-Field
transaction. A getter-returned `T` is a snapshot of one getter; several read
calls may belong to different instants. A borrowed result additionally requires a
stable owner object until the reference is no longer used. An owned callback must
not reset or replace its own slot while it runs.

A setter receives a valid native representation, but not automatically a valid
setpoint. Check the ranges, the enabled/disabled policy, the permitted enum codes
and the consistency of the members before the first state change. Application
failures do not roll back side effects already performed. Framing delivers the
complete payload once; a repeated write calls the setter again.

<a id="8-імена-типів-у-descriptor"></a>

## 8. Type names in the descriptor

Descriptor v3.1 names every enum and struct it contains, and clients show those
names: `struct adc::Config` instead of `struct (3)`, `enum adc::Mode` instead of
`enum`. Nothing has to be written: the name is taken from the code.

| Declaration | Name in the descriptor |
| --- | --- |
| `namespace adc { struct Config; }` | `adc::Config` |
| `class Adc { struct Config; };` (a nested class) | `Adc::Config` |
| `namespace power::adc { enum class Mode; }` | `adc::Mode`: only the nearest scope |
| `struct Config;` in the global or an anonymous namespace | `Config` |
| `Spectrum<4>`, a template specialization | no name |
| A local class in a function | a build error: an explicit name is needed |

- The name is the nearest scope and the type's own name, one level. So
  `adc::Config` and `metrology::Config` from different branches of the tree do
  not conflict. Arrays, scalars and void have no names.
- Names are unique within one descriptor. Two types with the same name are a build
  error in a constexpr descriptor (`duplicateTypeName()`), and a runtime
  descriptor returns `DescriptorError::DuplicateName`.
- A name, automatic or explicit, has the form `[scope "::"] name`: at most one
  `::`, both parts nonempty, without `:`, `/`, `.`, `[`, `]` and `\`. A part has
  at most the profile's `maxNameBytes` (64) bytes.

### Override: TypeReflection

An explicit name replaces the automatic one, `noTypeName()` removes it. This is
how a name clash is resolved, a template specialization gets a name or an internal
type is hidden:

```cpp
template<>
struct telemetry::reflection::TypeReflection<metrology::Spectrum<4>> {
    static constexpr auto name = telemetry::reflection::typeName("metrology::Spectrum4");
};

template<>
struct telemetry::reflection::TypeReflection<app::Internal> {
    static constexpr auto name = telemetry::reflection::noTypeName();
};
```

Like `EnumReflection`, the specialization has to come before the first descriptor
that contains the type, in every translation unit; a late specialization is an
ODR error that the compiler may not diagnose. In a model built from branch files
it lives in the file of the branch that owns the type, before its group
expression. `EnumReflection` and `TypeReflection` are independent: the first sets
the names of the enumerators, the second the name of the enum itself.

<a id="вимкнути-імена-telemetry_type_names-0"></a>

### Turning the names off: TELEMETRY_TYPE_NAMES 0

The project switch lives in the project's own `telemetry_config.hpp`, which the
SDK finds on the include path, like `lwipopts.h` or `FreeRTOSConfig.h`; `-D` works
too:

```cpp
// telemetry_config.hpp
#define TELEMETRY_TYPE_NAMES 0
```

With 0 no name string reaches the image; the descriptor stays v3.1, only without
names (the SDK neither creates nor reads v3.0). A name costs 4 bytes of length
plus its own bytes: in the [NUCLEO demo](../../examples/nucleo_h7s3l8/README.md#type-names) four
names take 90 B of the packed descriptor. The value has to be the same in every
translation unit; the compiled SDK sources turn a mismatch into a link error.
Hosts always read the names, the switch decides only what the device sends.

Hosts built before descriptor v3.1 refuse a device with this SDK, with names or
without: rebuild the host or regenerate the static SDK (the user's code compiles
unchanged). For one program that has to serve a descriptor both with and without
names there is the profile `descriptor::withoutTypeNames(model)`. The bytes and
the rules are in [Descriptor and Values](DescriptorAndValues.md).

<a id="9-джерела-й-подальші-приклади"></a>

## 9. Sources and further examples

- [FieldDefinition and the factory overloads](../../lib/telemetry/field/Field.hpp).
- [FieldTable and the erased FieldEntry](../../lib/telemetry/field/FieldTable.hpp).
- [FieldCatalogTable and FieldIndex](../../lib/telemetry/field/FieldCatalogs.hpp).
- [BorrowedValue](../../lib/telemetry/result/BorrowedValue.hpp),
  [FieldReadResult](../../lib/telemetry/result/FieldReadResult.hpp),
  [checked numeric conversions](../../lib/telemetry/detail/NumberConversion.hpp).
- [Native.cpp](../../examples/user_guide/Native.cpp): slots, exact values,
  borrowed Settings/Block, static and runtime As, iteration and IDs.
- [Encoded.cpp](../../examples/user_guide/Encoded.cpp): preflight and callback
  counters, a read-only write, a malformed bool and a large borrowed payload.
- [Device integration](../../examples/device_integration/README.md): private
  bindings behind an ordinary runtime application facade.
- [Group tree](../../examples/group_tree/README.md): a model from branch files,
  named handles, access by path and a type name override.
- [Commands](Commands.md) for action and status and [Services](Services.md)
  for request/response operations.

Authors: Ruslan Kovtun (shpegun60), codexAi. [MIT](../../LICENSE).

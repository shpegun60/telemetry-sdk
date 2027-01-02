<a id="native-api-значення-виклики-таблиці-та-lifetime"></a>

# Native API: values, calls, tables and lifetime

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

[API Overview](APIOverview.md) · [Guide](README.md) · [Fields](Fields.md) · [Commands](Commands.md) ·
[Services](Services.md) · [Tables and catalogs](../TablesAndCatalogs.md) ·
[API cheat sheet](API-CHEATSHEET.md)

> **One form: a tree of groups, paths and handles.** In a Model built from
> groups, the same endpoint is declared inside `ts::group(...)` and called by
> its path: `ts::endpoint<model, "adc/channel1/Gain">` followed by `.read()`,
> `.write(2.5f)`, `.call(args...)`. The path is the same on the device, in
> Static C++, in TS/JS and in the Dynamic client:
> [one operation in four places](APIOverview.md#одна-операція-в-чотирьох-місцях).
> The flat form with catalog tables, a public `makeId` and typed access by ID
> was [removed](APIOverview.md#прибрано): runtime IDs are handled by
> `model.fields()`, `model.commands()` and `model.services()`, and catalogs
> label exactly those. The signatures, results and lifetime rules of Field,
> Command and Service themselves do not depend on the shape of the Model.

This is the canonical reference for **Native access**: C++ values, typed
calls, runtime selection and traversal. For a single endpoint family, open its
own page above. The standalone [Codec](CodecAndWorkspace.md),
[Encoded](Model.md#encoded-api-catalog-index-або-modelview) and
[Resource](Resources.md) APIs have their own entry points and contracts.

This guide describes the current C++20 API in `lib/telemetry`.
[NativeOnly.cpp](../../examples/user_guide/NativeOnly.cpp) is the smallest
complete program with a Field, a Command and a Service that **creates no
Model, ModelView or Workspace**. For a wider scenario,
[Native.cpp](../../examples/user_guide/Native.cpp) holds a complete model, every
kind of slot, owning and borrowed results, typed traversal and encoded calls.
It builds as an ordinary console program with no Qt, no network and no
instrument.

The short fragments below use `WriteResult`, `CommandResult`, `ServiceResult`,
`ServiceStatus` and so on as abbreviations of `telemetry::...`; `Device` and
its state are given in the full example. `use`, `useName` and `useDefinition`
stand for consumer code, not for library functions. For a ready program you
can compile at once, open one of those two examples.

For the descriptor/values files, the protocol and transport hookup, read
[TransportAndResources.md](TransportAndResources.md). The Native API also works
without those files: a table calls an ordinary C++ callback and returns its
native type or the matching result wrapper. Definitions can be called
directly; local tables need no catalogs, while native global IDs need
catalogs but not a Model. Compile-time type and reflection validation stays in
force: the native headers also include the type and codec headers
transitively. The absence of a runtime Model or Workspace is not a promise
that these dependencies are absent, nor an automatic Flash saving.

The public headers for local access are
[`field/FieldTable.hpp`](../../lib/telemetry/field/FieldTable.hpp),
[`command/CommandTable.hpp`](../../lib/telemetry/command/CommandTable.hpp) and
[`service/ServiceTable.hpp`](../../lib/telemetry/service/ServiceTable.hpp).
Global access adds the matching
[`FieldCatalogs.hpp`](../../lib/telemetry/field/FieldCatalogs.hpp),
[`CommandCatalogs.hpp`](../../lib/telemetry/command/CommandCatalogs.hpp) and
[`ServiceCatalogs.hpp`](../../lib/telemetry/service/ServiceCatalogs.hpp).
`<telemetry/Telemetry.hpp>` is the general umbrella include; it does not
require creating every object declared in it.

<a id="навігація"></a>

## Navigation

- [Four access levels](#four-access-levels)
- [1. What the application declares](#1-what-the-application-declares)
- [2. Native type and wire type](#2-native-type-and-wire-type)
- [3. Reflection without a member list](#3-reflection-without-a-member-list)
- [4. Enum: automatic, sparse, subset and custom names](#4-enum-automatic-sparse-subset-and-custom-names)
- [5. Field: getter, setter and two result policies](#5-field-getter-setter-and-two-result-policies)
- [6. Command: one action, zero or one Request](#6-command-one-action-zero-or-one-request)
- [7. Service: Request, Response and status](#7-service-request-response-and-status)
- [8. Function, method, lambda and functor](#8-function-method-lambda-and-functor)
- [9. OwnerSlot and the four callable slots](#9-ownerslot-and-the-four-callable-slots)
- [10. Local tables and compile-time access](#10-local-tables-and-compile-time-access)
- [11. Catalogs, packed ID and Model](#11-catalogs-packed-id-and-model)
- [12. Runtime typed access and explicit conversions](#12-runtime-typed-access-and-explicit-conversions)
- [13. Iteration: erased records and exact definitions](#13-iteration-erased-records-and-exact-definitions)
- [14. Status: the owner's result and dispatch are different levels](#14-status-the-owners-result-and-dispatch-are-different-levels)
- [15. Encoded boundaries, Workspace and the default 32 bytes](#15-encoded-boundaries-workspace-and-the-default-32-bytes)
- [16. Borrowed lifetime and consistent data](#16-borrowed-lifetime-and-consistent-data)
- [17. What is an application business rule](#17-what-is-an-application-business-rule)
- [18. Fixed ceilings and build assumptions](#18-fixed-ceilings-and-build-assumptions)
- [19. Checking the example and the strength of the performance evidence](#19-checking-the-example-and-the-strength-of-the-performance-evidence)

<a id="чотири-рівні-доступу"></a>

## Four access levels

| Level | Typical API | When to choose it |
| --- | --- | --- |
| A. Compile-time exact | `handle.read()`, `handle.write(value)`, `handle.call(request)`, `ts::read<model, "path">()`; local `read<Position>()` | The recommended application API when the compiler knows the endpoint |
| B. Typed traversal | `forEach(visitor)` | Walk every concrete definition with its native type |
| C. Runtime ID, typed endpoint | `readAs<T>`, Command `call`, Service `call<Response>` / `callBorrowed<Response>`, `visit(id, visitor)` | A known native type or a concrete definition at run time |
| D. Erased/encoded | `model.fieldIndex()` / `commandIndex()` / `serviceIndex()` or the four ModelView encoded functions | A separate byte API for a transport or backend; [canonical reference](Model.md#encoded-api-catalog-index-або-modelview) |

Local tables use Position instead of a global Id. A Field also has the direct
runtime `readAs<T>/writeAs` when the caller knows the native type it needs. A
Command has the flat `call(id[, request])`; a Service has
`call<Response>(id[, request])` and `callBorrowed<Response>(id[, request])`.
For separate routing or application outcomes, the unchanged low-level Command
`callRaw` and Service `callRaw<Result>` remain, with the exact result wrapper.
The [flat runtime API](FlatNative.md) shows one success check and one `value()`.
**`forEach` and range-for do not run a getter, a Command or a Service
automatically.** `forEach/visit` call only your visitor; the visitor itself
decides whether an endpoint operation is needed. The
[API cheat sheet](API-CHEATSHEET.md) collects these calls.

<a id="1-що-оголошує-застосунок"></a>

## 1. What the application declares

The API has three kinds of endpoint:

| Kind | Purpose | Callback | Native result |
| --- | --- | --- | --- |
| Field | Read a value; write it if needed | A getter with no arguments and an optional setter | `optional<T>` or `BorrowedValue<T>`; a write gives `WriteResult` |
| Command | Perform an action | Zero arguments or one aggregate Request | `CommandResult` |
| Service | Perform a request and get a response | Zero arguments or one aggregate Request | `ServiceResult<Response>` or `BorrowedServiceResult<Response>` |

Every endpoint has a name and a binding. A table holds the endpoints in
declaration order. A catalog groups local tables for global IDs. The optional
`Model` joins the catalogs into a shared structural registry and a ModelView
adapter; native `read/write/call` do not go through the Model.

The smallest getter:

```cpp
#include <telemetry/Telemetry.hpp>

float readVoltage() noexcept { return 230.0f; }
inline constexpr auto voltage = telemetry::field<&readVoltage>("Voltage");

auto value = voltage.read(); // std::optional<float>
if (value) {
    const float measured = *value;
    // Use measured in the application.
}
```

Endpoint and group names are non-empty NUL-terminated UTF-8 strings of up to
4096 bytes. String literals are the simplest choice. The factory checks the
form of the name but stores its address: the name must live and stay stable as
long as the declaration is reachable. Do not pass `temporaryString.c_str()`.
For an invalid runtime name the contract terminates execution; an invalid
constexpr name does not compile.

### `noexcept` and exceptions

The library calls every bound function - a getter, a setter, a check, a
notification, a Command, a Service, a guard's `lock()` and `unlock()` - from
`noexcept` code. An exception that leaves one is reported to nobody: it ends the
program through `std::terminate`. An ordinary refusal is a result or a status,
not an exception.

- **Exceptions off** (`-fno-exceptions`, as firmware is usually built): nothing
  can be thrown, so a function is bound as it is written, with `noexcept` or
  without.
- **Exceptions on**: the build asks for `noexcept` on every bound function and
  names the one without it. The word says that somebody thought of it.
- **`TELEMETRY_REQUIRE_NOEXCEPT`** says it outright: 1 asks always, 0 never. Set it
  in your project's [`telemetry_config.hpp`](#project-settings-telemetry_confighpp).
  One Model is often built for the board and for a host test; set it to 0 for the
  test (`-DTELEMETRY_REQUIRE_NOEXCEPT=0` does it for that build alone), or write
  `noexcept` in the class.

The switch changes no type and no code, so units built with different values
link. The signatures in these documents are written with `noexcept`, as both
builds take them. A callable slot is always declared with it,
`FunctionSlot<float() noexcept>`, and takes only a function that has it.

### Project settings: `telemetry_config.hpp`

Every switch of the SDK is set in one file of your project, found on the include path like
`FreeRTOSConfig.h` or `lwipopts.h`. Copy
[telemetry_config_template.hpp](../../lib/telemetry/telemetry_config_template.hpp) as
`telemetry_config.hpp` and uncomment what you change:

| Switch | Default | What it does |
| --- | --- | --- |
| `TELEMETRY_REQUIRE_NOEXCEPT` | 1 with exceptions, 0 without | Asks every bound function to be `noexcept` ([above](#noexcept-and-exceptions)) |
| `TELEMETRY_TYPE_NAMES` | 1 | Names of enums and structs in the descriptor ([Fields](Fields.md#turning-the-names-off-telemetry_type_names-0)) |
| `TELEMETRY_VALUE_LIMITS` | 1 | Ranges, units, steps, decimals and defaults for the client ([Value limits](ValueLimits.md)); what is [asked before a Command](Commands.md#ask-before-it-runs) stays at 0 too |
| `TELEMETRY_MODBUS` | 1 | The Modbus map, when a project declares one ([Modbus server](ModbusServer.md)) |
| `TELEMETRY_STRUCTURED_LOCAL_BYTES` | 32 | The largest payload object kept locally; a larger one uses `Workspace` ([Codec](CodecAndWorkspace.md)) |
| `TELEMETRY_ASSERT_OWNER()` | empty | A check that a call is not in an interrupt ([Application integration](ApplicationIntegration.md#what-may-run-in-an-interrupt)) |

- **The folder is on the include path of the whole program**, the SDK's own sources
  included. A unit that does not find the file silently takes the defaults. Where compiled
  SDK sources are linked, units with different settings do not link. That check does not
  cover `TELEMETRY_REQUIRE_NOEXCEPT` and `TELEMETRY_ASSERT_OWNER()`, which change no data.
- **The name is exactly `telemetry_config.hpp`.** The file is optional.
- **An installed CMake package** holds the SDK's compiled sources already. Give the folder when
  the SDK itself is built, `cmake -DCMAKE_CXX_FLAGS=-I<folder>`, and to your program as well.

A compiler option does the same for one build: `-DTELEMETRY_TYPE_NAMES=0`, for every unit of
the program. Set a switch in the file or with `-D`, not in both: a different value is
reported as a redefinition.

<a id="2-native-тип-і-wire-тип"></a>

## 2. Native type and wire type

A Field does not turn every value into a universal numeric container. The type
`T` is deduced from the getter signature. For `const T&` the canonical
`FieldDefinition::Value` is also `T`; a reference or a view does not become a
separate structural type. A Service likewise deduces Request and Response and
unwraps `ServiceResult<T>` / `BorrowedServiceResult<T>` to the canonical `T`.

Supported data has a fixed wire form:

| Data | Example | Condition |
| --- | --- | --- |
| Boolean | `bool` | Wire byte 0 or 1 |
| Signed/unsigned integers | `uint8_t`, `int16_t`, `uint32_t`, `int64_t` | Full-width binary of 1/2/4/8 bytes; a signed type has the two's-complement range |
| Floating point | `float`, `double` | IEEE binary32/binary64 |
| Scoped enum | `enum class Mode : uint16_t` | A supported integer underlying type |
| Fixed array | `std::array<float, 3>` | Every element has a supported type; nested arrays are allowed |
| Aggregate struct | `struct Point { float x; float y; };` | A standard-layout, trivially copyable and destructible aggregate; every member is supported |
| Absent Request/Response | `void`, alias `telemetry::Void` | Stands for the absence of data, not for a Field value or a member |

The ordinary C++ integer types are also classified by their actual size when
they meet these conditions. For a portable interface it is convenient to use
the `<cstdint>` types. `char`, `wchar_t`, `char8_t`, `char16_t` and `char32_t`
are not supported integer scalars; `signed char` / `unsigned char` may be the
matching 8-bit integer types.

A structure may contain another structure, an enum and an array:

```cpp
enum class Mode : std::int16_t { Off = 0, Running = 1 };
struct Calibration { float gain; float offset; };
struct Settings {
    Calibration calibration;
    Mode mode;
    std::array<std::uint16_t, 3> limits;
};
```

The size on the wire is the sum of the member/element forms in declaration
order. Native padding, addresses and alignment are not serialized. For
`struct Snapshot { float voltage; Mode mode; };` with an `int16_t` underlying
enum, the wire size is 6 bytes, whatever the native padding. It is given by
`telemetry::wireSize<Snapshot>`. The native object size for scratch stays
`sizeof(Snapshot)`.

Rejected are pointer/reference members, C arrays, `const`/`volatile` members,
unions, bit fields, unsuitable packed layouts, classes with an unsupported
aggregate form, dynamic containers such as `std::vector`/`std::string`,
`std::span` and `std::optional` as a payload. `long double` is not a supported
float scalar. Keep the native type a simple aggregate; convert objects that
manage resources or have virtual methods into such an aggregate inside the
callback.

References in the *callback signature* are a separate matter: `const Request&`
and a borrowed `const Response&` are supported, although the members of a
Request/Response themselves cannot be references. Do not declare a wire
structure that holds a pointer to data.

<a id="3-reflection-без-списку-member"></a>

## 3. Reflection without a member list

For a supported structure the application does not declare a list of its
fields, offsets, member names or a separate list of its nested types. The
Boost.PFR backend takes the members in C++ declaration order; the library
facade yields their types and names:

```cpp
static_assert(telemetry::reflection::memberCount<Settings> == 3);
static_assert(telemetry::reflection::memberName<0, Settings>() == "calibration");
using FirstMember = telemetry::reflection::MemberType<0, Settings>; // Calibration

Settings settings{};
auto& calibration = telemetry::reflection::get<0>(settings);
```

`reflection::get<I>` accepts an lvalue aggregate and keeps cv and reference
qualifiers. For an rvalue this path is rejected, so that no hidden copy of a
member is made. Automatically obtained member names must be portable ASCII
identifiers. They describe the structure, not units of measurement or a
translation for a panel.

`Model` collects Field values, Command Requests, Service Requests/Responses,
nested members, underlying enum types and array element types. A repeated
exact C++ type is registered once. The call `model.typeId<Calibration>()` works
when `Calibration` is reachable through the `Settings` endpoint; there is no
need to add it to a manual type list.

Reflecting a callable class is an analysis of its signature, not a
declaration of its members as telemetry. An ambiguous overloaded or generic
`operator()` may need a typed lambda adapter. For an endpoint it is simplest
to write the Request and the return type explicitly; in a slot, a generic
callable is resolved against the exact slot signature given.

<a id="4-enum-automatic-sparse-subset-і-свої-назви"></a>

## 4. Enum: automatic, sparse, subset and custom names

Without a specialization, `telemetry::reflection::Enum<E>` gets its dictionary
from the bundled magic_enum. The current default automatic scan covers the
range `-128..127`. Do not assume that a sparse code `3000` lands in the
dictionary automatically just because it exists in the C++ enum.

```cpp
enum class State : std::uint8_t { Idle = 0, Active = 1 };
static_assert(telemetry::reflection::Enum<State>::entryCount == 2);
// No EnumReflection specialization is needed here.
```

To choose the list of codes explicitly and keep their C++ names, declare a
specialization **before the enum is first used in a type, endpoint or
model**:

```cpp
enum class Mode : std::int16_t { Off = 0, Running = 1, Standby = 3000 };

namespace telemetry::reflection {
template <> struct EnumReflection<Mode> {
    inline static constexpr auto entries =
        enumCodes<Mode::Off, Mode::Running, Mode::Standby>();
};
}
```

`enumCodes<...>()` checks the exact enum type of all values, the named code
and the absence of duplicate numeric codes. Looking up a named individual code
can work beyond the automatic scan. The list may be a subset: keep only `Off`
and `Running` if the descriptor is to describe just those.

Custom UTF-8 names are set through the current `EnumReflection`,
`enumEntries` and `enumEntry` API:

```cpp
namespace telemetry::reflection {
template <> struct EnumReflection<Mode> {
    inline static constexpr auto entries = enumEntries(
        enumEntry(Mode::Off, u8"Off"),
        enumEntry(Mode::Running, u8"Measuring"),
        enumEntry(Mode::Standby, u8"Standby"));
};
}
```

This is an alternative specialization, not a second declaration of the same
specialization. Explicit names are copied into constexpr dictionary storage;
a name is not borrowed from a temporary string. A name must be valid UTF-8
with no embedded NUL, 1..4096 bytes long. Duplicate numeric codes are
rejected. An explicit empty dictionary is given by `enumEntries<Mode>()` and
also replaces automatic discovery.

A dictionary is a description of codes. The codec and numeric
`readAs`/`writeAs` do not use it as a whitelist: an unknown code that fits the
underlying integer can pass the wire or conversion. A check such as "for this
mode the instrument allows only these values" belongs to the setter, Command
or Service. An alias with the same numeric code does not create a second wire
value; if different UI labels are needed, that is the application's decision.

To read the dictionary at compile time:

```cpp
constexpr auto n = telemetry::reflection::Enum<Mode>::entryCount;
constexpr auto code = telemetry::reflection::Enum<Mode>::entryValue<0>();
constexpr auto name = telemetry::reflection::Enum<Mode>::entryName<0>();
```

The current dictionary ordering is by numeric code, not by the argument order
of `enumEntries`. The wire stores the bits of the underlying type, negative
signed codes included.

<a id="5-field-getter-setter-і-дві-політики-результату"></a>

## 5. Field: getter, setter and two result policies

A getter has exactly one of these forms:

| Getter | `field.read()` | Ownership |
| --- | --- | --- |
| `T get() noexcept` | `std::optional<T>` | The result holds its own T |
| `const T& get() noexcept` | `BorrowedValue<T>` | The result keeps the address of an existing T |

A Field allows a scalar, an enum, an array and a struct. A getter takes no
arguments. A `T&`, `T&&`, `const T&&`, pointer or `volatile` result is
rejected. For the owning form the native return must be an unqualified `T`; a
visible top-level cv/ref in the signature is not used as an alternative
owning policy.

A setter accepts the same `T` and returns `telemetry::WriteResult`, or nothing:

```cpp
WriteResult set(T value) noexcept;
WriteResult set(const T& value) noexcept;
void set(T value) noexcept;        // always Applied
void set(const T& value) noexcept; // always Applied
```

A setter that returns nothing has no way to refuse
([Fields](Fields.md#a-setter-that-returns-nothing)).

Changing the type in the setter, for example a `float` getter and a `double`
setter, is not an implicit-conversion contract. Getter and setter must match.
A setter cannot require a mutable reference, a pointer or an rvalue reference.
If the parameters carry several values, pack them into a struct and set it as
one T.

```cpp
inline constexpr auto field = telemetry::field<&Device::readVoltage,
    &Device::writeVoltage>("Voltage", device);

auto copied = field.read();              // optional<float>
auto result = field.write(240.0f);        // exact float -> WriteResult
auto converted = field.readAs<double>(); // optional<double>
auto checked = field.writeAs(240);       // checked int -> float
```

`write(value)` requires the exact native type after cv/ref is removed. Here
`write(240)` does not fit when T is `float`; use `write(240.0f)` or
`writeAs(240)`. A Field with no setter returns `ReadOnly` on a write. A Field
with a setter behind an empty slot returns `Unavailable`: the capability stays
writeable although the target is absent for now.

A borrowed getter:

```cpp
const Settings& Device::borrowSettings() const noexcept { return settings; }
inline constexpr auto settingsField =
    telemetry::field<&Device::borrowSettings>("Settings", device);

auto view = settingsField.read();             // BorrowedValue<Settings>
auto copy = settingsField.readAs<Settings>(); // optional<Settings>, a copy of T
if (view) use(view.value());
```

`BorrowedValue<T>` provides `hasValue()`, an explicit bool, `valueOrNull()`,
`value()`, `*` and `->`. All payload access is const. `value()` and `*` need a
non-empty view; `valueOrNull()` is safe to check against nullptr. An empty
getter binding gives an empty view, not an artificial zero-initialized T. A
copied view copies only the address.

`readAs<T>` is always an owning operation, even when `read()` returns a view.
Asking for a large owning T may need a large caller result buffer or stack.
The borrowed policy does not change this explicit requirement on the caller.

<a id="6-command-одна-дія-нуль-або-один-request"></a>

## 6. Command: one action, zero or one Request

The allowed forms:

```cpp
CommandResult reset() noexcept;
CommandResult configure(Request request) noexcept;
CommandResult configure(const Request& request) noexcept;
void clear() noexcept; // always Executed; with a Request too
```

A Request must be a supported aggregate struct, not a scalar, an enum or a
bare `std::array`. If you need one scalar quantity, make
`struct Request { float limit; };`. If you need several arguments, make one
Request with all of them as members. `command("Apply", callback)` does not
declare a variable argument list.

```cpp
struct Configure { Settings settings; };
inline constexpr auto configure =
    telemetry::command<&Device::configure>("Configure", device);

CommandResult result = configure.call(Configure{desiredSettings});
```

No Request means `call()` with no arguments. A non-void Request is passed as
the exact Request; the library does not convert an arbitrary proxy or a
structural lookalike. For a large Request, a `const Request&` callback lets
you read it without a parameter copy of your own. A callback that takes the
Request by value may itself make a sizeable copy, regardless of the encoded
Workspace policy.

`Executed` means performed under the application's contract. `Accepted` means
the owner accepted the action or queued it; completion is not established. The
queue, the worker, tracking of completion and a repeated status read are
declared by the application if it needs them; the Command table adds none of
them.

<a id="7-service-request-response-і-status"></a>

## 7. Service: Request, Response and status

A Request has the same forms as in a Command: absent, an aggregate by value or
`const Request&`. A Response must be a supported aggregate struct or void. A
bare scalar, enum or array Response does not fit, although the same data can
be members of a Response: `struct Response { float value; };`.

| Callback result | Native `service.call(...)` |
| --- | --- |
| `Response` | `ServiceResult<Response>` with status `Ok` and an owning Response |
| `ServiceResult<Response>` | The same owning result and its status |
| `const Response&` | `BorrowedServiceResult<Response>` with status `Ok` |
| `BorrowedServiceResult<Response>` | The same borrowed result and its status |
| `void` | `ServiceResult<void>` with status `Ok` |
| `ServiceResult<void>` | The same status-only result |

Every form works both with a zero Request and with the one allowed Request.
The result wrapper is returned by value. A reference to a wrapper, a mutable
Response reference, an rvalue reference, a pointer Response, and a
cv-qualified or reference payload in a wrapper are rejected.
`BorrowedServiceResult<void>` is not supported: a void Service uses a
status-only owning result with no payload.

A direct owning callback always succeeds in the sense of `ServiceStatus`. To
refuse, return an explicit wrapper:

```cpp
ServiceResult<Snapshot> query(const Query& request) noexcept {
    if (request.channel >= 3)
        return ServiceResult<Snapshot>::failure(ServiceStatus::InvalidArgument);
    return ServiceResult<Snapshot>::successFrom([&]() noexcept -> Snapshot {
        return Snapshot{device.voltage, device.settings.mode};
    });
}
```

`success(value)` is convenient for a small Response. `successFrom(factory)`
requires an exact Response prvalue and constructs the payload in the final
result storage; this can avoid an extra large materialization at that step. An
explicit native result of large size still belongs to the caller, and its
stack/ABI cost has to be estimated for the particular call.

An owning `ServiceResult<T>` is checked through `hasValue()` / `status()`, and
the payload is read through `value()` or the nullable `valueOrNull()`. Do not
carry the `optional` syntax over mechanically: the current owning wrapper has
no `operator bool`, `*` or `->`. For `ServiceResult<void>`, `hasValue()` means
success; there is no payload access because there is no payload.

A borrowed fallible callback:

```cpp
BorrowedServiceResult<Settings> live(const Query&) noexcept {
    if (device.busy)
        return BorrowedServiceResult<Settings>::failure(ServiceStatus::Busy);
    return BorrowedServiceResult<Settings>::success(device.settings);
}
```

The borrowed wrapper provides `status()`, `hasValue()`, an explicit bool,
`valueOrNull()`, `value()`, `*` and `->`; the payload is const. Success holds
`Ok` and the address of a real T; failure holds a non-Ok status and an empty
view. `failure(Ok)` and unknown status codes violate the factory contract and
terminate execution. There is no public way to create `Ok + nullptr`. For
void, `success()` / `failure(status)` belong to `ServiceResult<void>`.

<a id="8-function-method-lambda-і-functor"></a>

## 8. Function, method, lambda and functor

The factory deduces the needed types from the binding. The examples below
apply to a Field; for a Command or Service use `command` / `service` with the
matching signature:

| Binding form | Working declaration / bind in the example |
| --- | --- |
| NTTP free function | `field<&readFree>("Free")` |
| Member + owner | `field<&Device::readVoltage>("Method", device)` |
| Runtime function pointer | `field("Runtime", &readFree)` |
| Captureless lambda | `field("Stateless", []() noexcept -> uint32_t { return 42; })` |
| Stateful callable lvalue | `field("Closure", closure)` |
| Reference wrapper (member owner) | `field<&Device::readVoltage>("Referenced", std::cref(device))` |
| OwnerSlot | `field<&Device::readVoltage>("Late", ownerSlot)` |
| FunctionSlot | `field("Function", functionSlot)` |
| ContextFunctionSlot | `field("Context", contextSlot)` |
| DelegateRefSlot | `field("Borrowed", referenceSlot)` |
| DelegateSlot | `field("Owned", ownedSlot)` |

The complete objects, signatures and calls of all these forms are in
[Native.cpp](../../examples/user_guide/Native.cpp); it is an example run in CI.
The owner and callable wrappers `std::ref`/`std::cref` are supported in all
three families. They borrow the underlying object; an arbitrary conversion
proxy does not become an owner binding.

```cpp
// A free function, the target is known in the binding type.
auto a = telemetry::field<&readFree>("Free");

// A method and a live object lvalue.
auto b = telemetry::field<&Device::readVoltage>("Method", device);

// A const method can read a const owner.
const Device fixedDevice{};
auto c = telemetry::field<&Device::readVoltage>("Const", fixedDevice);

// A runtime function pointer is copied into the binding.
auto d = telemetry::field("Runtime", &readFree);

// A stateless lambda can safely be converted to a function pointer.
auto e = telemetry::field("Lambda", []() noexcept -> float { return 1.0f; });

// A capturing lambda has a stable address; the binding borrows it.
auto getter = [&device]() noexcept -> float { return device.readVoltage(); };
auto f = telemetry::field("Captured", getter);

// A functor is likewise a borrowed object lvalue.
struct Getter {
    Device* owner;
    float operator()() const noexcept { return owner->readVoltage(); }
};
Getter getterObject{&device};
auto g = telemetry::field("Functor", getterObject);
```

In the lambda example, `device` is an object that already lives in scope and
outlives the binding. For a static model it is convenient to declare the
owner, the callable and the table as named objects with a suitable lifetime
order. `field("Captured", [&device] { ... })` with a temporary stateful
closure is not a valid borrowed binding. When you need to own the closure,
choose `DelegateSlot`.

A runtime function pointer is copied as a value: changing the original
pointer variable does not rebind a finished declaration. Runtime replacement
needs a `FunctionSlot`. A typed null function pointer means an absent runtime
target; a literal nullptr does not give its signature. The compile-time
template target `field<nullptr>` is not a way to declare an empty function.

A method binding accepts an actual owner object or an `OwnerSlot` of such an
object, not a pointer or smart-pointer variable or a proxy that may produce a
temporary owner. Pass `*uniqueOwner` if the lifetime of that real object is
guaranteed by the application. A const owner does not fit a non-const method.
All three factories also accept a `std::reference_wrapper` of a compatible
owner; the wrapper does not extend the lifetime of the referenced object.

A getter and a setter may use different binding strategies, for example a
function getter and a delegate setter. Their exact value type must match.
Borrowing an object or callable directly does not mean owning the object, nor
an automatic lock. The owner does not have to be a wire aggregate: it may have
private state, methods and other application storage. The aggregate rules
apply to the payload, not to the class whose method produces the payload.

<a id="9-ownerslot-і-чотири-callable-slots"></a>

## 9. OwnerSlot and the four callable slots

The current C++ names are `telemetry::OwnerSlot`, `FunctionSlot`,
`ContextFunctionSlot`, `DelegateRefSlot` and `DelegateSlot`. That is **five**
types: one slot for an owner and four for callables. The file names
`Telemetry...Slot.h` are not the names of C++ classes.

| Slot | What it stores | Target lifetime | Typical choice |
| --- | --- | --- | --- |
| `OwnerSlot<T>` | `T*` | A borrowed T | The method is known at compile time and the owner appears later |
| `FunctionSlot<R(Args...) noexcept>` | A function pointer | The function's code | A runtime choice of free function |
| `ContextFunctionSlot<R(Args...) noexcept>` | A function pointer + `void*` | The context is borrowed | A C callback with an extra context |
| `DelegateRefSlot<R(Args...) noexcept>` | A borrowed delegate | The callable/method owner is borrowed | A named closure or a method with no copy of the target |
| `DelegateSlot<R(Args...) noexcept, Bytes, Align>` | A closure in its own inline storage | The slot owns the closure | The callable has to be copied or moved into the slot |

All slots have `bind`, `reset`, `available` and an explicit bool; they are
noncopyable and nonmovable. A table borrows the slot's address. The slot has
to be declared before the table and kept at a stable address while the table
uses it.

```cpp
telemetry::OwnerSlot<Device> owner;
auto late = telemetry::field<&Device::readVoltage>("Late", owner);
owner.bind(device);
auto value = late.read();
owner.reset(); // Now late.read() is empty.
```

`OwnerSlot<T>::bind` takes an actual T lvalue; it does not take a temporary
owner. `OwnerSlot<const T>` is meant for the allowed const methods. `get()`
returns a nullable owner pointer; the slot provides no direct dereference
operator.

```cpp
telemetry::FunctionSlot<float() noexcept> function;
function.bind(+[]() noexcept -> float { return 230.0f; });
auto fromFunction = telemetry::field("Function", function);
function.reset();

telemetry::ContextFunctionSlot<float() noexcept> context;
context.bind(+[](void* p) noexcept -> float {
    return p ? static_cast<Device*>(p)->readVoltage() : 0.0f;
}, &device);
auto fromContext = telemetry::field("Context", context);
```

The signature `ContextFunctionSlot<R(Args...) noexcept>` does not include the
context; the real bound function has an extra first `void*` parameter. A null
context is allowed if the callback handles it. Availability depends on the
function pointer, not on the context. The `get()` of this slot returns a
by-value snapshot of the pair.

```cpp
telemetry::DelegateRefSlot<float() noexcept> borrowed;
borrowed.bind<&Device::readVoltage>(device);
borrowed.bind(getter); // A named stable closure; it is not copied.
borrowed.bind<&readFreeFloat>(); // An exact-signature free function.

telemetry::DelegateSlot<float() noexcept, 32> owned;
owned.bind([correction = 1.02f, &device]() noexcept -> float {
    return device.readVoltage() * correction;
});
```

In the fragment, `readFreeFloat` stands for a free function with the exact
signature `float() noexcept`. `DelegateRefSlot` also accepts a runtime
function pointer and a capture-free temporary callback that safely converts to
a pointer. A stateful callable must be an lvalue. An explicit callable-type
argument selects borrowing; it is not a way to hide a temporary.

`DelegateSlot` copies an lvalue closure or moves an rvalue, a move-only
closure included. Construction from the source, move and destruction must be
nothrow; the signature must fit without numeric or user-defined value
conversions; the callable must fit in `Bytes` and `Align`. The default
capacity is 32 bytes, with alignment `alignof(std::max_align_t)`. The slot
does not use the heap for an oversized target, even if the heap fallback is
enabled in the companion delegate library. Choose the capacity explicitly or
shrink the capture.

An owned slot owns the **closure**, not the object captured by `&device` or a
pointer. `DelegateSlot` offers no direct method-owner overload: use an owned
closure with an owner reference, or a borrowed `OwnerSlot`/`DelegateRefSlot`.

The slot signature is given explicitly as `R(Args...) noexcept`. Value types
must match with no implicit numeric or user-defined conversion. A read-only
input may be read through a const reference or copied by a permitted callback;
a mutable-reference input cannot be silently turned into a by-value
parameter. For example, a standalone delegate slot `void(int&) noexcept` can
accept `[](auto& value) noexcept { ... }`, but an unconstrained
`[](auto value)` does not fit as a guarantee that the mutable reference is
preserved. A compatible const-reference form can read this input. A generic or
overloaded callable has to resolve against the exact slot signature;
otherwise add an explicit typed lambda adapter. The endpoint shape
constraints keep applying on top of the slot: support for `int&` in a
standalone slot does not allow a mutable Request reference in a Command.

An empty getter slot gives an empty optional/view; an empty setter or Command
returns `Unavailable`; a native Service returns the failure
`ServiceStatus::Unavailable`. An encoded operation reports
`DispatchStatus::Unavailable`. A reset or rebind does not change the declared
types, the write capability or the descriptor fingerprint.

Callable slots have `get()` and `invoke()`. A direct `invoke()` needs an
engaged slot; use the checked endpoint path for ordinary work. A delegate's
`get()` is a borrowed view into the slot, not a copy of the target and not a
guarantee of its lifetime. Getting it from a temporary/xvalue delegate slot is
not allowed.

Bind/reset, destruction and calls have to be serialized from outside. In
particular, an owned callback must not reset or rebind its own slot while it
is running: that would destroy a closure that is still executing. Replace the
target after it returns. The slot inserts no lock, no atomic lifetime
management and no deferred deletion. The details of generic reference
parameters and weak targets are in the
[slot README](../../lib/common/Slots.md).

<a id="10-локальні-таблиці-та-compile-time-доступ"></a>

## 10. Local tables and compile-time access

```cpp
enum class Position : unsigned { Voltage, Settings };
inline constexpr telemetry::FieldTable localFields{
    telemetry::field<&Device::readVoltage, &Device::writeVoltage>("Voltage", device),
    telemetry::field<&Device::borrowSettings>("Settings", device),
};
inline constexpr telemetry::CommandTable localCommands{
    telemetry::command<&Device::reset>("Reset", device),
};
inline constexpr telemetry::ServiceTable localServices{
    telemetry::service<&Device::sample>("Sample", device),
};

auto voltage = localFields.read<Position::Voltage>();
auto write = localFields.write<Position::Voltage>(240.0f);
auto converted = localFields.readAs<double, Position::Voltage>();
auto checked = localFields.writeAs<Position::Voltage>(240);
auto commandStatus = localCommands.call<0>();
auto response = localServices.call<0>();
const auto& definition = localFields.get<Position::Settings>();
```

A local position is an integer or a scoped position enum. `get<Position>()`
returns a const reference to the exact definition. A compile-time position
outside the table is rejected at compile time. This is not a list of
arbitrarily assigned register numbers: the position is set by declaration
order.

Tables are noncopyable and nonmovable: some erased contexts may point at
bindings inside the table itself. Keep tables at stable addresses. Interfaces
that return borrowed definitions or iteration views reject use through a
temporary/xvalue table.

<a id="11-каталоги-packed-id-і-model"></a>

## 11. Catalogs, packed ID and Model

```cpp
inline constexpr telemetry::Model model{
    telemetry::group("meter",
        telemetry::field<&Device::readVoltage, &Device::writeVoltage>("Voltage", device),
        telemetry::field<&Device::borrowSettings>("Settings", device)),
    telemetry::group("control", telemetry::command<&Device::reset>("Reset", device)),
    telemetry::group("queries", telemetry::service<&Device::sample>("Sample", device))};
inline constexpr auto voltage = telemetry::endpoint<model, "meter/Voltage">;
auto value = voltage.read();
auto write = voltage.write(240.0f);
auto commandStatus = telemetry::call<model, "control/Reset">();
auto response = telemetry::call<model, "queries/Sample">();
inline constexpr auto& fields = model.fields(); // runtime IDs: readAs, writeAs, visit
constexpr auto voltageId = voltage.id;          // == telemetry::idOf<model, "meter/Voltage">()
```

Paths and handles are resolved at compile time; there is no public `makeId`
and no typed access by compile-time ID
([removed](APIOverview.md#прибрано)). A group that has no family of a kind
needs nothing for it.

A packed ID is a `uint32_t`: the upper 16 bits are the group position (the
pre-order position of the group in the tree), the lower 16 are the local entry
position. Reordering declarations can change the IDs and the descriptor; that
is an interface change even if the paths stay the same. The runtime global API
takes an integral packed ID, not a local enum, and checks that such a group
and entry exist (`model.fieldIndex().find(id)`).

`groupOf(id)` / `indexOf(id)` split a valid u32 ID into its 16-bit components.
For a negative runtime number, or one wider than u32, they terminate
execution; an invalid constant expression is rejected at compile time. For
unchecked input use `tryGroupOf(id)` / `tryIndexOf(id)`: these are optional
forms with no silent narrowing. None of these functions establishes that the
endpoint exists in the Model.

A Model owns the tables of its groups, stores no live values and takes no
snapshot. Its `types()`, `typeId<T>()`, `view()` and type lookup are described
in [Model](Model.md).

| Public object / API | What the object owns, what is borrowed | Time / callbacks |
| --- | --- | --- |
| Field/Command/Service definition | Its own binding state; borrowed names and owner/callable/slot according to the binding form | Types are compile-time; `read/write/call` may call the endpoint |
| Local Table | Its own definitions and the erased entry array; application values are not stored | `get/forEach/visit` yield definitions; range-for yields metadata, with no endpoint call |
| Catalog Table / `group` | The catalog describes its groups and borrows the named local tables | Compile-time routing or a runtime indexed view |
| `Model` | Borrows the named catalogs and forms a shared structural registry | `view/types/index` do not run an endpoint |
| `ModelView`, Index, `TypeRegistryView`, metadata descriptors | Borrowed arrays, names and function metadata; they cannot extend a lifetime | Runtime access; a metadata lookup does not itself call an endpoint |
| `Workspace`, `Lease<T>` | A separate caller scratch for codec/encoded operations | [Codec and Workspace](CodecAndWorkspace.md); native tables do not need these objects |
| `ServiceResult<T>` / `optional<T>` | Its own T, if the result is successful | Result operations do not run an endpoint |
| `NativeCallResult<Result>` | Its own exact endpoint Result, only on a successful selection | A successful selection does not mean application success |
| `ServiceCallResult<T>` | A nested result of its own, with an owning T only on application success | The flat `hasValue()` accounts for both routing and application success |
| `BorrowedServiceCallResult<T>` | A const view and a status; it does not own T | The flat success check; the response's lifetime stays external |
| `BorrowedValue<T>` / `BorrowedServiceResult<T>` | The address of an existing const T, not ownership of T | Access needs a live, stable target |
| Reflection / `Type<T>` / `TypeRegistry<...>` | Compile-time facts and immutable generated metadata | Shape, size and type IDs, no live getter |

The library core makes no dynamic allocations. An application callback or
visitor may itself use the heap, locks or tasks; that is its own contract.
Knowing the target at compile time does not mean knowing the live value at
compile time.

The usual way to create a runtime facade is `.index()` on a catalog and
`model.view()`. The public low-level `FieldIndex`, `CommandIndex`,
`ServiceIndex` and `ModelView` let you pass arrays and counts by hand for an
adapter integration. In that case the caller guarantees consistent counts,
non-null pointers for non-empty arrays, correct metadata and function
pointers, and the lifetime of the backing storage. The checked `find/visit`
verify the numeric ID; they do not prove that a fabricated pointer or its
allocation size is valid.

<a id="12-runtime-typed-доступ-і-explicit-conversions"></a>

## 12. Runtime typed access and explicit conversions

A Field supports runtime numeric and exact-type operations:

```cpp
auto local = localFields.readAs<double>(Position::Voltage);
auto global = fields.readAs<double>(voltageId);
auto write = fields.writeAs(voltageId, 240);
```

The compile-time variant of a local table has the template argument order
`readAs<To, Position>()`; `writeAs<Position>(value)` deduces the source type.
The global and local runtime `readAs<To>(id)` and `writeAs(id, value)` check
the original width of the ID before indexing.

`readAs`/`writeAs` allow numeric conversions between integer, bool, float,
double and enum underlying representations. Integer narrowing and a change of
signedness check the range. Float → integer discards the fractional part
toward zero and checks the range with no out-of-range cast; for example
`12.75` → `uint16_t` gives 12, and `-0.5` may give 0. This is a conversion
rule, not rounding to the nearest.

Integer → float may round the precision. Float → narrower float rejects a
finite overflow; NaN and infinity are kept as the corresponding float values.
NaN/infinity → integer/bool are rejected. Numeric → bool gives false for zero
and true for other finite values. The native scalar codec does not itself
declare NaN an invalid business measurement: the owner decides that.

For a struct or array the **exact C++ type** is required, not a similar layout
or identical members. A runtime structural mismatch returns an empty optional
/ `InvalidValue` without running a getter or setter callback. An invalid ID
returns an empty optional / `NotFound`. `ReadOnly` for a Field with no setter
remains its declared capability. A compile-time `readAs<WrongStruct>()` does
not mask an incompatible shape and gives a compile-time diagnostic.

Command and Service support runtime exact native calls without a visitor:

| Family | Local / catalog call | Result |
| --- | --- | --- |
| Command | `call(position_or_id[, request])` | `CommandCallStatus` |
| Owning Service | `call<Response>(position_or_id[, request])` | `ServiceCallResult<Response>` |
| Borrowed Service | `callBorrowed<Response>(position_or_id[, request])` | `BorrowedServiceCallResult<Response>` |
| Void response Service | `call<void>(position_or_id[, request])` | `ServiceCallResult<void>` |

These recommended forms return a single native outcome. For a Service, one
`hasValue()` / explicit `bool` means both successful routing and application
success, and `value()` gives the Response itself. For a non-void Service
`valueOrNull()` returns null on any refusal; a borrowed `value()` gives a
`const Response&`. For `void` there is a success-only `value()` with no
payload, but no `valueOrNull()`. The owning `ServiceCallResult<T>::valueOrNull()`
has only the `&` / `const&` forms; the `&&` / `const&&` forms are explicitly
deleted. Store an owning result in a variable before taking the pointer and
keep the result alive while the pointer is in use. The ban also covers an
immediate-use owning temporary; `value() &&` for moving out is unchanged. A
borrowed temporary wrapper may return a pointer, because the wrapper does not
own the response, but the lifetime of the backing object stays the caller's
responsibility. This is a source contract with no runtime checks and no
change to storage or layout. `ServiceCallStatus` covers `NotFound`,
`SignatureMismatch` and the application refusals; the Command status keeps
all application outcomes and adds the routing outcome `SignatureMismatch`. The
exact Request/Response/ownership checks run before the callback, and the
width is checked before narrowing. The facade adds no response copy or move
and no heap; the borrowed lifetime rules are the same. The full description
and an example are in the [Flat runtime API](FlatNative.md).

The following low-level forms stay unchanged for separate access to the
routing and the application result; the static `call<Position/Id>()` also
keeps its API:

| Family | Local / catalog call | Low-level result |
| --- | --- | --- |
| Command | `callRaw(position_or_id[, request])` | `NativeCallResult<CommandResult>` |
| Service | `callRaw<ServiceResult<Response>>(position_or_id[, request])` | `NativeCallResult<ServiceResult<Response>>` |
| Borrowed Service | `callRaw<BorrowedServiceResult<Response>>(position_or_id[, request])` | `NativeCallResult<BorrowedServiceResult<Response>>` |
| Void response Service | `callRaw<ServiceResult<void>>(position_or_id[, request])` | `NativeCallResult<ServiceResult<void>>` |

After cv/ref is removed, the Request must match the declaration exactly; no
request or response conversions are made. The Service Result is the exact
wrapper from `definition.call()`, with its owning/borrowed policy. Use the
form with no request for `Request = void`; an empty struct is not void. A
local input may be an integer or a scoped position enum; a global input is an
integral packed ID. The original width is checked before narrowing, and the
table/catalog must be an lvalue.

For example, this self-contained fragment shows the preserved low-level local
runtime calls:

```cpp
#include <telemetry/Telemetry.hpp>
#include <cassert>
#include <cstdint>

namespace runtime_demo {
struct Reply { std::uint32_t value; };
telemetry::CommandResult reset() noexcept {
    return telemetry::CommandResult::Executed;
}
Reply snapshot() noexcept { return {7}; }
const telemetry::CommandTable commands{telemetry::command<&reset>("Reset")};
const telemetry::ServiceTable services{telemetry::service<&snapshot>("Snapshot")};

void run(std::uint64_t position) {
    const auto action = commands.callRaw(position);
    const auto reply = services.callRaw<telemetry::ServiceResult<Reply>>(position);
    if (action.hasValue())
        assert(action.value() == telemetry::CommandResult::Executed);
    if (reply.hasValue() && reply.value().hasValue())
        assert(reply.value().value().value == 7);
}
} // namespace runtime_demo
```

`NativeCallStatus::NotFound` means an invalid or absent position or ID;
`SignatureMismatch` means the row exists but the exact Request or Result does
not match. Both refusals run no callback and construct no endpoint Result.
`Ok` means the endpoint result was delivered: `Busy`, `InvalidValue` and
`Unavailable` stay its application status. An empty compatible slot gives the
selection `Ok` and an inner `Unavailable`. The outer `hasValue()` is not the
inner `hasValue()`; for a Service check both before payload access.

`NativeCallResult<Result>::successFrom(factory)` builds the exact Result in
the final union storage. Runtime dispatch adds no move or copy of the endpoint
wrapper or of a large response. An owning wrapper still holds the payload
bytes: the caller chooses its storage and budgets the callback's stack; a
borrowed wrapper does not extend the request or response lifetime. The encoded
Workspace and local-object policy is unchanged.

A typed `visit` remains the option for custom dispatch and for several native
shapes; the static `call<Position/Id>` keeps its exact API. For a Query from
known Command declarations the visitor alternative looks like this:

```cpp
CommandResult status = CommandResult::NotFound;
bool selected = commands.visit(runtimeId, [&](const auto& definition) {
    using Definition = std::remove_cvref_t<decltype(definition)>;
    if constexpr (std::is_same_v<typename Definition::Request, Query>)
        status = definition.call(Query{0});
});
```

A generic visitor has to compile for every definition in the visited tables.
`if constexpr` lets you pick the needed Request/Response contract explicitly.
`selected` means the ID selected a definition; if the branch called nothing,
that does not make the operation successful. Keep your endpoint status
separate from the selection bool. Before/after fragments with exact requests
are in [Commands](Commands.md) and [Services](Services.md); the full runnable
coverage is [NativeCalls.cpp](../../tests/core/ergonomics/NativeCalls.cpp). For wire
bytes use `executeEncoded` / `callEncoded`.

<a id="13-iteration-erased-записи-й-exact-definitions"></a>

## 13. Iteration: erased records and exact definitions

| Need | API | Result type |
| --- | --- | --- |
| Metadata of all local endpoints | range-for | `FieldEntry` / `CommandEntry` / `ServiceEntry` |
| Concrete definitions of all endpoints | `forEach` | A typed definition in the visitor |
| A runtime choice of a concrete definition | `visit` | A typed definition in the visitor, a bool found |
| A compile-time choice of a concrete definition | `get<Position/Id>()` | A const reference to the definition |
| Wire operations | Index / Model adapter | Dispatch + endpoint status / byte count |

A range-for over a local table walks the erased entries without calling a
callback:

```cpp
for (const auto& entry : localFields) {
    useName(entry.name);
    useWireLength(entry.wireBytes);
}
```

A range-for over a catalog table walks the **groups**, not flattened
endpoints:

```cpp
for (const auto& catalog : fields) {
    for (std::uint32_t i = 0; i < catalog.count; ++i) {
        const auto& entry = catalog.entries[i];
        useName(entry.name);
    }
}
```

`forEach` gives typed definitions in declaration order. A local callback can
receive a compile-time index; a global callback receives the group, the entry
and the group name:

```cpp
localFields.forEach([]<std::size_t I>(const auto& definition) {
    useDefinition<I>(definition);
});

fields.forEach([]<std::size_t G, std::size_t I>(std::string_view groupName,
                                              const auto& definition) {
    useGlobalDefinition<G, I>(groupName, definition);
});
```

There are also forms without the template index: local
`(const auto& definition)` and global
`(std::string_view groupName, const auto& definition)`. The same works for
Command/Service tables and catalogs. `visit(position/id, visitor)` selects one
exact definition; an invalid input returns false without calling the visitor.
At run time the visit callback receives the definition without a compile-time
index template argument.

Traversal borrows the original definition and the original visitor, does not
materialize its value and does not call an endpoint automatically. The
callback's return value is ignored; `return false` does not stop `forEach`. A
visitor may keep a counter in a reference capture; a move-only visitor is also
allowed. Visitor exceptions, if exceptions are enabled in the consumer,
propagate in the usual way; the endpoint callback is still `noexcept`.

`begin`/`end`, `data`, `size`, `empty` and `operator[]` give borrowed access.
`operator[]` does not replace the checked `visit`/`find`: check the bounds
yourself. An empty table has zero visits and a correct empty range.

The registry has no such range-for interface; walk its view:

```cpp
const auto types = model.types();
for (std::uint32_t i = 0; i < types.count; ++i) {
    const auto* type = types.find(i);
    // type->kind, wireBytes, memberCount, enumCount, relatedTypeId.
}
```

`TypeDescriptor::member(i)` and `enumEntry(i)` are checked nullable accesses.
The metadata views are borrowed; they are not a copy of application state.

<a id="14-status-результат-власника-та-dispatch--різні-рівні"></a>

## 14. Status: the owner's result and dispatch are different levels

| Native enum | Values |
| --- | --- |
| `WriteResult` | `Applied`, `NotFound`, `ReadOnly`, `InvalidValue`, `Busy`, `Unavailable` |
| `CommandResult` | `Executed`, `Accepted`, `NotFound`, `Unavailable`, `ArgumentCountMismatch`, `InvalidValue`, `Busy`, `Failed` |
| `ServiceStatus` | `Ok`, `InvalidArgument`, `Unavailable`, `Busy`, `Failed` |
| `CommandCallStatus` | All defined `CommandResult` outcomes and `SignatureMismatch`; `NotFound` also covers routing absence |
| `ServiceCallStatus` | `Ok`, `InvalidArgument`, `Unavailable`, `Busy`, `Failed`, `NotFound`, `SignatureMismatch` |
| `NativeCallStatus` | `Ok`, `NotFound`, `SignatureMismatch`; the native selection, not an application status |
| `FieldReadStatus` | `Ok`, `NotFound`, `TypeMismatch`, `Unavailable`, `ConversionFailed`; the cause reported by the owning `readAsResult` |

The flat status enums describe a native runtime outcome and are not wire
codes. `ServiceCallStatus::Ok` means successful routing **and** application
success; `CommandCallStatus::Accepted` does not establish completion. An
undefined numeric Command callback code gives `Failed` in the flat API, while
the low-level `callRaw` keeps the raw code.

The application returns a status for its own operation. The library also
reports an absent binding or an invalid native lookup or conversion through
the corresponding existing codes. `ArgumentCountMismatch` does not mean a
structured Command supports an arbitrary number of parameters: the permitted
signature is fixed at compile time.

Native statuses do not stand in for the encoded `DispatchStatus`. The four
different encoded result types, their fields, callback invocation and the
order of the dispatch checks are described separately in the
[Encoded API](Model.md#encoded-api-catalog-index-або-modelview).

<a id="15-encoded-boundaries-workspace-і-default-32-bytes"></a>

## 15. Encoded boundaries, Workspace and the default 32 bytes

This historical anchor is kept; canonical byte access is now described in the
[Encoded API](Model.md#encoded-api-catalog-index-або-modelview). There are two
ways: the model's runtime indexes (`model.fieldIndex()`, ...) and the four
compiled functions of a `ModelView`. Local tables have no `index()`; their
erased rows are reachable through `operator[]` after you check the position.

The public encoded methods check lengths, capacity and the scratch needed
before passing bytes to a callback. Do not call the raw function-pointer
members of the entries directly. The full signatures, the different result
fields, the status precedence, the compiled sources and the ABI boundary are
on the canonical page; the runnable example is
[Encoded.cpp](../../examples/user_guide/Encoded.cpp). The transport
frame/envelope is a separate layer:
[Transport and Resources](TransportAndResources.md).

The default 32-byte local-object budget concerns **encoded storage**, not
native owning results or the total stack. The policy for owning and borrowed
endpoints, the shared Request + actual Result budget of a Service and the
configuration of all TUs are described in
[Local object budget](CodecAndWorkspace.md#local-object-budget).
`maxScratch()`, the per-family maxima and the needs of nested operations are
in the [Model API](Model.md#model-api). The native calls above need no
Workspace.

<a id="codec-окремо-від-endpoints"></a>

### Codec separately from endpoints

The [standalone Codec](CodecAndWorkspace.md) works without definitions, tables
or a Model. Its separate runnable example is
[Codec.cpp](../../examples/user_guide/Codec.cpp).

| API | Purpose |
| --- | --- |
| `encode(object, bytes)` | Produce canonical bytes |
| `decode(bytes, existingObject)` | Validate and fill an already live mutable T |
| `decode<T>(bytes, workspace)` | Obtain a named immobile `Decoded<T>` with a scoped lifetime |
| `decode(bytes, lease, pointer)` | Manage the reservation and the decoded pointer explicitly |

The exact lengths, representation validation, overlap, all the `CodecStatus`
values, alignment, the DMI-neutral construction ceiling and the LIFO contracts
stay in [Codec and Workspace](CodecAndWorkspace.md). `Decoded<T>::value()` is
available only on a named `&/const&` result; its result and the Workspace
backing storage must outlive the reference obtained. Borrowed output
providers carry extra caller preconditions for the **whole** reply buffer,
header and status included:
[Descriptor and Values](DescriptorAndValues.md) and
[Transport and Resources](TransportAndResources.md).

<a id="16-borrowed-lifetime-і-узгоджені-дані"></a>

## 16. Borrowed lifetime and consistent data

For an **owning** result, any reference or pointer to the payload needs the
result to be alive. Store the result in a named variable before taking a
pointer. For a non-void payload, `ServiceCallResult<T>`, `ServiceResult<T>`,
`NativeCallResult<T>` and `FieldReadResult<T>` have an lvalue-only
`valueOrNull()`: `&` gives a mutable pointer, `const&` a const pointer, and
the `&&` / `const&&` overloads are explicitly deleted.
`FieldReadResult::operator->()` returns the same owned pointer and has the
same restriction. Even an immediate-use pointer access or arrow on an owning
temporary, which used to fit within a full expression, is now rejected. This
is a compile-time source contract with no runtime checks and no change to
storage or layout.

`value()` and the Field `operator*()` received no new restriction:

| Owning wrapper | `value()` on a mutable rvalue | `value()` on a const rvalue |
| --- | --- | --- |
| `ServiceResult<T>` | `T&&` | `const T&` through the existing `const&` overload |
| `FieldReadResult<T>` | `T&&` | `const T&` through the existing `const&` overload |
| `NativeCallResult<T>` | `T&&` | `const T&&` |
| Non-void `ServiceCallResult<T>` | `T&&` | `const T&&` |

The Field `operator*()` keeps the matching `value()` categories. Moving out
into an object of your own, such as `auto value = std::move(result).value();`,
stays allowed; keeping a reference does not by itself extend the result's
lifetime. When success is known, an immediate-use `factory().value().member`
or `(*fieldResultFactory()).member` stays allowed. When success is not known,
store a named result and check it before access.

`NativeCallResult<BorrowedServiceResult<T>>` owns the inner wrapper: the outer
`valueOrNull()` points at the wrapper, not at the external T, and also needs
an lvalue outer result. The accessor of the contained borrowed wrapper, by
contrast, borrows the external T; its lifetime is set by the application
owner. Separate examples: the
[Field result](Fields.md#runtime-borrowed-read-та-причина-відмови) and the
[Service result](Services.md#5-owning-serviceresult).

A native borrowed result lives on as a view after `read`/`call` returns. The
application keeps T alive and stable until the last use of the view.
Destroying the result does not destroy T; a copy of the result creates no
snapshot and does not extend the lifetime of T. Resetting or rebinding a slot
does not keep the old owner. Pointer access on a temporary `BorrowedValue<T>`,
`BorrowedServiceResult<T>` or `BorrowedServiceCallResult<T>` stays allowed as
long as the backing T is alive: these wrappers do not own T.

`BorrowedValue<T>::from(value)` and `BorrowedServiceResult<T>::success(value)`
accept an exact non-volatile lvalue T or const T. A temporary, `std::move(t)`,
a proxy conversion, a pointer and explicit-template workarounds are rejected.
They store a `const T*` even if the source lvalue is mutable.

This does not prove a lifetime hidden in the body of a callback. For example,
a helper may return a view of a local T; C++ permits such mistakes and the
library cannot detect them universally. Return a reference to a member or to
live storage of the owner, and return a computed temporary by value.

A Service Response may be a reference to a part of a **const-reference
Request**. The native caller has to keep that Request: a temporary Request
does not live longer merely because a result refers to it. A by-value callback
parameter disappears before encoding and is not a valid borrowed source.

In an encoded Service, the decoded Request object/lease is alive until the end
of the Response encoding. A reference to it from a `const Request&` callback
is valid during that call. After encoding, no pointer is kept in the
Definition, Table, Model or provider. The detailed contract is in
[BorrowedNativeValues.md](../BorrowedNativeValues.md).

Synchronization is external for both owning and borrowed access. Copying a
structure while a writer runs does not by itself give a coherent snapshot.
Different Field getters are called separately; reading the whole catalog does
not guarantee a single measurement instant. If a consistent set is needed, the
owner has to form a snapshot under its own lock or sequence contract and
return it as an aggregate, or lend a stable consistent snapshot for the time
of encoding. `volatile` does not replace this contract; take data from
hardware or atomic storage into ordinary supported values.

<a id="17-що-є-бізнес-правилом-застосунку"></a>

## 17. What is an application business rule

The recommended dependency: the business object offers native methods,
telemetry binds them, and the transport handles the frame/envelope and calls
the adapter. `Device/Motor/Calibration` do not include the packet protocol and
do not read UART/TCP.

```mermaid
flowchart TD
    B[Business objects: native methods] --> T[Field / Command / Service definitions]
    T --> N[Native application API]
    T --> L[Optional local tables / catalogs]
    L --> N
    L --> I[Catalog indexes: encoded access]
    L --> M[Optional Model: shared registry / ModelView]
    M --> A[Compiled encoded adapter]
    M --> P[Optional descriptor / values providers]
```

A declaration takes no scale, visibility, access rights, conversion formula or
"instrument type" as semantic metadata. The range, unit and default are
described by the Field options and `TypeReflection<T>::limits`
([Value limits](ValueLimits.md)): advisory descriptor attributes for the
client. The structural schema describes the shape of T, names, categories,
IDs and the declared write capability.

The library checks the wire form, C++ type agreement, storage and ID bounds,
and explicit numeric conversions. The setter decides that the voltage must be
finite and within 0..300 V, that an enum is allowed right now, that a change
requires Apply, or that the instrument is Busy. A Command or Service decides
what was executed, accepted or refused. Labels, permissions, persistence,
queues and the transaction lifecycle belong to the application layer that
owns those rules.

<a id="18-фіксовані-ceilings-і-build-assumptions"></a>

## 18. Fixed ceilings and build assumptions

All 11 compile-time ceilings of `telemetry::Limits` are collected in
[Model: limits](Model.md#межі-та-порожні-категорії). These are acceptance
ceilings of the supported format and model, not a recommended payload size for
every MCU. Transport capacity, RAM, decoder construction complexity and the
time of a callback or encoding have budgets of their own. Compare them with
the real build.

C++20 and a supported reflection backend are needed for aggregate member
names. Do not mix configuration macros of different translation units. Do not
apply fast-math, finite-math-only or modes that remove NaN/infinity
semantics: the checked conversions rely on the IEEE rules, and some of these
build modes have compile-time diagnostics. The vendor delegate configuration
must also be the same for every consumer that uses delegate slots.

<a id="19-перевірка-прикладу-та-сила-performance-evidence"></a>

## 19. Checking the example and the strength of the performance evidence

Building from the repository root.

For the minimal native-only scenario:

```sh
g++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic-errors \
  -Ilib -Ilib/boost_pfr/include -Ilib/magic_enum \
  examples/user_guide/NativeOnly.cpp -o /path/to/artifacts/NativeOnly
/path/to/artifacts/NativeOnly
```

For the wider example with catalogs, a Model and encoded/codec operations:

```sh
g++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic-errors \
  -Ilib -Ilib/boost_pfr/include -Ilib/magic_enum \
  examples/user_guide/Native.cpp -o /path/to/artifacts/Native
/path/to/artifacts/Native
```

`/path/to/artifacts` is an existing results directory outside the source
tree. On Windows pick g++ from the Qt MinGW kit and an `.exe` executable; its
bin directory has to be in PATH at run time. Find the installed version and
toolchain on the machine at hand; do not carry over somebody else's absolute
path.

The example checks that the template APIs shown are accepted and runs
representative native/encoded operations. A successful host run confirms this
example; it is not a timing or stack measurement of firmware and does not
confirm the lifetime of an arbitrary application callback.

Native calls to a known target may be optimized into an ordinary direct C++
call; runtime IDs, slots, encoded boundaries and owning copies have a cost of
their own. The compiler codegen/stack receipts and H7S measurements for
specific fixtures are described in
[BorrowedNativeValues.md](../BorrowedNativeValues.md) and the
[evidence README](../../tests/resources/evidence/README.md). Borrowed results
remove the payload materialization from the corresponding encoded or native
view path, but promise neither the universally smallest time nor the smallest
total stack for any owner. Assertions, descriptor hashes or identical
instruction bytes are not by themselves a new hardware timing measurement.
Measure the application path you care about, with its callback,
synchronization, consumers and chosen compiler flags.

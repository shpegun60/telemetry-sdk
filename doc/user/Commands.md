# Commands: application actions and their result

[API Overview](APIOverview.md) · [Native reference](NativeApi.md) ·
[Native-only example](../../examples/user_guide/NativeOnly.cpp)

> **One form - a tree of groups, paths and handles.** In a Model of groups the
> same endpoint is declared inside `ts::group(...)` and called by its path:
> `ts::endpoint<model, "adc/Reset">` and then `.call()`, or `ts::call<model, "adc/Reset">()`. The path is the same on the device, in Static C++, in TS/JS and in the Dynamic
> client: [one operation in four places](APIOverview.md#одна-операція-в-чотирьох-місцях).
> The flat form with catalog tables, the public `makeId` and typed access by ID
> are [gone](APIOverview.md#прибрано): runtime IDs are handled by `model.fields()`,
> `model.commands()` and `model.services()`, and the catalogs mean exactly those. The signatures,
> results and lifetime rules of Field, Command and Service themselves do not depend on the form of the Model.

A `Command` opens an action: reset a counter, apply a complete configuration
block, select a channel, start saving, or hand work to the application's queue.
The callback returns `telemetry::CommandResult` - or nothing: a `void` callback
(for example an existing `void resetCounters() noexcept`) answers `Executed`
after it runs, and no wrapper is needed. A Command has no response payload; if
the reply must carry data, use a [Service](Services.md).

The Request is either absent or one ordinary aggregate struct. Its C++ members
define the shape of the canonical payload. Checking ranges, permitted modes, the
device state and whether the action can be done belongs to the callback. The
library creates no task, queue, asynchronous completion tracking or retry policy.

This is a reference for the current C++20 API. In the examples `ts` means
`namespace ts = telemetry;`. The common include is
[`<telemetry/Telemetry.hpp>`](../../lib/telemetry/Telemetry.hpp).
A declaration consists of a name and a binding; the application's semantics are
not written into the structural descriptor.

A native declaration or local table needs no Model or Workspace; catalogs add
global IDs. The public family headers are
[`<telemetry/command/CommandTable.hpp>`](../../lib/telemetry/command/CommandTable.hpp) and
[`<telemetry/command/CommandCatalogs.hpp>`](../../lib/telemetry/command/CommandCatalogs.hpp).
This does not remove the compile-time type and reflection validation or the
transitive headers; see [Native access dependencies](NativeApi.md).

For a runtime ID use `commands.call(id[, request])`: the result is a single
`CommandCallStatus` that covers the routing and the application outcome. The
static `call<Id>()`, the callback `CommandResult` and the low-level `callRaw` are
kept unchanged. The full description is in the [Flat runtime API](FlatNative.md).

<a id="1-повний-приклад"></a>

## 1. A complete example

The example shows an action with no request, one validated configuration
request, a global packed ID and encoded dispatch. The build requirements are the
same as in the [runnable guide examples](../../examples/user_guide/README.md).

```cpp
#include <telemetry/Telemetry.hpp>
#include <array>
#include <cassert>
#include <cstdint>

namespace ts = telemetry;

enum class Mode : std::uint8_t { Off, Measuring };
struct Configure {
    std::uint32_t periodMs;
    Mode mode;
};

struct Device {
    Configure config{10, Mode::Measuring};
    unsigned resets = 0;
    bool busy = false;

    ts::CommandResult reset() noexcept {
        ++resets;
        return ts::CommandResult::Executed;
    }

    ts::CommandResult configure(const Configure& next) noexcept {
        if (next.periodMs < 1 || next.periodMs > 1000 ||
            (next.mode != Mode::Off && next.mode != Mode::Measuring))
            return ts::CommandResult::InvalidValue;
        if (busy)
            return ts::CommandResult::Busy;
        config = next;
        return ts::CommandResult::Executed;
    }
};

inline Device device;
inline constexpr ts::CommandTable localCommands{
    ts::command<&Device::reset>("Reset", device),
    ts::command<&Device::configure>("Configure", device),
};
// The same Commands in a group of the device's Model: runtime IDs and encoded calls.
inline constexpr ts::Model model{ts::group("control",
    ts::command<&Device::reset>("Reset", device),
    ts::command<&Device::configure>("Configure", device))};
inline constexpr auto& commands = model.commands();

int main() {
    assert(localCommands.call<0>() == ts::CommandResult::Executed);
    assert(localCommands.call<1>(Configure{20, Mode::Measuring})
           == ts::CommandResult::Executed);
    assert(localCommands.call<1>(Configure{0, Mode::Off})
           == ts::CommandResult::InvalidValue);
    assert(device.config.periodMs == 20);

    constexpr auto configureId = ts::idOf<model, "control/Configure">();
    std::array<std::byte, ts::wireSize<Configure>> input{};
    std::array<std::byte, model.maxCommandScratch()> storage{};
    ts::Workspace workspace{storage};
    assert(ts::encode(Configure{30, Mode::Off}, input) == ts::CodecStatus::Ok);
    const auto result = model.commandIndex().executeEncoded(configureId, input, workspace);
    assert(result.dispatch == ts::DispatchStatus::Ok);
    assert(result.endpointStatus == ts::CommandResult::Executed);
    assert(device.config.periodMs == 30);
    assert(workspace.used() == 0);
}
```

The callback checks both members before it mutates anything. The codec accepts a
representable unknown `Mode` code, but the callback refuses it. The native and
encoded paths call the same business function and get the same application
status.

Complete runnable examples:
[Native.cpp](../../examples/user_guide/Native.cpp),
[Encoded.cpp](../../examples/user_guide/Encoded.cpp) and
[Device integration](../../examples/device_integration/README.md).

<a id="2-підтримувані-callback-signatures"></a>

## 2. Supported callback signatures

| Form | Signature | Native call |
| --- | --- | --- |
| No request | `CommandResult reset() noexcept` | `definition.call()` |
| Request by value | `CommandResult configure(Configure value) noexcept` | `definition.call(value)` |
| Request by const reference | `CommandResult configure(const Configure& value) noexcept` | `definition.call(value)` |
| Const owner method | `CommandResult Owner::check(const Query&) const noexcept` | A borrowed const owner, if the action allows a const method |
| Lvalue-qualified owner method | `CommandResult Owner::configure(const Configure&) & noexcept` | A borrowed live lvalue owner |

`Request` is deduced from the signature. A no-argument callback has
`Request = void` (`telemetry::Void` is an alias of `void`); an empty aggregate
request is still a struct, not Void. A Request struct may contain fixed scalars,
supported scoped enums, `std::array` and nested aggregates. A `std::array` or a
scalar as the whole request is not accepted: wrap it in a struct with a
meaningful member name.

The callback returns the exact `telemetry::CommandResult` by value, or `void`
for always `Executed`. Not supported: another result, such as `bool`, an integer
or a reference; two or more arguments; a mutable or rvalue reference request, a
pointer request, a volatile payload, a variadic callback, a volatile owner method
and an rvalue-qualified owner method. The request by value or by exact const
lvalue reference are the only shape forms. `noexcept` is asked for only where
exceptions are on ([`noexcept` and exceptions](NativeApi.md#noexcept-and-exceptions)).

Combine several business arguments into one request struct:
`struct Configure { std::uint32_t periodMs; Mode mode; };`. This is one
operation with one typed input. A Command does not interpret positional
parameter lists, JSON values or generic scalar containers.

<a id="3-усі-форми-declaration-і-target-storage"></a>

## 3. All declaration forms and target storage

The factory is `telemetry::command`; its result is `CommandDefinition<Binding>`.
The name and the inferred request shape stay unchanged when a slot is rebound.

| Form | Example | What is retained |
| --- | --- | --- |
| Known free function | `command<&resetFree>("Reset")` | The target in the binding type |
| Known owner method | `command<&Device::configure>("Configure", device)` | A borrowed object address and the method target |
| Owner wrapper | `command<&Device::configure>("Configure", std::ref(device))` | The borrowed underlying owner |
| Const owner wrapper | `command<&Device::check>("Check", std::cref(device))` | A borrowed const owner for a compatible const method |
| Rebindable owner | `command<&Device::configure>("Configure", ownerSlot)` | A borrowed `OwnerSlot<Device>` |
| Runtime function pointer | `command("Reset", &resetFree)` | A copy of the exact function pointer |
| Capture-free lambda | `command("Reset", []() noexcept { return ts::CommandResult::Executed; })` | A copy of the converted native function pointer |
| Named functor | `command("Configure", functor)` | A borrowed callable lvalue |
| Named capturing closure | `command("Configure", closure)` | A borrowed closure lvalue |
| Callable wrapper | `command("Configure", std::ref(closure))` | The borrowed underlying callable |
| Callable slot | `command("Configure", configureSlot)` | A borrowed stable slot address |

A direct owner is an actual live object or a compatible derived object. Pointer
and smart-pointer variables are not an owner binding; pass the checked
`*pointer` if the object's lifetime is guaranteed, or use an `OwnerSlot`.
Constness is preserved. A temporary object, a converting proxy and a temporary
capturing closure are rejected at the factory boundary. For Field and Command
explicit owner or callable type parameters are not used: the factory has to
deduce the actual argument category itself.

A runtime function pointer is copied; changing the source pointer variable after
the declaration does not change the target. A named callable is not copied. A
capture-free temporary lambda may be converted and stored as an exact pointer.
For an overloaded method choose it with an explicit member-pointer cast; wrap a
generic or overloaded functor in a typed lambda or pass it through an exact
callable slot. The callback and the pointer conversion must be nothrow.

The factory accepts no units, limits or default arguments: the range, unit, default and
decimals of the arguments are taken from the request struct's
`TypeReflection<Request>::limits` ([Value limits](ValueLimits.md)). The name is
a non-null, nonempty valid UTF-8 C string of bounded length. The name memory is
borrowed and immutable. An invalid factory name is a definition contract
violation: a constexpr diagnostic or a runtime `abort`. Duplicate names are
checked by the descriptor within the matching catalog, and the runtime command
lookup uses declaration positions.

### Ask before it runs

**It is no lock.** The device does not ask, does not know whether anybody was asked, and carries out every call that comes, whoever sends it.
`.ask()` guards against a slip of the hand on a Command that cannot be taken back:

```cpp
ts::command<&Device::reset>("Reset", device).ask("All settings go back to the factory's.")
ts::command<&Motor::trip>("Trip", motor).ask()                       // asked, without a sentence of the device's
ts::service<&selfTest>("SelfTest").ask("Ten seconds without readings.")
```

The descriptor says it, for the window that shows the device to ask with that sentence before it sends the call. The SDK's own clients give
your program the sentence and do not ask by themselves. The sentence is a literal of
at most 120 bytes of UTF-8 without a control character, in the language of the people who will read it; a longer one is a
build error.

Nobody is asked when the call comes from elsewhere, so what must not happen the device refuses itself:

- a program of your own asks only when you write it so: [what it reads](#what-a-program-reads-of-it);
- a [Modbus master](ModbusServer.md#commands-and-services) is not asked, and neither are a script and a client made with SDK 1.7.0 or an older one;
- where the device must refuse - the motor is turning, the settings are locked - its own callback does, with `CommandResult::Busy` or another
  answer, for a call from anywhere.

It takes the sentence twice and 7 bytes of flash, without a sentence 9 ([figures](../FlashCost.md)). It is part of the descriptor and of its fingerprint, also with
`TELEMETRY_VALUE_LIMITS` at 0: it is no limit of a value, and a device that leaves out its units to save flash does not stop asking because of it. It
[may still change](../ReleaseNotes.md#what-may-still-change).

#### What a program reads of it

| | |
| --- | --- |
| C++ | `schema.askBefore("motor/Reset")`: `asks` and `text` |
| JS | `ask` of a Command and a Service in the model: `{text}` where the device asks, `undefined` where it does not |
| Python | `'ask'` of a Command and a Service: `{'text': ...}`, or no such key |
| [Generated code](../codegen/CodeGenerator.md) | `device_api::motor::Reset_::ask` in C++, the sentence itself; `limits.motor.Reset.ask`, `{text}`, in JS/TS; only where the device asks |

The sentence may be empty, and the person is to be asked all the same. So look first whether anything is asked, then put words of your own in the place of a
missing sentence:

```js
if (command.ask && !confirm(command.ask.text || 'Run ' + command.name + '?'))
	return;
```

<a id="slot-signatures-та-bind-forms"></a>

### Slot signatures and bind forms

A no-request command slot has `CommandResult() noexcept`; a command with a
request has `CommandResult(Configure) noexcept` or
`CommandResult(const Configure&) noexcept`.

| Slot | Bind API / declaration | Ownership |
| --- | --- | --- |
| `OwnerSlot<Device>` | `slot.bind(device)`; `command<&Device::configure>("Configure", slot)` | A borrowed owner |
| `FunctionSlot<Signature>` | `slot.bind(&configureFree)`; `command("Configure", slot)` | An exact pointer snapshot |
| `ContextFunctionSlot<Signature>` | `slot.bind(callback, context)` | The callback's actual signature begins with `void*`; the context is borrowed |
| `DelegateRefSlot<Signature>` | `bind<&freeFunction>()`, `bind<&Device::configure>(device)`, `bind(namedCallable)` | A borrowed callable or owner, or a free function target |
| `DelegateSlot<Signature, Bytes, Align>` | `bind([&device](const Configure& r) noexcept { return device.configure(r); })` | An owned inline closure |

The default owned capacity is 32 bytes, the alignment `alignof(std::max_align_t)`.
Bind copies lvalue closures or moves rvalue closures; construction, movement,
destruction and invocation are nothrow. The target has to fit the inline storage;
an oversized target does not move to the heap. An owned closure does not own the
owners it captures by reference. All slots are noncopyable and nonmovable, and a
borrowed definition keeps the stable slot address.

All slots have `reset`, `available`, `explicit operator bool` and `get`. A
callable slot's `invoke` requires an engaged target; a safe endpoint call checks
availability first. Function and context snapshots are copied values; delegate
snapshots are views with no lifetime extension. Bind, reset and destruction must
be serialized with the call. An owned callback must not reset or replace its own
slot while it runs. The full overloads and signature resolution are in the
[runtime slots](../../lib/common/Slots.md).

<a id="4-commanddefinition-та-exact-native-call"></a>

## 4. CommandDefinition and the exact native call

| API | Type | Purpose |
| --- | --- | --- |
| `Request` | An aggregate type or `void` | The inferred native request |
| `name()` | `const char*` | The borrowed declaration name |
| `ask()`, `ask("sentence")` | `CommandDefinition` of another type | [Has the person asked](#ask-before-it-runs) before a client calls it |
| `call()` | `CommandResult` | Calls a no-request command |
| `call(request)` | `CommandResult` | The exact request type, category forwarded |

After stripping cv and ref, the argument type has to match `Request` exactly; an
implicit numeric or user-defined conversion to another struct is not accepted. A
const request lvalue and a request rvalue are allowed if the callback signature
is callable with them. A mutable request reference as a callback declaration is
not supported. A Command has no `read`, `write`, `readAs`, `writeAs` or
conversion call API.

The target is snapshotted once: the availability check and the invocation use the
same selected target. An empty slot, an empty owner slot, a null runtime function
pointer or a missing linked weak target returns native `Unavailable` without an
application callback. A direct known owner object gets no runtime null-owner
check: its lifetime is a precondition.

A native `call` returns the callback's status directly. Shape, arity and type
errors of a known native call give a compile-time diagnostic; they do not turn
into a runtime `ArgumentCountMismatch`. A callback may use this supported status
for its own application semantics. An encoded length mismatch, on the other hand,
is `DispatchStatus::InvalidPayload`.

<a id="5-tables-catalogs-id-та-traversal"></a>

## 5. Tables, catalogs, IDs and traversal

`CommandTable` stores distinct declarations in declaration order and generates
their erased rows. A local position is a zero-based integer or scoped enum.
`model.commands()` is the model's catalogs (the internal engine under the tree);
a group position is the pre-order position of a group in the tree.

| API | Result | Purpose |
| --- | --- | --- |
| `local.get<Position>()` | `const CommandDefinition&` | The exact declaration |
| `local.call<Position>()` | `CommandResult` | A no-request native action |
| `local.call<Position>(request)` | `CommandResult` | An exact typed native request |
| `local.call(position)`, `call(position, request)` | `CommandCallStatus` | The recommended runtime call with a single outcome |
| `local.callRaw(position)`, `callRaw(position, request)` | `NativeCallResult<CommandResult>` | Low-level: routing and application status separately |
| `model.commands().call(id)`, `call(id, request)` | `CommandCallStatus` | The recommended runtime packed-ID call |
| `model.commands().callRaw(id)`, `callRaw(id, request)` | `NativeCallResult<CommandResult>` | Low-level: routing and application status separately |
| `size()`, `empty()` | `size_t`, `bool` | The local entry count / the catalog group count |
| `data()`, `begin()`, `end()` | Borrowed row pointers | Erased iteration without execution |
| `operator[](i)` | `const CommandEntry&` / `const CommandCatalog&` | Unchecked; requires `i < size()` |
| `forEach(visitor)` | `void` | Typed traversal of all declarations in order |
| `forEachWhile(visitor)` | `bool` | Typed traversal until an exact-`bool` false |
| `model.commands().forEachEntry(visitor)` | `void` | The packed ID, the group name and the erased CommandEntry |
| `model.commands().forEachEntryWhile(visitor)` | `bool` | An erased walk until an exact-`bool` false |
| `visit(position_or_id, visitor)` | `bool` | Checked typed runtime selection |
| `model.commandIndex()` | `CommandIndex` | A copyable borrowed runtime index |

A local table has no `index()`. For local encoded access use the checked method
of the chosen `CommandEntry`; for a global external ID use
`model.commandIndex().executeEncoded`. There is no typed access by a compile-time
packed ID (`call<Id>()`): a path or a handle provides it.

`PackedId` is a u32: the high 16 bits are the group, the low 16 bits the entry.
`ts::idOf<model, "control/Configure">()` gives the group's second command.
Command, Field and Service have separate logical ID spaces: the same numeric ID
is allowed in different families, and the transport operation must select the
family. Endpoint names do not replace IDs. Reordering declarations changes the
identity.

In the static API an invalid position gives a diagnostic. The runtime global APIs
accept an integral packed ID, not a local scoped enum, and check the original
width before conversion: a negative ID and a value wider than u32 are refused.
There is no public `makeId`. `tryGroupOf`/`tryIndexOf` check the packed range and
return optional components; `groupOf`/`indexOf` require a valid range. Lookup
checks separately that the catalog and the row exist.

A local `forEach` accepts `visitor(definition)` or an optional typed
`operator()<Position>(definition)`. A global `forEach` accepts
`visitor(catalogName, definition)` or
`operator()<Group, Entry>(catalogName, definition)`. Both `visit`s pass only
`visitor(definition)`, without catalogName. The callback's return is ignored: a
boolean `visit` means selection, not execution success. Traversal by itself does
not call a command; a command runs only when your visitor calls
`definition.call`. `forEachWhile` supports the same typed visitor forms;
`forEachEntry` passes metadata and does not run the Command. A while-result of
true means a full walk, an empty table included, false a requested stop. Details:
[Tables and catalogs](../TablesAndCatalogs.md#обійти-definitions-або-metadata).

<a id="typed-call-з-runtime-id"></a>

### A typed call from a runtime ID

The recommended form returns one status:

```cpp
const Configure request{40, Mode::Measuring};
const ts::PackedId id = ts::idOf<model, "control/Configure">();
const auto status = commands.call(id, request);
assert(status == ts::CommandCallStatus::Executed);
assert(localCommands.call(0) == ts::CommandCallStatus::Executed);
```

`CommandCallStatus` keeps all defined application outcomes: `Executed`,
`Accepted`, `NotFound`, `Unavailable`, `ArgumentCountMismatch`, `InvalidValue`,
`Busy`, `Failed`; a routing mismatch adds `SignatureMismatch`. An invalid or
absent ID gives `NotFound`; a wrong Request or no-request form gives
`SignatureMismatch` before the callback. An empty compatible slot gives
`Unavailable`. An undefined numeric callback code maps to `Failed`; the low-level
`callRaw` below keeps its raw value. The `CommandResult` enum and the wire values
do not change. `Accepted` means the work was accepted, with no completion
established. Both runtime forms require an lvalue table or catalog and check the
width before narrowing. The detailed mapping rules are in the
[Flat runtime API](FlatNative.md).

<a id="low-level-routing-та-application-status"></a>

### Low-level routing and application status

`callRaw(position_or_id[, request])` selects the runtime Command and returns
`NativeCallResult<CommandResult>`. The request has to match the declared
`Request` exactly after stripping cv and ref; no conversions between structs or
numeric members are made. The form without a request can be applied only to
`Request = void`. A mismatch gives `SignatureMismatch` before the callback and
before the slot availability check.

For `Configure` from the first complete example the visitor can be replaced by a
direct runtime call. Before, the selection and the endpoint status were handled
separately:

```cpp
ts::CommandResult outcome = ts::CommandResult::NotFound;
const Configure request{40, Mode::Measuring};
const ts::PackedId id = ts::idOf<model, "control/Configure">();
const bool selected = commands.visit(id, [&](const auto& definition) {
    using Definition = std::remove_cvref_t<decltype(definition)>;
    if constexpr (std::is_same_v<typename Definition::Request, Configure>)
        outcome = definition.call(request);
    else
        outcome = ts::CommandResult::ArgumentCountMismatch;
});
```

All the generated visitor branches have to compile, so `if constexpr` separates
the exact request types. `selected == false` leaves `NotFound`; `selected ==
true` does not yet mean `Executed`. Traversal visitors need not be noexcept, but
the endpoint callback signatures must be.

The same operation through the stored low-level `callRaw`:

```cpp
const Configure request{40, Mode::Measuring};
const ts::PackedId id = ts::idOf<model, "control/Configure">();
const auto result = commands.callRaw(id, request);
assert(result.status() == ts::NativeCallStatus::Ok);
assert(result.hasValue());
assert(result.value() == ts::CommandResult::Executed);

const auto reset = localCommands.callRaw(0);
assert(reset.hasValue() && reset.value() == ts::CommandResult::Executed);
```

| `NativeCallStatus` | Meaning |
| --- | --- |
| `Ok` | The exact endpoint result was delivered; the application status is read through `value()` |
| `NotFound` | The position or ID is invalid at its original width, or the group or row is absent |
| `SignatureMismatch` | The row exists, but the exact Request or the no-request form does not match |

`result.hasValue()` means the `CommandResult` was delivered, not that it is
`Executed`. `Busy`, `InvalidValue` and `Unavailable` are kept in `result.value()`
when the selection is `Ok`; for example an empty declared slot gives `Ok +
Unavailable`. `value()` requires the selection `Ok`; `valueOrNull()` returns null
on a failure. The pointer points at the `CommandResult` that belongs to the outer
result: a named result has to live until the last use of the pointer.
`valueOrNull()` is available only for `&` / `const&`; the `&&` / `const&&`
overloads are explicitly deleted, also for an immediate-use call on a temporary.
`value()` keeps the earlier return categories and allows a move-out from an
rvalue result. For a Command it is usually enough to copy the small enum through
`auto outcome = result.value();`. The pointer guard is a compile-time restriction
and adds no runtime checks or storage. These native selection statuses are not
encoded dispatch or wire codes.

The local input accepts an integer or a scoped position enum; the packed ID is
integral. A negative or wide input is checked before narrowing. The methods
require an lvalue table or catalog; names, slots and owners keep their borrowed
lifetimes. `callRaw` runs synchronously and adds no queue or request ownership.

The typed `visit` remains the variant for several request types, custom result
handling or access to the definition. The static `call<Position/Id>` does not
change; encoded bytes are called through `executeEncoded`. Runnable coverage:
[NativeCalls.cpp](../../tests/core/ergonomics/NativeCalls.cpp).

`RootTypes` holds one request type per Command in declaration order, with `Void`
for commands without a request; repeats are kept. `RegistryRootTypes` removes the
repeats, keeping the first occurrence, and serves only as the Registry's
compile-time input. The catalog has both aliases; the positional roots cover all
groups. `staticSize` counts the rows of a local table or of a catalog group, and
`TypeStorage<Registry>` has a TypeId for every command. This is structural
metadata, not active requests. `model.view().commandTypeId(id)` returns the
optional request TypeId; a Void request has the registry's Void type. A TypeId
and a packed endpoint ID are different identities.

## 6. Encoded execution

The transport has to establish the boundary of the whole request first. Then pass
its canonical payload and a Workspace. The input payload contains no
library-owned operation, header or session: the application adapter handles those
fields. The byte contract is [WireV3](../WireV3.md); the receive and reply
example is the [TransportWalkthrough](TransportWalkthrough.md).

| API | Result | Meaning |
| --- | --- | --- |
| `CommandEntry::executeEncoded(input, workspace)` | `EncodedCommandResult` | The checked operation of one row |
| `CommandIndex::find(id)` | `const CommandEntry*` | Checked lookup; nullptr for an invalid or absent ID |
| `CommandIndex::executeEncoded(id, input, workspace)` | `EncodedCommandResult` | Lookup and checked execution |
| `CommandIndex::catalogs()`, `count()` | A catalog pointer, `uint32_t` | The borrowed catalogs and the group count |
| `executeCommandEncoded(modelView, id, input, workspace)` | `EncodedCommandResult` | The compiled erased Model adapter |

`CommandEntry` holds `name`, `requestWireBytes`, `scratchBytes`, `context` and the
raw `invoke` pointer. The raw pointer needs all the checks of the checked method;
application code should use `executeEncoded`. A hand-built index requires live
coherent catalog pointers and a count: the lookup does not validate their memory.
Index and table views borrow the backing storage.

The input length has to be exactly `requestWireBytes`; a no-request command
requires an empty input. An empty struct also has zero wire bytes, but the native
API still accepts a struct object. An invalid bool representation and an
unsupported byte length are refused before the target is invoked. The enum
dictionary does not filter representable unknown codes - the business callback
checks them.

A small decoded request is placed locally by the compile-time storage policy; a
large request uses an aligned Workspace lease. `scratchBytes` includes the
worst-case alignment, and `model.maxCommandScratch()` is enough for one operation
from a fresh Workspace. If scratch is needed, the input span must not overlap the
Workspace storage. The lease's lifetime is limited to the call; a callback that
puts work in a queue has to copy the request data it needs into its own storage.
It cannot keep a reference to the decoded request after it returns.

<a id="7-результати-й-порядок-handling"></a>

## 7. Results and the order of handling

| `CommandResult` | Code | Meaning |
| --- | --- | --- |
| `Executed` | 0 | The application did the action synchronously |
| `Accepted` | 1 | The application accepted the work, for example into its own queue; completion is not established |
| `NotFound` | 2 | A supported application outcome; the absence of a runtime index entry is separately dispatch NotFound |
| `Unavailable` | 3 | The native binding is unavailable or the application does not offer the action now |
| `ArgumentCountMismatch` | 4 | A supported callback outcome; native signature errors are compile-time errors |
| `InvalidValue` | 5 | Business validation refused the request |
| `Busy` | 6 | The application is busy now |
| `Failed` | 7 | The application's execution ended in failure |

| `DispatchStatus` | Code | Encoded meaning |
| --- | --- | --- |
| `Ok` | 0 | The callback status was delivered, an application refusal included |
| `NotFound` | 4 | An invalid or absent packed ID |
| `InvalidPayload` | 5 | A length, representation or scratch-overlap refusal |
| `BufferTooSmall` | 6 | A shared dispatch code; the Command payload API has no output span and does not produce it |
| `WorkspaceTooSmall` | 7 | No aligned storage for the decoded request |
| `InternalError` | 8 | The callback returned an undefined CommandResult code |
| `Unavailable` | 9 | The binding target was not resolved before the invocation |

`EncodedCommandResult` holds `dispatch` and `endpointStatus`; it has no response
bytes and no `written`. Check the dispatch first. Only `Ok` allows interpreting
endpointStatus. `Ok + Busy/InvalidValue/Failed` shows an application refusal, not
a codec failure. Definition and static calls and the low-level `callRaw` keep the
raw callback status; the flat runtime `call` applies the mapping to
`CommandCallStatus`. Encoded execution checks that the callback status is one of
the defined enumerators.

`Accepted` does not mean completion. Keep the queued request in
application-owned memory and open a separate Field or Service for progress or
result if one is needed. The library issues no ticket, does not wait for a worker
and does not turn Accepted into Executed.

A callback's execution is not a rollback transaction. If the callback has already
changed state before it returned `Failed` or an unknown status, the encoded
boundary does not roll those changes back. For a request to be all-or-nothing at
the application level, validate all members and the needed resources before the
first mutation.

<a id="8-lifetime-threads-та-повторні-запити"></a>

## 8. Lifetime, threads and repeated requests

The owner, the callable lvalue, the name memory, the slot, the local table and the
catalog have to stay alive at stable addresses. Local and catalog tables are
noncopyable and nonmovable; row contexts may point into a table-owned binding.
The borrowing `data`, `get`, traversal and `index` APIs require an lvalue table.
A copied ModelView or CommandIndex does not extend the backing lifetime.

A native request lives at least the whole call. An encoded decoded request lives
to the end of the operation; borrowed references are not carried into an
asynchronous queue. Bind and reset, owner mutation, calls and destruction have to
be externally serialized. The library adds no locks or deferred deletion.

One `call` means one attempt at running the callback. Repeating the same
canonical packet calls the command again. After a transport timeout the outcome
may be unknown: the request may have run while the reply never arrived.
Correlation, repeat suppression, sequence policy and reconnect behavior have to
be defined by your adapter. The Readiness/Bind from the
[structured protocol example](../../examples/structured_protocol/README.md) is an
optional transport-owned policy, not a state of the Command.

<a id="9-джерела-та-runnable-evidence"></a>

## 9. Sources and runnable evidence

- [CommandDefinition and the factories](../../lib/telemetry/command/Command.hpp).
- [CommandTable and CommandEntry](../../lib/telemetry/command/CommandTable.hpp).
- [CommandCatalogTable and CommandIndex](../../lib/telemetry/command/CommandCatalogs.hpp).
- [Native statuses](../../lib/telemetry/result/EndpointStatus.hpp),
  [encoded results](../../lib/telemetry/result/EndpointResults.hpp),
  [compiled adapter](../../lib/telemetry/model/Adapter.hpp).
- [Native.cpp](../../examples/user_guide/Native.cpp): free, method and callable
  bindings, exact requests, the global call and the typed visitor.
- [Encoded.cpp](../../examples/user_guide/Encoded.cpp): repeated command
  execution, a malformed-payload refusal and application counters.
- [Device.cpp](../../examples/device_integration/Device.cpp) and
  [Api.cpp](../../examples/device_integration/Api.cpp): business validation
  apart from the tables, framed packet assembly and complete request routing.
- [Fields](Fields.md) for current state and [Services](Services.md) for
  request/response and an application status with a data payload.

Authors: Ruslan Kovtun (shpegun60), codexAi. [MIT](../../LICENSE).

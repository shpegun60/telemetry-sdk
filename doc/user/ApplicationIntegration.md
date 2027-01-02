# Connecting telemetry to an existing application

[User guide](README.md) · [Documentation index](../README.md) · [API cheatsheet](API-CHEATSHEET.md)

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

> **One form - a tree of groups, paths and handles.** New code puts definitions
> in `ts::group(name, items...)`, mounts the branches in `Model{branches...}` and
> reaches endpoints through `ts::endpoint<model, "path">` and
> `ts::read/write/call<model, "path">()`
> ([Model: group tree](Model.md#group-tree-модель-із-файлів-гілок),
> [one operation in four places](APIOverview.md#one-operation-in-four-places)).
> The flat form with catalogs and a public `makeId` are [gone](APIOverview.md#gone);
> runtime IDs are handled by `model.fields()`, `commands()` and `services()`. The
> rules for owners, bindings, slots, validation and synchronization do not depend
> on the Model's form.

This route starts where the firmware already has objects with data and methods.
It explains where to declare the tables, who owns the data, how to choose a
binding and how to handle a result. For a first build read
[First integration](GettingStarted.md); for the whole list of signatures, the
[Native API](NativeApi.md).

The fragments below are not separate programs. `Device`, `Settings`,
`Snapshot`, `Query`, `Position`, `device`, `localFields`, `localServices` and
the catalogs `fields`, `commands`, `services` come from the complete
[Native.cpp](../../examples/user_guide/Native.cpp). Add the shorthand
`namespace ts = telemetry;` and the standard headers to your own file. Compare a
fragment with the matching part of the example; alternative declarations are
not meant to be pasted at once.

## Navigation

- [1. Set the boundary between a module and access to it](#1-set-the-boundary-between-a-module-and-access-to-it)
- [2. Build the objects in the order they live](#2-build-the-objects-in-the-order-they-live)
- [3. Choose a binding for an existing callback](#3-choose-a-binding-for-an-existing-callback)
- [4. If an object or callback appears after the table, use a slot](#4-if-an-object-or-callback-appears-after-the-table-use-a-slot)
- [5. Decide whether the caller gets a copy or borrows the data](#5-decide-whether-the-caller-gets-a-copy-or-borrows-the-data)
- [6. Check the application's values inside the callback](#6-check-the-applications-values-inside-the-callback)
- [7. Choose how to synchronize with the firmware's tasks](#7-choose-how-to-synchronize-with-the-firmwares-tasks)
- [8. Handle the result before using the data](#8-handle-the-result-before-using-the-data)
- [9. For a runtime ID use an explicit type or a typed visitor](#9-for-a-runtime-id-use-an-explicit-type-or-a-typed-visitor)
- [10. In traversal tell metadata from operations](#10-in-traversal-tell-metadata-from-operations)
- [11. For an enum with gaps, give its dictionary before the endpoint](#11-for-an-enum-with-gaps-give-its-dictionary-before-the-endpoint)
- [12. Close the declarations behind your module's facade](#12-close-the-declarations-behind-your-modules-facade)

## 1. Set the boundary between a module and access to it

Keep measurement, configuration and actions in the module that already runs
them. Telemetry calls its ordinary C++ methods synchronously, in the caller's
context. A table does not move into the measurement task by itself and does not
wait for a deferred action to finish.

| What to expose | What your module provides | Declaration |
| --- | --- | --- |
| A value to read | A getter `T()` or `const T&()` | Field |
| A value to read and write | A getter and a setter `WriteResult(T)` or `WriteResult(const T&)`, or `void` for always Applied | Field with a setter |
| An action without a data reply | `CommandResult()` or `CommandResult(Request)` / `CommandResult(const Request&)`, or `void` for always Executed | Command |
| A request with a reply | A method without arguments or with one Request, returning a Response or a result wrapper | Service |

Where exceptions are on, every endpoint callback must be `noexcept`
([`noexcept` and exceptions](NativeApi.md#noexcept-and-exceptions)). A Command's and a Service's Request,
when there is one, must be a supported aggregate struct. A Service's Response
with data is an aggregate too; an action without a payload may be `void`. A
number, a bool, an enum, `std::array` and a supported aggregate struct can be a
Field's value. Several parameters are joined in one Request:

```cpp
struct Query { std::uint16_t channel; };
// A method of Device in Native.cpp:
// ts::ServiceResult<Snapshot> query(const Query& request) const noexcept;
```

The module's interface stays usable from plain C++. Check the instrument's state
and whether a change is acceptable in that interface, so a local call and a call
through a transport get the same decision.

## 2. Build the objects in the order they live

A practical order: the application object → named callbacks and slots → local
tables → catalogs → the Model → the transport adapter. They are destroyed in the
reverse order, after every access has finished.

| Object | What it keeps | What must stay reachable |
| --- | --- | --- |
| `Device` and its data | The application's state | For as long as calls and borrowed outputs are used |
| A definition | A binding; a name's address | The owner, callable or slot of that binding |
| A local table | Definitions and records for runtime access | The owners, callables, slots and names they borrow |
| A catalog table | Groups referring to local tables | The named local tables themselves |
| `Model` | The tables of its groups and internal catalogs; the shared description of types | The `ts::group` branches, owners and slots |
| `ModelView`, Index, metadata view | Borrowed addresses | The tables and other objects the view was made from |

For firmware with a fixed set of modules it is convenient to put these objects
in one integration `.cpp`, in declaration order. String literals give names a
long enough life. When an object is created later, declare a slot before the
table and bind the object when the module starts - step 4 shows it.

```cpp
// Native.cpp builds the same endpoints with a larger group tree.
inline Device device;
inline constexpr ts::Model model{ts::group("meter",
    ts::field<&Device::readVoltage, &Device::writeVoltage>("Voltage", device))};
inline constexpr auto& fields = model.fields(); // runtime-ID access
```

This is a shortened model with one Field; the following fragments match the
endpoints in `Native.cpp`. Tables and slots cannot be copied or moved. Do not
build a view from a function's local table and do not return it from that
function. A `Model` takes named lvalue catalogs. It keeps no copy of all current
values: a getter runs when a caller asks for the value.

## 3. Choose a binding for an existing callback

When a function or method is known at compile time, pass it as a template
argument. When a function pointer is chosen at start-up, use the parameter form.
A named callable with its own state is passed as an lvalue and borrowed.

```cpp
auto freeField = ts::field<&readFree, &writeFree>("Free");
auto memberField = ts::field<&Device::readVoltage, &Device::writeVoltage>(
    "Voltage", device);
auto functionField = ts::field("RuntimeFunction", &readFree);
auto constantField = ts::field("Constant", []() noexcept -> std::uint32_t {
    return 42;
});

auto getter = [owner = &device]() noexcept -> float { return owner->readVoltage(); };
auto closureField = ts::field("Closure", getter);
```

In this local fragment `getter` must outlive `closureField` and every table the
Field goes into. Do not pass a temporary capturing lambda to a binding that
borrows it. A captureless lambda can safely give a function pointer; a lambda
with state needs a named lvalue or an owning slot. A Field bound straight to a
variable, `ts::field("Gain", gain)`, is in
[Fields bound to variables](FieldsBoundToVariables.md).

A method receives the real object, for example `device`, not a pointer to it.
`std::ref(device)` / `std::cref(device)` are supported too where the method
allows the matching const form; the wrapper does not extend the object's life.
For an overloaded or generic callable write a small adapter with explicit
parameters and a return type, so the endpoint's signature is unambiguous.

Commands and Services take the same binding forms:

```cpp
auto reset = ts::command<&Device::reset>("Reset", device);
auto query = ts::service<&Device::query>("Query", device);
```

## 4. If an object or callback appears after the table, use a slot

A slot lets you declare a stable table before a driver or module starts. The
endpoint's signature is already known; `bind` changes only the target.

| Slot | When to choose it | Who owns the target |
| --- | --- | --- |
| `OwnerSlot<Device>` | The method is known, the Device will be ready later | The application; the slot borrows the Device |
| `FunctionSlot<float() noexcept>` | A free function must be chosen | The slot keeps the function pointer |
| `ContextFunctionSlot<float() noexcept>` | A function pointer works with a separate context | The context is borrowed |
| `DelegateRefSlot<float() noexcept>` | A method or a named callable must be chosen without a copy | The owner or callable is borrowed |
| `DelegateSlot<float() noexcept, 32>` | The slot must keep its own closure | The slot owns the closure in its storage |

Declare the slots once, before the table, for example in the integration `.cpp`:

```cpp
ts::OwnerSlot<Device> owner;
ts::FunctionSlot<float() noexcept> function;
ts::ContextFunctionSlot<float() noexcept> context;
ts::DelegateRefSlot<float() noexcept> reference;
ts::DelegateSlot<float() noexcept, 32> owned;

const ts::FieldTable lateFields{
    ts::field<&Device::readVoltage>("Owner", owner),
    ts::field("Function", function),
    ts::field("Context", context),
    ts::field("Reference", reference),
    ts::field("Owned", owned),
};
```

Once `device` is ready, bind them:

```cpp
owner.bind(device);
function.bind(+[]() noexcept -> float { return 12.0f; });
context.bind(+[](void* pointer) noexcept -> float {
    return pointer ? static_cast<Device*>(pointer)->readVoltage() : 0.0f;
}, &device);
reference.bind<&Device::readVoltage>(device);
owned.bind([bias = 0.5f, owner = &device]() noexcept -> float {
    return owner->readVoltage() + bias;
});

const auto value = lateFields.read<0>();
owner.reset(); // The next lateFields.read<0>() returns an empty optional.
```

A `ContextFunctionSlot` has a signature without the context; the bound function
also receives a first `void*` argument. `reference.bind(getter)` can borrow the
named closure from step 3. `owned.bind(...)` copies an lvalue or moves an
rvalue closure; its size must fit the chosen `Bytes` and `Align`. There is no
heap fallback for a closure that is too large.

An owning slot owns its closure, and a captured `&device` is still a borrowed
object. All five slots have `available()`, `bind()` and `reset()`. An empty
getter gives an empty optional or view, a setter and a Command `Unavailable`, a
Service `ServiceStatus::Unavailable`. Changing the target does not change the
endpoint's type or ID.

Before a reset or rebind, stop new calls and wait for the current one to end. A
callback of an owning slot must not reset or replace its own slot while it runs.
The binding variants in detail are in the
[slot README](../../lib/common/Slots.md).

## 5. Decide whether the caller gets a copy or borrows the data

The callback's return type decides the result's policy. For a small value it is
convenient to return `T`. For a large object that is already ready and stable,
return `const T&`.

| Callback output | Field result | Service result |
| --- | --- | --- |
| `T` | `std::optional<T>` | `ServiceResult<T>` for an aggregate Response |
| `const T&` | `BorrowedValue<T>` | `BorrowedServiceResult<T>` for an aggregate Response |
| `ServiceResult<T>` | - | An owning response with a status |
| `BorrowedServiceResult<T>` | - | A borrowed response with a status |
| `void` / `ServiceResult<void>` | - | `ServiceResult<void>`, a status only |

In the complete example two getters read the same settings in different ways:

```cpp
const auto copy = localFields.read<Position::SettingsCopy>();
const auto view = localFields.read<Position::SettingsView>();
if (copy) {
    const Settings saved = *copy; // A separate copy.
    (void)saved;
}
if (view) {
    const Settings& current = view.value(); // The borrowed device.settings.
    (void)current;
}

const auto owning = localFields.readAs<Settings, Position::SettingsView>();
```

`readAs<T>` always returns an owning `optional<T>`, even for a borrowed getter.
Copying a borrowed result copies only the reference; it takes no snapshot and
does not extend the data's life. Do not return a reference to a callback's local
variable. Raw pointer and mutable `T&` outputs are not supported as an endpoint
payload. To give access to a ready object use `const T&`.

Mind the caller's memory: a large owning struct takes room in the native result
and may affect the stack. For an owning Service Response use
`ServiceResult<T>::successFrom(factory)` when you want to form the result
without a separate preliminary copy. For a borrowed response the caller must
keep the data stable until the last read, and the transport until encoding ends.

## 6. Check the application's values inside the callback

A supported C++ type does not mean the instrument accepts any of its values. In
`Native.cpp` the setter checks a finite value, the allowed range and the owner's
state **before** changing the data:

```cpp
ts::WriteResult Device::writeVoltage(float value) noexcept {
    if (!std::isfinite(value) || value < 0.0f || value > 300.0f)
        return ts::WriteResult::InvalidValue;
    if (busy) return ts::WriteResult::Busy;
    voltage = value;
    return ts::WriteResult::Applied;
}
```

This is an alternative form of defining a method already declared in `Device`,
not an additional definition over the example's inline method. For a
configuration struct, first check every field needed and their combinations;
apply the change only after success. A setter receives the same `T` or
`const T&` the getter defines. Validation, synchronization with the driver and
the rules for changing state belong to your module.

A Command must tell `Executed` from `Accepted`: the second means the owner took
the action, for example into its queue, but its completion is not yet
established. A Service can refuse without creating a Response:

```cpp
if (request.channel >= 3)
    return ts::ServiceResult<Snapshot>::failure(ts::ServiceStatus::InvalidArgument);
```

This fragment is part of `Device::query`. `Ok` must not be passed to
`failure(...)`. The allowed range, unit and default the client shows are options
of the declaration (`.range()`, `.unit()`, `.defaultValue()`,
[Value limits](ValueLimits.md)); they advise, and the setter still decides.
Persistence is not a parameter of this API.

## 7. Choose how to synchronize with the firmware's tasks

For each endpoint decide which task may call it and which changes the data.
Synchronize concurrent callbacks, data writes, and bind/reset and the target's
destruction. `noexcept` and a `const` method give no such protection.

| Situation in the application | Practical integration |
| --- | --- |
| One task makes every call and update | Call the table in that task; pass the received request to it |
| A getter must return a coherent small struct to another task | The owner copies it under its own lock and returns an owning aggregate |
| A large ready block must be exposed | Publish a stable snapshot; hold it for the whole borrowed read or encoding |
| A change runs only in the driver's task | The callback passes its own copy of the request through the application's queue and returns the right status |
| The module may stop or be replaced | Stop new calls, wait for the active ones, reset, then destroy the object |

An owning getter must also read its source struct coherently: copying during an
unprotected write by another task is not a correct snapshot. Reading several
Fields in a row may see different moments of measurement. If Voltage, Current
and the state must belong to one frame, form them in one `Snapshot` and expose
it as a Field or a Service Response.

For a borrowed getter, a lock released before `return` does not protect the
caller's further reading. A stable published object or an outside guard over the
whole operation is needed. `volatile` does not replace this rule. Move register
data and atomic storage into ordinary supported values in your module.

A callback with `const Request&` must not keep its address for a deferred
action. Copy the data needed into your own storage or queue. If a native
borrowed Response refers to the Request, the Request itself must live until the
Response is used. A temporary argument in `call(Query{0})` does not live that
long.

<a id="що-можна-викликати-з-переривання"></a>

### What may run in an interrupt

Nothing that runs getters or setters or encodes a reply. An interrupt only
collects bytes or a frame and queues them; the owner loop (a task or the main
loop) calls the rest.

| Call | From an interrupt | Why |
| --- | --- | --- |
| `Server::receive()`, `receiveFrame()`, `DeviceServer::receive()`, `receiveFrame()` | no | they run getters, setters and Commands and encode the reply |
| `BasicListEndpoint::pump()`, `SubscriptionEndpoint::pump()` | no | it reads the Fields it pushes |
| handles, `ts::read/write/call`, the tables' `read/write/call` | no | they run the application's callbacks; a guard with a mutex would deadlock |
| copying received bytes into your own ring buffer | yes | only the application's memory |
| `outgoing()` / `sent()` after DMA completes | no, in the owner loop | they change the same server's state |

`TELEMETRY_ASSERT_OWNER()` ([Config.hpp](../../lib/telemetry/Config.hpp)) runs
at the start of `receive()`, `receiveFrame()` and `pump()`. By default it is
empty and costs no byte. A project can define it in `telemetry_config.hpp` to
check where these calls run:

```cpp
#define TELEMETRY_ASSERT_OWNER() configASSERT(xPortIsInsideInterrupt() == pdFALSE)
```

## 8. Handle the result before using the data

```cpp
const auto measured = localFields.read<Position::Voltage>();
if (measured) {
    const float voltage = *measured;
    (void)voltage;
}

const auto written = localFields.write<Position::Voltage>(240.0f);
if (written == ts::WriteResult::Applied) {
    // The module applied the write.
}

const auto reply = localServices.call<1>(Query{0});
if (reply) {
    const Snapshot& snapshot = reply.value();
    (void)snapshot;
} else {
    const ts::ServiceStatus reason = reply.status();
    (void)reason;
}
```

An owning `ServiceResult<T>` reads `if (reply)` (the same as `hasValue()`) and
`status()`; it has no `*reply` or `reply->member`. Borrowed wrappers have
`bool`, `*` and `->`. `value()` needs a successful result; `valueOrNull()` gives
a nullable pointer without reading a missing payload.

| Operation | What to check |
| --- | --- |
| Field `read()` / `readAs()` | Whether there is a value; empty does not mean zero |
| A Field write | `Applied`; show `ReadOnly`, `InvalidValue`, `Busy`, `Unavailable`, `NotFound` apart |
| Command | `Executed` or `Accepted`; handle a refusal by its `CommandResult` |
| Service | `if (reply)` and the `ServiceStatus`; for a void response, `status()` |
| An encoded operation | First `dispatch`, then the endpoint's status and `written`, where they exist |

`visit(...) == true` means a definition was chosen, not that its operation
succeeded. Likewise `DispatchStatus::Ok` with an endpoint `Busy` means the
request reached the owner, which refused in the normal way. These levels are
told apart in [Transport and resources](TransportAndResources.md).

## 9. For a runtime ID use an explicit type or a typed visitor

When the endpoint is known at this point in the code, use a handle or a path
(`voltage.read()`, `ts::write<model, "meter/Voltage">(value)`). Runtime access is
for a generic editor, a dispatcher or an ID the user chose.

```cpp
const auto id = ts::idOf<model, "meter/Voltage">(); // or a runtime ID from a packet
const auto voltage = fields.readAs<double>(id);
const auto status = fields.writeAs(id, 240);
```

Numeric `readAs`/`writeAs` make a checked conversion, and structs and arrays
need the exact C++ type. A failed write conversion does not run the setter; the
setter still checks the application's rules. A runtime `readAs` returns empty
for a missing ID, an unavailable getter or an incompatible type or conversion.
`writeAs` returns a `WriteResult`.

For a runtime ID and a known exact Request use `commands.call(id, request)`;
the form without a Request is `commands.call(id)`. The result is one
`CommandCallStatus`. An owning Service is called with
`services.call<Response>(id[, request])`, a borrowed one with
`services.callBorrowed<Response>(id[, request])`; one `bool` or `hasValue()`
checks routing and application success. `Response = void` is supported in the
owning form. The Request and Response are not converted from another struct:
the exact native type and the matching owning or borrowed policy are needed.

For separate routing and application results there are Command `callRaw(...)`
and Service `callRaw<ServiceResult<Response>>(...)` / the borrowed result
wrapper. Local tables have the same forms with a position in place of a packed
ID. The whole contract is the [flat runtime API](FlatNative.md).

`visit` suits custom handling of several heterogeneous shapes. Here is an
alternative native call of only a Command with the Request `Query`:

```cpp
const auto runtimeId = ts::idOf<model, "control/Select">(); // Select in Native.cpp: 2:2.
ts::CommandResult result = ts::CommandResult::NotFound;
bool invoked = false;
const bool found = model.commands().visit(runtimeId, [&](const auto& definition) {
    using Definition = std::remove_cvref_t<decltype(definition)>;
    if constexpr (std::is_same_v<typename Definition::Request, Query>) {
        invoked = true;
        result = definition.call(Query{0});
    }
});
// found: the ID exists. invoked: this adapter supports its Request.
// result: the callback's reply, if invoked == true.
```

The visitor is compiled for each definition of the catalog; `if constexpr`
removes incompatible calls. For a Service check `Definition::Request` and
`Definition::Response` likewise, then read the chosen branch's result wrapper.
When the transport already has the Request's or Response's bytes, use the
encoded API from [Encoded.cpp](../../examples/user_guide/Encoded.cpp).

A global ID holds the group's position and the entry's position. Fields,
Commands and Services have separate ID spaces. Reordering groups or definitions
changes these positions; keep the order as part of the interface when an outside
consumer stores IDs.

## 10. In traversal tell metadata from operations

Range-for is for showing names and capabilities. `forEach` gives a concrete
definition with its C++ type, when you want to do the same thing with every
Field:

```cpp
std::size_t readable = 0;
localFields.forEach([&](const auto& definition) {
    const auto value = definition.read(); // The getter is called explicitly.
    if (value) ++readable;
});

for (const auto& catalog : fields) {
    for (std::uint32_t i = 0; i < catalog.count; ++i) {
        const char* name = catalog.entries[i].name;
        (void)name; // For example, add it to the application's list of endpoints.
    }
}
```

`forEach` itself reads no data and runs no Command or Service. Range-for does
not run callbacks either. A catalog's range-for walks its groups; the nested loop
their entries. Returning `false` from the visitor does not stop `forEach`. Do
not use a traversal of Commands as an automatic run of every action.

## 11. For an enum with gaps, give its dictionary before the endpoint

In `Native.cpp` the mode `Standby = 3000` lies outside the standard automatic
scan `-128..127`. An explicit specialization adds every code needed:

```cpp
namespace telemetry::reflection {
template <> struct EnumReflection<guide::Mode> {
    inline static constexpr auto entries = enumCodes<guide::Mode::Off,
        guide::Mode::Running, guide::Mode::Standby>();
};
}
```

This is the complete example's specialization; in your project declare it once
after the enum, before the first endpoint or model that uses the enum. For names
of your own there is `enumEntries(enumEntry(code, u8"Name"), ...)`; `guide::Label`
in the same example shows that form.

The dictionary describes the codes for a consumer. It does not reject other
numeric values of the underlying type by itself. When only certain modes are
allowed, the setter, Command or Service must check them explicitly. For a nested
struct and an enum the Model gathers the types reachable itself; no separate
hand-written list of member types is needed.

## 12. Close the declarations behind your module's facade

Other firmware modules often need two or three ordinary functions, not the type
of large heterogeneous tables. Keep the object, bindings, local tables, catalogs
and the Model in the integration `.cpp`. In the public header declare the
application types and functions needed; the `.cpp` calls the exact
`read/write/call` and returns its result.

The facade is also a convenient place for a rule like "every call only from this
task" or for an outside guard over a whole borrowed or encoded operation. If it
gives a `ModelView` to a transport, the backing tables must live until that
transport is done. Returning a view does not transfer ownership.

In the complete [device integration](../../examples/device_integration/README.md)
[Api.hpp](../../examples/device_integration/Api.hpp) declares the ordinary
functions `app::api::readPeriod`, `writePeriod`, `readDisplay` and
`writeDisplay`. [Api.cpp](../../examples/device_integration/Api.cpp) keeps the
group `device` and calls handles (`period.read()`, `period.write(value)`). A
consumer includes `Api.hpp`:

```cpp
std::uint32_t period = 0;
if (app::api::readPeriod(period)) {
    const auto result = app::api::writePeriod(period);
    // Handle the WriteResult in the application's code.
    (void)result;
}
```

`onCompletePacket` in the same facade serves runtime packets, and
`StreamReceiver::feed` keeps framing apart from the declarations. Every binding
form and result is already in [Native.cpp](../../examples/user_guide/Native.cpp);
connecting a packet adapter is in [Encoded.cpp](../../examples/user_guide/Encoded.cpp).
The commands to build and run the ready programs are in the
[examples README](../../examples/user_guide/README.md).

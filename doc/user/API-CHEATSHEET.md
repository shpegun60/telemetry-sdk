# API: a quick cheat sheet

[User guide](README.md) · [Documentation index](../README.md) · [API cheatsheet](API-CHEATSHEET.md)

[Fields](Fields.md) · [Commands](Commands.md) · [Services](Services.md) ·
[Tables and catalogs](../TablesAndCatalogs.md) · [Model](Model.md) ·
[Codec and Workspace](CodecAndWorkspace.md) · [Resources](Resources.md) ·
[Descriptor and Values](DescriptorAndValues.md) · [Flat runtime API](FlatNative.md)

`namespace ts = telemetry;` is assumed below. The group-tree fragments use the
named objects of [group_tree](../../examples/group_tree/README.md); the
fragments of the [Runtime ID](#runtime-id) section take the model's catalogs;
[Native.cpp](../../examples/user_guide/Native.cpp) is built on the group tree.
Every callback is `noexcept` where exceptions are on
([the switch](NativeApi.md#noexcept-and-exceptions)); owners, names and slots outlive the Model.

One operation on the device, in Static C++, in TS/JS and in the Dynamic client
is summarized in [the API Map's table](APIOverview.md#one-operation-in-four-places).

## Navigation

- [Create: the group tree](#create-the-group-tree)
- [Paths and handles on the device](#paths-and-handles-on-the-device)
- [The same paths in the clients](#the-same-paths-in-the-clients)
- [Type names](#type-names)
- [Runtime ID + bytes - transport or backend](#runtime-id--bytes---transport-or-backend)
- [Which traversal](#which-traversal)
- [Results and memory](#results-and-memory)
- [Standalone codec](#standalone-codec)
- [Files](#files)
- [Runtime ID: model.fields(), commands(), services()](#runtime-id)

<a id="створити"></a>

## Create: the group tree

```cpp
// A definition: a name + a binding; it goes straight into ts::group.
ts::field<&Device::readVoltage, &Device::writeVoltage>("Voltage", device); // void setter: always Applied
ts::field<&Device::borrowSettings>("Settings", device); // const T& output
ts::field("Gain", gain).range(0, 10).unit("V/V");        // bound to a variable; the range is only shown
ts::setting<0, 10>("Gain", gain).unit("V/V");            // the range is shown and kept: outside it InvalidValue
ts::setting<0, 3000, &Motor::speed, &Motor::setSpeed>("Speed", motor); // the same; outside it the setter is not called
ts::command<&Device::reset>("Reset", device);            // void reset() means always Executed
ts::service<&Device::query>("Query", device);

// A branch file: one expression, no tables or IDs; groups nest.
inline constexpr auto branch = ts::group("adc",
    ts::group("channel1", ts::field<&gain<0>, &setGain<0>>("Gain")),
    ts::field<&config, &setConfig>("Config"),
    ts::command<&reset>("Reset"),
    ts::service<&calibrate>("Calibrate"));

// The composition file: the Model from branches.
inline constexpr ts::Model model{adc::tlm::branch, metrology::tlm::branch};
```

A Field's Value: bool / number / enum / `std::array` / a supported aggregate.
A Command's and a Service's Request: none, or one aggregate `T` / `const T&`.
A Service's Response: an aggregate or void. The callback checks business
limits. `ts::group(name, items...)` takes subgroups, Fields, Commands and
Services in any mix and can mount another branch.

<a id="group-tree-шляхи-й-handles"></a>

## Paths and handles on the device

```cpp
// Handles are declared after the Model, in the composition file; the path is checked here.
inline constexpr auto gain1 = ts::endpoint<model, "adc/channel1/Gain">;
inline constexpr auto rate = ts::endpoint<model, "adc/Config.rateHz">; // a member: read() only
inline constexpr auto reset = ts::endpoint<model, "adc/Reset">;

gain1.read();          // std::optional<float>
gain1.write(2.5f);     // WriteResult; whole Fields only
rate.read();           // the whole Field's getter, returns the member
reset.call();          // a Command / Service with native arguments
gain1.id;              // PackedId, the same as ts::idOf<model, "adc/channel1/Gain">()

ts::read<model, "adc/Status.raw[1]">();     // one-off access without a handle
ts::write<model, "adc/Config">(newConfig);
ts::call<model, "adc/Calibrate">(Reference{1.25f});
model.idOf<"adc/channel1/Gain">();          // consteval PackedId
```

A path: `group/.../endpoint`, then `.member` and `[i]`. Names in the tree have no
`/ . [ ] \` and are unique within their group. A wrong path, a member written or
a call on a Field is a build error; a handle is empty and compiles to the same
code as the internal typed access by ID. The flat
`Model{fields, commands, services}` and a public `makeId` are
[gone](APIOverview.md#gone).
[Model: group tree](Model.md#group-tree-модель-із-файлів-гілок).

## The same paths in the clients

```cpp
// Static C++: the generated device over a DeviceClient (ClientBindings.hpp).
device_api::client::Device device{client}; // the client's type is deduced
device.read<"adc/Config">(cb);                        // cb: noexcept, Result<T>
device.write<"adc/Config">(config, cb);               // or write(config) without a callback
device.call<"adc/Reset">();
device.call<"adc/Calibrate">(device_api::types::adc::Reference{1.25f}, cb);
auto gain1 = device.adc.channel1.Gain;                // a handle; the same as
auto same = device_api::client::endpoint<"adc/channel1/Gain">(device);
gain1.read(cb);                                       // gain1.id() - PackedId

// Dynamic C++: the path is resolved against the descriptor at run time.
auto gain = client.endpoint("adc/channel1/Gain").handle;
gain.read(cb);                                        // cb: DynamicResult
client.endpoint("adc/Config.rateHz").handle.read(cb); // a member: the whole Field is read
client.endpoint("adc/Calibrate").handle.call(requestBytes, cb);

// Qt: ConnectionSession, values as QVariant, through the session's queue.
session.endpoint("adc/Config.rateHz").read(cb);       // toVariant(result.value)
session.endpoint("adc/Rate").write("1000", cb);       // a number, text, an enum's name
// ... with one shape of answer, in words (doc/user/QtByName.md):
session.endpoint("adc/Rate").read<int>(this, [this](const auto& rate) {
    if (rate) show(rate.value()); else say(rate.problem());
});
session.watch({"adc/Ua", "adc/Ub"}, Options::every(100), onValues); // pushed, decoded
```

```ts
// TS/JS: the generated bindDevice(client); TS checks the path and the value's type.
const device = bindDevice(client);
const config = (await device.read('adc/Config')).value;
await device.write('adc/Config', {...config, rateHz: 2000});
await device.call('adc/Reset');
const gain1 = device.adc.channel1.Gain;               // the same as device.endpoint('adc/channel1/Gain')
// Dynamic JS: the same names.
await dynamicClient.endpoint('adc/Config.rateHz').read();
```

The Static client has no member path: read the Field and take the member. A
wrong path is a build error (C++), a type error (TS) or the refusal
`No endpoint at path "..."` (JS, Dynamic, Qt).
[The generated and Dynamic clients' handles](../codegen/GeneratedNamesAndHandles.md),
[QtConnectionSession](../client/QtConnectionSession.md),
[a client without the SDK](ReadingAFieldByHand.md).

## Type names

```cpp
namespace adc { struct Config { /* ... */ }; }   // in the descriptor: adc::Config

template<>
struct telemetry::reflection::TypeReflection<Spectrum<4>> {
    static constexpr auto name = telemetry::reflection::typeName("metrology::Spectrum4");
    // or noTypeName(): remove the name
};

// The project's telemetry_config.hpp: no names; the descriptor stays v3.1, without names.
#define TELEMETRY_TYPE_NAMES 0
```

A name is the nearest scope and the type's name; unique in the descriptor.
Hosts older than v3.1 refuse a named descriptor: rebuild the host, regenerate
the static SDK or turn the names off.
[Fields: type names](Fields.md#8-імена-типів-у-descriptor).

<a id="d-runtime-id--bytes--transportbackend"></a>

## Runtime ID + bytes - transport or backend

```cpp
ts::readFieldEncoded(model.view(), id, output, workspace);
ts::writeFieldEncoded(model.view(), id, input, workspace);
ts::executeCommandEncoded(model.view(), id, input, workspace);
ts::callServiceEncoded(model.view(), id, input, output, workspace);
```

The ID comes from a packet; the path gives a known endpoint's ID:
`ts::idOf<model, "adc/Config">()`. The alternative is
`model.fieldIndex()/commandIndex()/serviceIndex()` and their
`readEncoded/writeEncoded/executeEncoded/callEncoded`. Check the dispatch, the
endpoint's status and the committed byte count. The transport first separates a
whole packet from UART or TCP chunks. [Encoded.cpp](../../examples/user_guide/Encoded.cpp)
shows a ready adapter without files; `tcp::DeviceServer` does all of it for the
SDK's hosts.

## Which traversal

| Need | API | What you get |
| --- | --- | --- |
| Runtime metadata of every endpoint | range-for | `FieldEntry` / `CommandEntry` / `ServiceEntry` |
| The concrete definitions of every endpoint | `forEach` | A typed definition |
| One concrete definition by a runtime ID | `visit` | A typed callback, a bool found / not found |
| One concrete definition at compile time | `get` | A const reference to the definition |
| Files | range-for | A lazy borrowed `FileView` |

## Results and memory

| Getter / callback / call form | Native result |
| --- | --- |
| Field `T` | `optional<T>` |
| Field `const T&` | `BorrowedValue<T>` |
| Command | `CommandResult` |
| Service `Response` / `ServiceResult<Response>` | `ServiceResult<Response>` |
| Service `const Response&` / `BorrowedServiceResult<Response>` | `BorrowedServiceResult<Response>` |
| Service void | `ServiceResult<void>` |
| Command runtime `call` | `CommandCallStatus` |
| Owning Service runtime `call<Response>` | `ServiceCallResult<Response>` |
| Borrowed Service runtime `callBorrowed<Response>` | `BorrowedServiceCallResult<Response>` |
| Low-level Command runtime `callRaw` | `NativeCallResult<CommandResult>` |
| Low-level Service runtime `callRaw<Result>` | `NativeCallResult<Result>` |

`readAs<T>` is always an owning copy. A borrowed result borrows an existing const
object, which must stay alive and stable. Check a callback or static owning
`ServiceResult` with `if (reply)` (an explicit `bool`, the same as
`hasValue()`) and `status()`; this wrapper has no `*` or `->`, the payload is
reached with `value()`. The flat `ServiceCallResult` supports an explicit
`bool` and one `value()` too.

In the low-level API, `NativeCallResult::hasValue()` means the exact endpoint
result was delivered. For a Service it does not mean the inner `hasValue()` or
application success: check `result.value().status()` and
`result.value().hasValue()` before the payload. `valueOrNull()` is safe on a
selection failure too. Final-storage `successFrom(factory)` adds no move or copy
of the wrapper or response; an owning result holds the payload's bytes, and the
caller chooses the storage. The borrowed lifetime rules are the same.

The encoded default local budget is 32 B; larger objects use a caller-owned
`Workspace`. A sufficient bound for one operation is `model.maxScratch()`, and
`ts::WorkspaceStorage<model.maxScratch()>` owns such bytes. Synchronization and
the leases' LIFO lifetime are the caller's. The library core allocates no heap.

## Standalone codec

The fragments below use an already declared supported `Config`, `bytes` and a
caller-owned `workspace`; the complete program is
[Codec.cpp](../../examples/user_guide/Codec.cpp).

```cpp
Config existing{};
const auto status = ts::decode(bytes, existing); // No Workspace.
auto decoded = ts::decode<Config>(bytes, workspace); // Scoped Decoded<Config>.
if (decoded)
    use(decoded.value()); // Reference valid only while decoded lives.
```

The third, low-level form `decode(bytes, lease, pointer)` is unchanged. An
existing object changes only after every length, overlap and representation
check. `Decoded<T>` is immobile, and its accessor on an rvalue is deleted; the
Workspace and the bytes outlive the result. All results and leases on one
Workspace release LIFO, and a failed result may hold its reservation until it
is destroyed. [Every signature and status](CodecAndWorkspace.md).

## Files

```cpp
constinit const auto fs = resource::filesystem(
    resource::file("/settings.bin", settingsProvider));
for (auto file : fs) {
    const auto path = file.path(); // No provider call.
    const bool readable = file.readable(); // No provider call either.
    const auto info = file.stat(); // An explicit size() call.
}
auto result = fs[0].read(cursor, output);
auto reply = resource::protocol::process(fs.view(), packet, response);
```

A provider: an exact `size() const noexcept` and `read(cursor, Output) const noexcept`
and/or `write(cursor, Input, final) noexcept`. Paths and providers are borrowed.
`BytesFile` borrows a stable byte array or span. The index is the position in
the array; the cursor is opaque u64 provider state. The filesystem creates no
directories or storage by itself.

**Views borrow:** a `FileSystemView` the descriptor array, a `FileView` one
descriptor, a `ModelView` the runtime catalogs and types, a `BorrowedValue` a
const T. A `FileSystem` owns only its descriptor array; a `Model` borrows the
named catalogs and builds a structural registry, and does not store all live
values.

The whole cookbook: [Native API](NativeApi.md) ·
[Transport and resources](TransportAndResources.md) · [Every example](../../examples/user_guide/README.md).

<a id="runtime-id"></a>

## Runtime ID: model.fields(), commands(), services()

A handle's `handle.id` or `ts::idOf<model, "path">()` gives a known endpoint's
ID; an ID from a packet arrives as a number. Runtime-ID access and traversal go
through the model's catalogs; compile-time access is the path and the handle
above:

```cpp
const auto& fields = model.fields();
const auto& commands = model.commands();
const auto& services = model.services();

localFields.read<Position::Voltage>();   // a local table, without a Model
localFields.write<Position::Voltage>(240.0f);
```

A local Position is an index in a local table; a global ID is a packed u32
group/entry (16/16). There is no public `makeId` and no typed access by a
compile-time ID (`fields.read<id>()`) ([gone](APIOverview.md#gone)).

<a id="b-typed-traversal--усі-definitions"></a>

### B. Typed traversal - every definition

```cpp
localFields.forEach([]<std::size_t I>(const auto& field) {
    using T = typename std::remove_cvref_t<decltype(field)>::Value;
    // I and T are known to the compiler; call field.read() explicitly.
});
fields.forEach([]<std::size_t G, std::size_t I>(
                   std::string_view group, const auto& field) {
    // The concrete definition and the group's name; G and I are the group's and
    // the entry's positions (PackedId = G << 16 | I).
});
```

**`forEach` itself runs no getter, Command or Service.**

<a id="c-runtime-id-typed-definition"></a>

### C. Runtime ID, typed definition

The recommended runtime calls, each with one outcome:

```cpp
const auto configured = commands.call(ts::idOf<model, "device/Configure">(), Configure{device.settings});
const auto reset = localCommands.call(0); // CommandCallStatus; no request.
const auto snapshot = services.call<Snapshot>(ts::idOf<model, "device/Snapshot">(), Query{0});
if (snapshot) {
    const Snapshot& response = snapshot.value();
    (void)response;
}
const auto settings = services.callBorrowed<Settings>(ts::idOf<model, "device/Settings">(), Query{0});
const auto ping = services.call<void>(ts::idOf<model, "device/Ping">());
```

`CommandCallStatus` covers the application's outcomes and the runtime's
`NotFound` / `SignatureMismatch`; `Accepted` does not mean completion. A Service
result has one `hasValue()` / explicit `bool`, true only on routing and
application success, and one `value()` for the payload. `status()` is a
`ServiceCallStatus`; a nonvoid `valueOrNull()` returns null on any refusal. A
borrowed response is reached only as `const T&`; `void` has a success-only
`value()` without a payload and no `valueOrNull()`.
[The whole mapping and the lifetime rules](FlatNative.md).

Take an owning pointer through a named result: `snapshot.valueOrNull()`. For
`ServiceCallResult<T>` the accessor is allowed only on `&` / `const&`, and
`&&` / `const&&` are deleted, an immediate-use temporary included. The pointer
lives no longer than the result; `std::move(snapshot).value()` stays available
for a move-out. A borrowed temporary pointer is fine while the backing object
is alive. The protection adds no runtime checks.

Typed visitors, Field access and the low-level calls:

```cpp
fields.visit(id, [](const auto& field) { /* concrete definition */ });
commands.visit(id, [](const auto& command) { /* typed branch */ });
services.visit(id, [](const auto& service) { /* typed branch */ });

// Field: a known To or the exact structural type, without a visitor.
fields.readAs<double>(id);
fields.writeAs(id, 240);
localFields.readAs<double, Position::Voltage>();

// Low-level Command: routing and the CommandResult apart.
const auto configured = commands.callRaw(ts::idOf<model, "device/Configure">(), Configure{device.settings});
const auto reset = localCommands.callRaw(0); // No request.

// Low-level Service: the exact result wrapper and the exact request type.
const auto snapshot = services.callRaw<ts::ServiceResult<Snapshot>>(ts::idOf<model, "device/Snapshot">(), Query{0});
const auto settings = services.callRaw<ts::BorrowedServiceResult<Settings>>(ts::idOf<model, "device/Settings">(), Query{0});
const auto ping = services.callRaw<ts::ServiceResult<void>>(ts::idOf<model, "device/Ping">()); // No request/payload.
```

Numeric `As` conversions are checked; structs and arrays need the exact C++
type. The low-level Command `callRaw` returns `NativeCallResult<CommandResult>`;
the Service `callRaw<Result>`, `NativeCallResult<Result>`. The Request and the
Service result wrapper must match the declaration exactly; no conversions are
made. The input's width is checked before narrowing, and the table or catalog
must be an lvalue. `NativeCallStatus` is `Ok`, `NotFound` or
`SignatureMismatch`. The last two refusals do not run the endpoint. `Ok`
delivers the application's result, `Busy` and `Unavailable` included. A typed
`visit` with `if constexpr` stays the alternative for different shapes; the
encoded API handles byte payloads. The whole runnable coverage:
[NativeCalls.cpp](../../tests/core/ergonomics/NativeCalls.cpp).

# The runtime native API and convenient traversal

[API Overview](APIOverview.md) · [Guide](README.md) · [Fields](Fields.md) · [Commands](Commands.md) ·
[Services](Services.md) · [Runtime without nested results](FlatNative.md) · [Catalogs](../TablesAndCatalogs.md) ·
[The complete runnable program](../../examples/user_guide/Ergonomics.cpp)

> **One form - a tree of groups, paths and handles.** In a Model of groups the
> same endpoint is declared inside `ts::group(...)` and called by its path:
> `ts::endpoint<model, "adc/Config">` then `.read()`, or
> `ts::read<model, "adc/Config">()`. The path is the same on the device, in
> Static C++, in TS/JS and in the Dynamic client:
> [one operation in four places](APIOverview.md#one-operation-in-four-places).
> The flat form with catalog tables, a public `makeId` and typed access by ID are
> [gone](APIOverview.md#gone): runtime IDs are handled by `model.fields()`,
> `model.commands()` and `model.services()`, and the catalogs here mean those.
> The signatures, results and lifetime rules of Fields, Commands and Services do
> not depend on the Model's form.

This page gathers the usual operations that need no typed visitor of your own.
They all work with the current tables, positional IDs and bindings; the encoded
wire v3 and the ownership rules stay shared. The native access below needs no
Model or Workspace objects. A start with local tables is
[NativeOnly.cpp](../../examples/user_guide/NativeOnly.cpp); the complete public
headers and dependencies are in the [Native reference](NativeApi.md).

## Choose an API by task

| Need | API | Result |
| --- | --- | --- |
| Read and explicitly copy or convert | `fields.readAs<T>(id)` | `optional<T>` |
| The same, with the reason of a refusal | `fields.readAsResult<T>(id)` | `FieldReadResult<T>` |
| A const view of an existing value | `fields.readBorrowed<T>(id)` | `BorrowedValue<T>` |
| Explicitly convert the input and write a Field | `fields.writeAs(id, value)` | `WriteResult` |
| Run a Command with a native Request | `commands.call(id, request)` | `CommandCallStatus` |
| Call an owning Service | `services.call<Reply>(id, request)` | `ServiceCallResult<Reply>` |
| Borrow a Service's response | `services.callBorrowed<Reply>(id, request)` | `BorrowedServiceCallResult<Reply>` |
| A Service without a response payload | `services.call<void>(id[, request])` | `ServiceCallResult<void>` |
| Read a Command's routing and application status apart | The low-level `commands.callRaw(id, request)` | `NativeCallResult<CommandResult>` |
| Read a Service's routing and application result apart | The low-level `services.callRaw<Result>(id, request)` | `NativeCallResult<Result>` |
| Walk typed definitions until a stop | `table.forEachWhile(visitor)` | `bool`: the whole walk |
| Walk flat erased rows with their IDs | `catalogs.forEachEntry(visitor)` | `void` |
| The same, until a stop | `catalogs.forEachEntryWhile(visitor)` | `bool`: the whole walk |

For a local table a local position is passed instead of a packed `id`, a scoped
position enum included. The existing `call<Position/Id>()`,
`read<Position/Id>()`, `readAs`, `writeAs`, `forEach` and `visit` keep their
contracts. A Field's `readAs/readAsResult/writeAs` allow only the documented
checked numeric conversions or the exact structural T. Command and Service
dispatch instead needs the exact Request, Response and ownership; similar
structs or conversion members do not make signatures compatible. These are
different operations, not one generic system of implicit conversions.

## A runtime call with one result

```cpp
const auto status = commands.call(id, Configure{25});
auto response = services.call<Reply>(queryId, request);
if (response)
    use(response.value());
else
    report(response.status());

auto config = services.callBorrowed<Big>(configId, request);
if (config)
    use(config.value());
```

For a no-request endpoint leave the request argument out. Owning and borrowed
Service results have one `hasValue()` / explicit `bool` and one `value()`:
success means successful routing **and** application success. `status()` gives
a `ServiceCallStatus`, and `valueOrNull()` returns null on any refusal. `void`
has a success-only `value()` without a payload and no `valueOrNull()`.
`CommandCallStatus` covers the application's outcomes, `NotFound` and
`SignatureMismatch`; `Accepted` does not establish completion.

The request, the response and the owning or borrowed policy must match exactly;
a mismatch does not run the callback. The facade adds no owning response copy or
move and no heap. A borrowed `value()` gives a `const T&` with the same lifetime
and synchronization rules. The complete statuses and a runnable example are in
the [flat runtime API](FlatNative.md).

## Low-level native routing and application result

These forms give separate access to routing and the application's outcome. For
an ordinary runtime call use the flat API above.

```cpp
auto r = commands.callRaw(id, Configure{25});
if (r.status() == telemetry::NativeCallStatus::Ok) {
    const telemetry::CommandResult outcome = r.value();
    // outcome may be Executed, Accepted, Busy, Unavailable and so on.
}
```

`NativeCallStatus` has three values:

| Status | Meaning | Callback |
| --- | --- | --- |
| `Ok` | The exact endpoint result was delivered | The binding was resolved |
| `NotFound` | An invalid or absent position or packed ID | Not called |
| `SignatureMismatch` | The row exists, but the Request or Result differs | Not called |

The outer result's `hasValue()` means the **endpoint's result** was delivered,
not that the application's action succeeded. An empty slot returns the outer
`Ok` with the inner `CommandResult::Unavailable` or
`ServiceStatus::Unavailable`.

For a Service the Result is given explicitly, ownership included:

```cpp
auto owning = services.callRaw<telemetry::ServiceResult<Reply>>(id, request);
auto borrowed = services.callRaw<telemetry::BorrowedServiceResult<Big>>(id, request);
auto noPayload = services.callRaw<telemetry::ServiceResult<void>>(notifyId);
```

These are three separate cases; the row needed must match the exact Request and
Result. Different structs of the same shape are not interchangeable; there are
no numeric conversions in `call<Reply>` and `callRaw`. For a Command without a
Request use `commands.callRaw(id)`.

`NativeCallResult<Result>::successFrom(factory)` constructs the Result directly
in its final union storage. A failure constructs no Result. A large owning
result still takes its size in the caller's chosen storage: a native call hides
no heap or Workspace. For large responses the callback keeps
`ServiceResult<T>::successFrom(factory)`; the encoded storage budget is
unchanged. An explicit copy or move of a result by the user stays an explicit
copy or move. Any pointer to an owned payload needs a live named result.
`ServiceResult`, `NativeCallResult`, `FieldReadResult` and the owning flat
Service result have an lvalue-only `valueOrNull()`: the `&&` / `const&&`
overloads are deleted. An owning Field's `operator->()` has the same limit, even
for an immediate-use temporary expression. Keep the result, check success, then
take the pointer or use the arrow. `value()` and the Field's `operator*()` keep
their return categories and the rvalue move-out; the reference obtained does
not extend the lifetime. This is a source contract with no extra runtime checks
or storage. Borrowed wrappers do not own the outside T: their temporary pointer
access stays fine under the backing object's lifetime contract. The pointer
levels are explained in [Services](Services.md#low-level-exact-runtime-callraw),
an owning Field's lifetime in
[Fields](Fields.md#runtime-borrowed-read-та-причина-відмови).

## A borrowed Field and the reason an owning read failed

```cpp
auto config = fields.readBorrowed<Config>(id);
if (config)
    use(config.value());

auto result = fields.readAsResult<std::uint16_t>(id);
if (!result.hasValue())
    report(result.status());
```

`readBorrowed<T>` needs the exact declared `T` and a getter with `const T&`. A
runtime mismatch or an owning getter gives an empty view **before the getter**;
static selection has a diagnostic. There are no conversions, no object copy and
no Workspace lease. A view does not extend a lifetime and takes no snapshot: a
change by the owner changes the data seen.

`readAsResult<T>` returns an owning result; its status:

| Status | Reason |
| --- | --- |
| `Ok` | The value was obtained |
| `NotFound` | No such position or ID |
| `TypeMismatch` | The structural types are incompatible |
| `Unavailable` | The getter or binding is unavailable |
| `ConversionFailed` | The checked numeric conversion was refused |

The getter runs once. A type mismatch is checked before availability; on a
failure `T` is not constructed. The wrapper reserves room for an owning `T`, so
for a large existing object use the borrowed form when a copy is not needed.

## Traversal with IDs, and a stop

```cpp
fields.forEachEntry([](telemetry::PackedId id, std::string_view group,
                       const telemetry::FieldEntry& row) {
    show(id, group, row.name);
});

bool completed = fields.forEachWhile([](std::string_view group,
                                        const auto& definition) -> bool {
    return inspect(group, definition); // false ends the whole walk.
});
```

Flat callbacks receive metadata rows, not typed definitions or live values. The
same `forEachEntry`/`forEachEntryWhile` are in `FieldIndex`, `CommandIndex` and
`ServiceIndex`: for example, `model.view().fields.forEachEntry(visitor)`. The
order is group, then row; the packed ID is made of these positions. Empty groups
are skipped. The walk itself runs no getter, Command or Service.

`forEachWhile` keeps ordinary callbacks and the optional `<Position>` or
`<Group, Position>` forms of the typed visitor. The callback must return exactly
a `bool`. A `true` result means the whole walk, `false` a requested stop; an
empty table gives `true`. A stop ends runtime invocation, but every typed branch
is still instantiated. The existing `forEach` goes on ignoring the callback's
result.

## The sizes of caller-owned buffers

This is a separate question of **encoded or transport** access, not a
requirement of the native API above. `Model::maxCommandRequestWireSize()`,
`maxServiceRequestWireSize()`, `maxServiceResponseWireSize()` and
`maxScratch()` and their compile-time and runtime contracts are in the
[Model API](Model.md#model-api). They describe one operation without transport
framing; nested operations need a separate simultaneous storage budget. For
resource envelopes use the constants and builders of the
[resource client API](../../lib/resource/protocol/README.md#bounded-client-api).

## Checks

The [ergonomic runner](../../tests/core/ergonomics/README.md) checks native
selection, borrowing, numeric refusals, strict traversal callbacks, resource
client parsing, 128 and 256 targets, and individual ARM stack frames for large
responses. ARM compile and disassembly are not a measurement of cycles on a
board.

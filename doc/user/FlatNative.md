# Runtime Command/Service: one result

[API Overview](APIOverview.md) · [Guide](README.md) · [Commands](Commands.md) · [Services](Services.md) ·
[The complete runnable program](../../examples/user_guide/FlatNative.cpp)

> **One form - a tree of groups, paths and handles.** In a Model of groups the
> same endpoint is declared inside `ts::group(...)` and called by its path:
> `ts::call<model, "adc/Reset">()` and `ts::call<model, "adc/Calibrate">(request)`.
> The path is the same on the device, in Static C++, in TS/JS and in the Dynamic
> client: [one operation in four places](APIOverview.md#one-operation-in-four-places).
> The flat form with catalog tables, a public `makeId` and typed access by ID are
> [gone](APIOverview.md#gone): runtime IDs are handled by `model.fields()`,
> `model.commands()` and `model.services()`, and the catalogs here mean those.
> The signatures, results and lifetime rules of Fields, Commands and Services do
> not depend on the Model's form.

When the ID is known only at run time and the native Request and Response are
known in C++, use these forms. A visitor, double `value()` and a separate
routing result are not needed for an ordinary call. One verb per kind: `call`
for a Command, `call<Reply>` for a Service's owning reply, `callBorrowed<Reply>`
for a borrowed one, and `callRaw` for the exact native result with its routing
(API-2, decided 11 December 2026; `callAs` is gone).

```cpp
auto response = services.call<Reply>(id, request);
if (response)
    use(response.value());
else
    log(response.status());

auto config = services.callBorrowed<Config>(configId);
if (config)
    use(config.value());

auto status = commands.call(commandId, SetPeriod{100});
```

These are fragments; the declarations, callbacks and assertions are in the
program above. The public include: `<telemetry/Telemetry.hpp>`. An endpoint ID
follows the same rules: a local table takes a position, global catalogs a packed
`u32` ID. This native API needs no Model or Workspace objects. Minimal local
declarations are in [NativeOnly.cpp](../../examples/user_guide/NativeOnly.cpp);
the public headers and the compile-time type and reflection dependencies in the
[Native reference](NativeApi.md).

## Call forms

| Task | Local table | Global catalogs | Result |
| --- | --- | --- | --- |
| A Command with a Request | `call(position, request)` | `call(id, request)` | `CommandCallStatus` |
| A Command without a Request | `call(position)` | `call(id)` | `CommandCallStatus` |
| An owning Service | `call<Reply>(position, request)` | `call<Reply>(id, request)` | `ServiceCallResult<Reply>` |
| An owning Service without a Request | `call<Reply>(position)` | `call<Reply>(id)` | `ServiceCallResult<Reply>` |
| A borrowed Service | `callBorrowed<Reply>(position, request)` | `callBorrowed<Reply>(id, request)` | `BorrowedServiceCallResult<Reply>` |
| Borrowed without a Request | `callBorrowed<Reply>(position)` | `callBorrowed<Reply>(id)` | `BorrowedServiceCallResult<Reply>` |
| A Service without a response payload | `call<void>(position[, request])` | `call<void>(id[, request])` | `ServiceCallResult<void>` |

A Service's Response is an exact unqualified aggregate struct or `void`, by the
[Service rules](Services.md). The Request is exact too: similar structs are not
interchangeable, and there is no implicit numeric conversion. A wrong Request,
Response or ownership returns `SignatureMismatch` before the callback. Borrowed
`void`, raw pointers, cv-qualified and reference template arguments are not
supported. Negative and wide IDs are checked before narrowing; an invalid or
absent ID gives `NotFound`. Runtime calls need an lvalue table or catalog; on an
rvalue one they do not compile.

## Service result

| Method | Owning | Borrowed |
| --- | --- | --- |
| `status()` | `ServiceCallStatus` | `ServiceCallStatus` |
| `hasValue()`, explicit `bool` | Routing **and** application success | Routing success **and** a present successful const view |
| `value()` | `T&`, `const T&`, `T&&`, `const T&&` by the result's category | `const T&` |
| `valueOrNull()` | `T*` for `&`, `const T*` for `const&`; null on failure; `&&` / `const&&` deleted | `const T*`, null on failure; a temporary view is fine under the outside lifetime contract |
| `value_type` | `T` | `T` |

`value()` needs a successful result; breaking the precondition ends in `abort`.
`void` has a `value()` that checks success but creates no object; there is no
`valueOrNull()`. `hasValue()` for `void` means the operation succeeded, not that
an artificial payload exists.

| `ServiceCallStatus` | Reason | Callback |
| --- | --- | --- |
| `Ok` | The endpoint found, the exact signature, application success | Called, or the binding resolved successfully |
| `NotFound` | An invalid or absent ID | Not called |
| `SignatureMismatch` | The Request, Response or ownership does not match | Not called |
| `Unavailable` | An empty compatible slot or an application refusal | May be absent |
| `Busy` | The application is busy now | The application's outcome |
| `InvalidArgument` | The application rejected the request | The application's outcome |
| `Failed` | The application's operation failed | The application's outcome |

`Busy`, `Unavailable`, `InvalidArgument` and `Failed` always have
`bool == false` and `hasValue() == false`. The application's own statuses are
not rewritten; the facade only shows the shared native outcome. These enum
values are not wire codes.

## Command status

`commands.call(id, request)` returns the enum `CommandCallStatus`:

| Status | Meaning |
| --- | --- |
| `Executed` | The application finished the action |
| `Accepted` | The application took the work; its completion is not yet established |
| `NotFound` | The ID was not found, or the callback returned the application's NotFound |
| `SignatureMismatch` | The Request shape or the no-request form does not match; the callback is not called |
| `Unavailable` | The binding or slot is unavailable, or the application refused |
| `ArgumentCountMismatch` | The callback returned that application outcome |
| `InvalidValue`, `Busy`, `Failed` | The matching application outcomes |

An undefined numeric `CommandResult` gives `Failed` in the flat form. The
low-level `callRaw` keeps the raw application code. `CommandResult`, its
numeric values and the encoded statuses are unchanged. The flat enum is not
serialized by itself and does not establish completion for `Accepted`. A `void`
Command callback is always `Executed`.

## Memory and lifetime

The facade keeps the existing nested result in its final member storage.
`fromNative(factory)` constructs it with no intermediate owning response and no
extra move or copy of `T`. The owning result still holds `sizeof(T)` of data:
the caller chooses where a large result lives. An ordinary automatic variable
may take that much stack; the encoded Workspace policy does not apply to a
native result. A callback for a large owning response goes on using
`ServiceResult<T>::successFrom(factory)`.

A pointer from an owning `ServiceCallResult<T>` can be taken only from an
lvalue result. Keep the result in a named variable and keep it alive until the
pointer's last use:

```cpp
auto response = services.call<Reply>(id, request);
const Reply* reply = response.valueOrNull();
if (reply)
    use(*reply); // response is still alive.
```

`services.call<Reply>(id, request).valueOrNull()` does not compile: the `&&`
and `const&&` overloads are deleted. That includes an immediate-use expression
that might have fit in a temporary's lifetime. The prohibition is a check of the
source contract, with no runtime checks and no change of storage or layout. It
does not extend a named result's lifetime: the pointer becomes invalid when the
result is destroyed or loses its payload. For an owning move-out,
`std::move(response).value()` stays available; `value() &&` and
`value() const&&` are unchanged.

The borrowed facade keeps only a view and a status, and does not copy, move or
destroy `T`. The owner and the borrowed response must live until the view's last
use; synchronization stays the application's responsibility. A view is not a
snapshot. If the callback returns a reference to the Request, the Request itself
must live long enough too: use a named request rather than a temporary for a
persisted view. `services.callBorrowed<Config>(configId).valueOrNull()` stays
allowed: destroying the temporary wrapper does not destroy the outside
`Config`. The pointer can be used only while the backing object is alive and
access to it is synchronized.

Both forms use the existing indexed O(1) dispatch. DTOs of the same shape are
still not the same C++ type. The descriptor, TypeIds, the fingerprint, wire v3
and the static and encoded paths do not change.

## The detailed API

```cpp
auto detailed = services.callRaw<telemetry::ServiceResult<Reply>>(id, request);
if (detailed.status() == telemetry::NativeCallStatus::Ok) {
    const auto applicationStatus = detailed.value().status();
    // Routing and application outcomes are reached apart.
}
```

`callRaw<BorrowedServiceResult<T>>()`, Command `callRaw(id[, request])`, the
static `call<Id>()`, `NativeCallResult`, `ServiceResult` and
`BorrowedServiceResult` keep routing, application statuses and ownership. The
flat overloads do not convert a Result into a payload: the exact wrapper and the
payload overload are chosen unambiguously by the name.

The owning wrappers `ServiceResult<T>`, `NativeCallResult<T>` and
`FieldReadResult<T>` have the same lvalue-only `valueOrNull()` guard: `&&` /
`const&&` are deleted. An owning Field's `operator->()` is not available on an
rvalue result either. The guard deliberately rejects an immediate-use temporary
pointer access too, with no runtime checks and no storage or layout change. For
a named result the payload's lifetime still matters. `value()` and the Field's
`operator*()` keep their return categories and the mutable rvalue move-out; a
reference from them does not extend the result's lifetime. The outer
`NativeCallResult<BorrowedServiceResult<T>>::valueOrNull()` points at the owned
inner wrapper, not at the outside T. The two pointer levels and examples are in
[Services](Services.md#low-level-exact-runtime-callraw).

The [flat runner](../../tests/core/ergonomics/README.md) checks the status mapping,
ownership, lifetime, large responses and the rvalue refusals of every form. ARM
compile, disassembly and individual frames are kept apart from device cycle
measurements.

Authors: Ruslan Kovtun (shpegun60), codexAi. [MIT](../../LICENSE).

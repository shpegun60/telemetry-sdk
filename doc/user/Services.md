<a id="services-typed-request-response-і-application-status"></a>

# Services: typed request, response and application status

[API Overview](APIOverview.md) · [Native reference](NativeApi.md) ·
[Native-only example](../../examples/user_guide/NativeOnly.cpp)

> **One form: a tree of groups, paths and handles.** In a Model built from
> groups, the same endpoint is declared inside `ts::group(...)` and called by
> its path: `ts::call<model, "adc/Calibrate">(adc::Reference{1.25f})` or the
> handle `calibrate.call(request)`. The path is the same on the device, in
> Static C++, in TS/JS and in the Dynamic client:
> [one operation in four places](APIOverview.md#одна-операція-в-чотирьох-місцях).
> The flat form with catalog tables, a public `makeId` and typed access by ID
> was [removed](APIOverview.md#прибрано): runtime IDs are handled by
> `model.fields()`, `model.commands()` and `model.services()`, and catalogs
> label exactly those. The signatures, results and lifetime rules of Field,
> Command and Service themselves do not depend on the shape of the Model.

A `Service` exposes an application operation with a response: get a snapshot,
query a channel's data, read a large cached block, check a state or compute a
result from a single request. A callback takes no request or one aggregate
struct; the response is likewise an aggregate struct or Void.

A definition and the static `call<Id>()` return an owning
`ServiceResult<Response>` or a borrowed `BorrowedServiceResult<Response>`. For
a runtime ID, `call<Response>(id[, request])` or
`callBorrowed<Response>(id[, request])` is recommended: one result with a
shared native status; see the [Flat runtime API](FlatNative.md). In callbacks
and in the encoded API the application status is kept apart from the encoded
routing/codec status. The same callback serves a direct native call and a
transport adapter; a Service keeps no connection, session or retry state.

This is a reference for the current C++20 API. In the examples, `ts` means
`namespace ts = telemetry;`. The general include is
[`<telemetry/Telemetry.hpp>`](../../lib/telemetry/Telemetry.hpp). For current
state without a request see [Fields](Fields.md); for an action with only a
status see [Commands](Commands.md).

A native definition or local table needs no Model or Workspace; native global
IDs add catalogs. The public family headers are
[`<telemetry/service/ServiceTable.hpp>`](../../lib/telemetry/service/ServiceTable.hpp) and
[`<telemetry/service/ServiceCatalogs.hpp>`](../../lib/telemetry/service/ServiceCatalogs.hpp).
The supported DTO and reflection requirements stay in force; the
[Native reference](NativeApi.md) explains the transitive dependencies.

<a id="1-повний-приклад-owning-та-borrowed-responses"></a>

## 1. A complete example of owning and borrowed responses

The example uses three response forms and an exact encoded query. The build
requirements are the same as in the
[runnable guide examples](../../examples/user_guide/README.md).

```cpp
#include <telemetry/Telemetry.hpp>
#include <array>
#include <cassert>
#include <cstdint>

namespace ts = telemetry;

struct Query { std::uint16_t channel; };
struct Reply {
    std::uint32_t sequence;
    std::uint16_t gain;
};

struct Device {
    Reply cached{7, 100};
    bool busy = false;
    unsigned pings = 0;

    Reply snapshot() const noexcept { return cached; }
    const Reply& latest() const noexcept { return cached; }
    void ping() noexcept { ++pings; }

    ts::ServiceResult<Reply> query(const Query& request) const noexcept {
        if (request.channel >= 3)
            return ts::ServiceResult<Reply>::failure(ts::ServiceStatus::InvalidArgument);
        if (busy)
            return ts::ServiceResult<Reply>::failure(ts::ServiceStatus::Busy);
        return ts::ServiceResult<Reply>::success({cached.sequence, cached.gain});
    }
};

inline Device device;
inline constexpr ts::ServiceTable localServices{
    ts::service<&Device::snapshot>("Snapshot", device),
    ts::service<&Device::query>("Query", device),
    ts::service<&Device::latest>("Latest", device),
    ts::service<&Device::ping>("Ping", device),
};
// The same Services in a group of the device's Model: paths, runtime IDs, encoded calls.
inline constexpr ts::Model model{ts::group("device",
    ts::service<&Device::snapshot>("Snapshot", device),
    ts::service<&Device::query>("Query", device),
    ts::service<&Device::latest>("Latest", device),
    ts::service<&Device::ping>("Ping", device))};
inline constexpr auto& services = model.services();

int main() {
    const auto owned = localServices.call<0>();
    assert(owned.hasValue() && owned.value().sequence == 7);
    const auto borrowed = localServices.call<2>();
    assert(borrowed && borrowed.valueOrNull() == &device.cached);
    assert(localServices.call<3>().status() == ts::ServiceStatus::Ok);
    assert(device.pings == 1);

    constexpr auto queryId = ts::idOf<model, "device/Query">();
    const auto rejected = ts::call<model, "device/Query">(Query{9});
    assert(rejected.status() == ts::ServiceStatus::InvalidArgument);
    assert(!rejected.hasValue());

    std::array<std::byte, ts::wireSize<Query>> input{};
    std::array<std::byte, ts::wireSize<Reply>> output{};
    std::array<std::byte, model.maxServiceScratch()> storage{};
    ts::Workspace workspace{storage};
    assert(ts::encode(Query{1}, input) == ts::CodecStatus::Ok);
    const auto result = services.index().callEncoded(queryId, input, output, workspace);
    assert(result.dispatch == ts::DispatchStatus::Ok);
    assert(result.endpointStatus == ts::ServiceStatus::Ok);
    assert(result.written == output.size());
    assert(workspace.used() == 0);
}
```

A plain `Reply` return automatically becomes a successful owning result. A
plain `const Reply&` becomes a successful borrowed result. A plain `void`
becomes `ServiceResult<void>::success()`. An explicit wrapper callback keeps
the application refusal: `query` can return `Busy` or `InvalidArgument` with
no response object at all.

Runnable examples with broader coverage:
[Native.cpp](../../examples/user_guide/Native.cpp),
[Encoded.cpp](../../examples/user_guide/Encoded.cpp),
[browser payload tools](https://github.com/shpegun60/telemetry-ux/blob/a336b8c2984d5adf235b0791b545a37d3da3cc8b/examples/structured_client/README.md).

<a id="2-request-та-response-shapes"></a>

## 2. Request and response shapes

| Part | Supported form | Meaning |
| --- | --- | --- |
| No request | `Response operation() noexcept` | `Request = void`, native `call()` |
| Request by value | `Response operation(Request value) noexcept` | An exact struct request |
| Request by const reference | `Response operation(const Request& value) noexcept` | An exact struct request without a writable reference |
| Owning plain response | `Reply operation() noexcept` | Normalized to `ServiceResult<Reply>` with Ok |
| Borrowed plain response | `const Reply& operation() noexcept` | Normalized to `BorrowedServiceResult<Reply>` with Ok |
| Owning status wrapper | `ServiceResult<Reply> operation(const Query&) noexcept` | The callback sets the status and the owning payload |
| Borrowed status wrapper | `BorrowedServiceResult<Reply> operation(const Query&) noexcept` | The callback sets the status and the borrowed view |
| No response | `void operation() noexcept` | `ServiceResult<void>` with Ok |
| Status-only response | `ServiceResult<void> operation(const Query&) noexcept` | Success or refusal without a payload |

`Request` and `Reply` are ordinary supported aggregate structs with fixed
scalars, supported scoped enums, `std::array` or nested aggregates. A scalar
or an array as the whole request or response is not allowed: wrap it in a
struct, for example `struct Measurement { float voltage; };` or
`struct Samples { std::array<float, 16> values; };`. The no-request /
no-response `telemetry::Void` is an alias of `void`. An empty struct remains a
struct, although its wire payload may have zero bytes.

Not supported are pointers, a mutable or rvalue-reference request, a volatile
payload, two or more arguments, a variadic callback, a volatile owner method, an
rvalue-qualified owner method, a mutable-reference or rvalue-reference response,
and a reference to a result wrapper. `noexcept` is asked for only where exceptions
are on ([`noexcept` and exceptions](NativeApi.md#noexcept-and-exceptions)). A result wrapper has to be returned exactly by value: `ServiceResult<Reply>` or
`BorrowedServiceResult<Reply>`. A plain response has to be an unqualified
`Reply`, an exact `const Reply&`, or void.

`std::optional<Reply>` is not a service outcome protocol. Turn an application
optional into `ServiceResult<Reply>::success` / `failure` inside the callback.
`CommandResult` is not a replacement for the service status; use
`ServiceResult<void>` for an operation with an application refusal and no
response.

The exact Request type is checked on a native call: no implicit conversion to
another aggregate is made. A Service has no `readAs`, no `writeAs` and no
generic numeric request conversion. Do the conversion or validation you want
in the application adapter before forming the Request.

<a id="3-усі-declaration-та-binding-forms"></a>

## 3. All declaration and binding forms

The factory `telemetry::service` creates a `ServiceDefinition<Binding>` with
the Request/Response inferred. A name plus a binding is a complete endpoint
declaration.

| Form | Example | Target/lifetime |
| --- | --- | --- |
| Known free function | `service<&queryFree>("Query")` | The exact function in the binding type |
| Known owner method | `service<&Device::query>("Query", device)` | A borrowed actual owner |
| Const owner | `service<&Device::query>("Query", constDevice)` | A compatible const method |
| Owner wrapper | `service<&Device::query>("Query", std::cref(device))` | A borrowed underlying object |
| Rebindable owner | `service<&Device::query>("Query", ownerSlot)` | A borrowed `OwnerSlot<Device>` |
| Runtime function pointer | `service("Query", &queryFree)` | The exact pointer copied into the binding |
| Capture-free lambda | `service("Ping", []() noexcept {})` | The converted function pointer, copied |
| Named functor | `service("Query", functor)` | A borrowed callable lvalue |
| Named capturing lambda | `service("Query", closure)` | A borrowed closure lvalue |
| Callable wrapper | `service("Query", std::ref(closure))` | A borrowed underlying callable |
| Callable slot | `service("Query", querySlot)` | A borrowed stable slot address |

A method owner may be the exact object or a compatible derived object; a
cv/base adjustment creates no temporary. Pointer and smart-pointer variables
are not accepted as an owner: pass a checked live `*pointer` or an
`OwnerSlot`. A temporary owner, a proxy conversion to an owner and a temporary
capturing callable cannot become a borrowed endpoint. The Service factory also
has separate guards for an explicit owner type and for braced arguments;
prefer ordinary deduction.

A const owner or callable keeps its constness: the binding has to be callable on
the actual object. Lvalue-qualified methods are supported. An overloaded method needs an exact member pointer chosen. An
ordinary class callable must have an unambiguous signature; a generic or
overloaded callable can
resolve against the exact slot signature or be wrapped in a typed lambda
adapter. A runtime pointer is copied: changing the source pointer variable
does not rebind the definition.

Name storage is borrowed and immutable. A non-null, non-empty, valid UTF-8
name has to fit the string ceiling. An invalid factory name is a constexpr
construction diagnostic or a runtime `abort`, not a ServiceStatus. The
descriptor checks duplicate names within the respective scopes; native and
encoded endpoint lookup uses positions. The factory adds no units, limits or
defaults: the range, unit and default of a request come from
`TypeReflection<Request>::limits` ([Value limits](ValueLimits.md)).

`.ask("Ten seconds without readings.")` after it is no lock: the device answers every call that comes. It says in the description that a
person is to be asked before a client calls the Service, as [before a Command](Commands.md#ask-before-it-runs).

<a id="slot-форми-для-різних-response-contracts"></a>

### Slot forms for different response contracts

The signature can be `Reply(const Query&) noexcept`,
`ServiceResult<Reply>(const Query&) noexcept`, `const Reply&() noexcept`,
`BorrowedServiceResult<Reply>() noexcept`, `void() noexcept` or
`ServiceResult<void>(const Query&) noexcept`. A slot does not change the
declared return contract.

| Slot | Bind API | Ownership |
| --- | --- | --- |
| `OwnerSlot<Device>` | `bind(device)`; `service<&Device::query>("Query", slot)` | A borrowed owner |
| `FunctionSlot<Signature>` | `bind(&queryFree)` | The exact native function pointer |
| `ContextFunctionSlot<Signature>` | `bind(callback, context)` | An extra first `void*` callback argument; a borrowed context |
| `DelegateRefSlot<Signature>` | `bind<&freeFunction>()`, `bind<&Device::query>(device)`, `bind(namedCallable)` | A borrowed owner/callable or a free target |
| `DelegateSlot<Signature, Bytes, Align>` | `bind([&device](const Query& q) noexcept { return device.query(q); })` | An owned bounded inline closure |

The default owned capacity is 32 bytes; the default alignment is
`alignof(std::max_align_t)`. An owning bind copies an lvalue closure or moves
an rvalue closure, compatible move-only closures included. Construction,
movement, destruction and invocation are nothrow; the target has to fit the
size and alignment and does not move to the heap. Referenced captures remain
borrowed.

All slots are noncopyable and nonmovable and have `reset`, `available`, `get`
and an explicit bool. Callable slots have `invoke` with an engaged-target
precondition; the checked Service call first checks the selected target.
Function and context snapshots are values, delegate snapshots are borrowed
views. Slot bind/reset, owner destruction and invocation are serialized from
outside; an owned callback cannot destroy or rebind its own executing closure.
The exact signature resolution and all the bind overloads are described in the
[runtime slot guide](../../lib/common/Slots.md).

<a id="4-servicedefinition-api-та-normalizing-rules"></a>

## 4. ServiceDefinition: the API and normalizing rules

| Member | Type | Meaning |
| --- | --- | --- |
| `Request` | Struct or void | The native input shape |
| `Response` | Struct or void | The payload type after result unwrapping |
| `borrowsResponse` | `static constexpr bool` | A plain const reference or a borrowed wrapper |
| `Result` | `ServiceResult<Response>` / `BorrowedServiceResult<Response>` | The normalized native result |
| `name()` | `const char*` | The borrowed endpoint name |
| `call()` | `Result` | A no-request call |
| `call(request)` | `Result` | An exact-request call |

| Callback return | `call` result | Behaviour |
| --- | --- | --- |
| `Response` | `ServiceResult<Response>` | Construct a successful owned payload |
| `const Response&` | `BorrowedServiceResult<Response>` | A successful view, no response copy |
| `ServiceResult<Response>` | The same owning wrapper | Preserve the application status and payload |
| `BorrowedServiceResult<Response>` | The same borrowed wrapper | Preserve the application status and view |
| `void` | `ServiceResult<void>` | The callback completes, then Ok is returned |
| `ServiceResult<void>` | The same status-only wrapper | Preserve the application status |

An unavailable binding returns a native failure with
`ServiceStatus::Unavailable` before the callback. The target snapshot is taken
once and applied both to the availability check and to the invocation. A valid
direct owner needs no runtime null-owner check, but its lifetime is
mandatory.

## 5. Owning ServiceResult

`ServiceResult<T>` holds a status and an optional active object in a union.
The object `T` exists exactly for status Ok. A failure does not
default-construct a response and does not force you to create dummy data.

| API | Result/contract | Meaning |
| --- | --- | --- |
| `ServiceResult<T>::success(value)` | An owning successful result | A convenient by-value payload, `sizeof(T) <= 256` |
| `ServiceResult<T>::successFrom(factory)` | An owning successful result | The factory returns the exact `T`, constructed in the final result storage |
| `ServiceResult<T>::failure(status)` | A failure without `T` | The status has to be a defined non-Ok code |
| `status()` | `ServiceStatus` | The application outcome |
| `hasValue()` | `bool` | `status() == Ok` |
| `value() &` | `T&` | The mutable owned payload, precondition: engaged |
| `value() const&` | `const T&` | The const owned payload, precondition: engaged |
| `value() &&` | `T&&` | Move access to the owned payload, precondition: engaged |
| `value()` on a const rvalue | `const T&` through the `const&` overload | The existing return category; the result's lifetime is not extended |
| `valueOrNull() &`, `valueOrNull() const&` | `T*` or `const T*` | A pointer to the owned payload on success, null on failure; the result must stay alive |
| `valueOrNull() &&`, `valueOrNull() const&&` | Deleted | No pointer is obtained from an owning temporary |
| Copy/move constructors and assignment | Owning state/payload operations | Copy/move the payload when it is engaged; a moved-from source does not automatically become a failure |
| Destructor | Ends the owned `T` lifetime | A failure does not destroy a payload that does not exist |

An owning `ServiceResult<T>` has no `operator bool`, `operator*` or
`operator->`: use `hasValue`, `value` and `valueOrNull`. The payload
destructor has to be noexcept. The copy/move properties of the wrapper depend
on the payload operations; they are not a universal nothrow guarantee. The
endpoint callback has to finish noexcept according to the declaration
contract.

A reference or pointer to the owned payload does not extend the result's
lifetime. For a pointer, keep a named owner:

```cpp
auto response = localServices.call<0>();
if (const auto* value = response.valueOrNull())
    consume(*value); // response is alive until consume finishes.
```

`ServiceResult<T>::valueOrNull()` has the same lvalue-only contract as the
owning flat `ServiceCallResult<T>`: the `&&` / `const&&` overloads are
explicitly deleted. This also deliberately rejects an immediate-use pointer
access on a temporary, which used to be correct within a full expression. The
check is at compile time, with no runtime checks and no change to storage or
layout. `value()` keeps its earlier return categories; to move an owning
payload out, first move it into an object of your own with
`auto payload = std::move(response).value();` rather than keeping a reference
to a temporary wrapper. For a const rvalue `ServiceResult<T>` the existing
`value() const&` returns `const T&`; no new move overload is added.

For a large response, create the payload directly through `successFrom`:

```cpp
struct Block { std::array<std::uint32_t, 128> words; };

ts::ServiceResult<Block> makeBlock() noexcept {
    return ts::ServiceResult<Block>::successFrom([]() noexcept -> Block {
        return Block{};
    });
}
```

`success(Block{})` for such a type is rejected at compile time by the bound on
the convenient factory. This bound is not the maximum Service response size
and does not equal the encoded local-object budget. `successFrom` avoids an
implicit large by-value factory temporary; the total callback stack also
depends on your implementation. A plain `Block` callback return is likewise
normalized through `successFrom` in the Service adapter.

`ServiceResult<void>` has only `success()`, `failure(status)`, `status()` and
`hasValue()`. Here `hasValue()` means success, there is no response object and
the wire response size is zero. `failure(Ok)` and an unknown failure status
are a contract violation and end in `abort`.

<a id="6-borrowedserviceresult-і-lifetime-відповіді"></a>

## 6. BorrowedServiceResult and the response lifetime

`BorrowedServiceResult<T>` holds a status and a `BorrowedValue<T>` const view.
It does not copy, move or destroy the response object.

| API | Meaning |
| --- | --- |
| `BorrowedServiceResult<T>::success(value)` | Borrow an exact non-volatile `T` lvalue; a temporary or proxy is rejected |
| `failure(status)` | A defined non-Ok status, an empty view |
| `status()` | The application outcome |
| `hasValue()`, `explicit operator bool` | The response view is engaged |
| `valueOrNull()` | `const T*`; safe on failure |
| `value()`, `operator*()` | `const T&`; requires an engaged view |
| `operator->()` | A borrowed const pointer; dereferencing requires engagement |
| Copy/move wrapper | A copy of the view and status, with no lifetime extension |

A borrowed payload has to be a non-void aggregate for a Service. A borrowed
`void` does not exist; a status-only outcome uses `ServiceResult<void>`.
`failure(Ok)` or an unknown status is a contract violation.

For a native call the referenced response has to live after the return until
the caller's last use of the view. This is not a snapshot: the owner may
change the same object through another path. The serializer needs an alive and
stable response for the whole encoding. A generic const-reference return
cannot point at a local callback variable destroyed on return.

A borrowed response may refer to the native caller's request if its lifetime
suffices. If a callback returns `const Request&`, a call with a temporary
request creates a view that loses its object when the full expression ends.
For a native view that persists, use a named request. An encoded callback may
return a reference to the decoded request: the request stays alive until the
response encoding ends, after which the library does not keep this reference
and the application cannot retain it.

<a id="7-table-catalog-та-positional-ids"></a>

## 7. Table, catalog and positional IDs

`ServiceTable` owns the declarations and the erased rows; the local position
is the declaration order. `model.services()` is the model's catalogs (an
internal engine under the tree); the pre-order position of the group sets the
high part of the global ID.

| API | Type/result | Meaning |
| --- | --- | --- |
| `local.get<Position>()` | `const ServiceDefinition&` | The exact declaration |
| `local.call<Position>()`, `call<Position>(request)` | The definition's `Result` | A static local typed call |
| `local.call<Response>(position[, request])` | `ServiceCallResult<Response>` | The recommended owning runtime call; `Response` may be `void` |
| `local.callBorrowed<Response>(position[, request])` | `BorrowedServiceCallResult<Response>` | The recommended borrowed runtime call |
| `local.callRaw<Result>(position[, request])` | `NativeCallResult<Result>` | Low-level: the exact result wrapper and the routing kept apart |
| `model.services().call<Response>(id[, request])` | `ServiceCallResult<Response>` | The recommended owning runtime packed-ID call |
| `model.services().callBorrowed<Response>(id[, request])` | `BorrowedServiceCallResult<Response>` | The recommended borrowed runtime packed-ID call |
| `model.services().callRaw<Result>(id[, request])` | `NativeCallResult<Result>` | Low-level: the exact result wrapper and the routing kept apart |
| `size()`, `empty()` | `size_t`, `bool` | The local entry count / the catalog group count |
| `data()`, `begin()`, `end()` | Borrowed row pointers | Iteration over erased rows / catalogs |
| `operator[](i)` | `const ServiceEntry&` / `const ServiceCatalog&` | Unchecked, `i < size()` required |
| `forEach(visitor)` | `void` | Typed traversal, with no implicit execution |
| `forEachWhile(visitor)` | `bool` | Typed traversal until an exact-`bool` false |
| `model.services().forEachEntry(visitor)` | `void` | The packed ID, the group name and the erased ServiceEntry |
| `model.services().forEachEntryWhile(visitor)` | `bool` | Erased traversal until an exact-`bool` false |
| `visit(position_or_id, visitor)` | `bool` | A checked typed selection; the visitor's return is ignored |
| `model.serviceIndex()` | `ServiceIndex` | A copyable borrowed runtime view |

A local table has no `index()`. `local[position].callEncoded` works with an
erased row after your own local bounds check; a global external ID is checked
through `model.serviceIndex().find/callEncoded`. There is no typed access by a
compile-time packed ID (`call<Id>()`): a path or a handle provides it.

`PackedId` is a u32 integer with a 16-bit group and a 16-bit entry. For
example, `ts::idOf<model, "device/Query">()` is the second Service of the
group. The Field, Command and Service ID spaces are separate; the transport
operation selects the family. Reordering declarations changes the IDs;
changing a slot target does not. Names are not looked up at dispatch.

A local position may be an integer or a scoped enum. A global packed ID has to
be integral, not a local enum. Static positions are checked at compile time;
at run time the original width is checked before narrowing, so a negative or
wide input does not wrap to a valid endpoint. There is no public `makeId`.
`tryGroupOf`/`tryIndexOf` are fallible; `groupOf`/`indexOf` require a valid
u32. Range validity does not yet mean the catalog or row exists in your model.

A local `forEach` callback is an ordinary `visitor(definition)` or an optional
`operator()<Position>(definition)`. A global `forEach` is
`visitor(catalogName, definition)` or
`operator()<Group, Entry>(catalogName, definition)`. The local and global
`visit` both pass only the `definition`. The `visit` result means a selection,
not a successful Service response. Visitors must compile for all the
heterogeneous definitions; choose the exact request/response branch through
`if constexpr`. `forEachWhile` has the same typed callback forms but requires
an exact `bool`; true means a full traversal, false a requested stop.
`forEachEntry` shows metadata without invoking a response. Examples and all
the traversal contracts are in
[Tables and catalogs](../TablesAndCatalogs.md#обійти-definitions-або-metadata).

<a id="runtime-service-з-одним-result"></a>

### A runtime Service with one result

For the Query of the first complete example:

```cpp
const Query request{1};
const auto result = services.call<Reply>(ts::idOf<model, "device/Query">(), request);
assert(result && result.status() == ts::ServiceCallStatus::Ok);
assert(result.value().sequence == 7);

const auto borrowed = localServices.callBorrowed<Reply>(2);
assert(borrowed && borrowed.valueOrNull() == &device.cached);
const auto ping = localServices.call<void>(3);
assert(ping);
ping.value(); // A successful void operation; there is no response object.
```

`ServiceCallResult<T>` and `BorrowedServiceCallResult<T>` have `hasValue()`,
an explicit `bool`, `status()` and `value()`. `bool` is true only on a
successful selection **and** application success. The shared
`ServiceCallStatus` has `Ok`, `NotFound`, `SignatureMismatch`, `Unavailable`,
`Busy`, `InvalidArgument` and `Failed`. A non-void `valueOrNull()` is safe on
every refusal and returns null. `value()` needs success; the new facade checks
this precondition through `abort`.

The owning `ServiceCallResult<T>::valueOrNull()` is available only for `&` /
`const&`; the `&&` / `const&&` overloads are deleted. First store the result
in a variable: `const auto result = services.call<Reply>(id, request);`, and
then obtain the pointer through `result.valueOrNull()`. The pointer does not
extend the result's lifetime. Even an immediate-use call of the accessor on an
owning temporary does not compile. This is a source contract with no runtime
checks and no layout change; the owning `value() &&` for moving out remains
available. For the borrowed facade the accessor on a temporary is allowed, but
the backing response has to live until the last pointer use.

The Response template argument is an exact unqualified aggregate, or `void`
for the owning form. The borrowed form needs a non-void borrowed endpoint and
returns only a `const T&`; a change by the owner is visible through the view.
A Request/Response/ownership mismatch gives `SignatureMismatch` before the
callback, an empty slot included. An unavailable binding or an application
refusal gives a false result with no response. The facade constructs the
existing nested result in its final member storage, with no extra response
copy or move and no heap. The existing borrowed lifetime and synchronization
rules are kept. The full signatures are in the [Flat runtime API](FlatNative.md).

### Low-level exact runtime `callRaw`

The following API is kept unchanged for a caller that needs separate routing
and application statuses. The static `call<Position/Id>()` and the encoded API
are unchanged too.

`callRaw<Result>(position_or_id[, request])` returns `NativeCallResult<Result>`.
`Result` has to be the exact `ServiceResult<Response>`,
`BorrowedServiceResult<Response>` or `ServiceResult<void>` that the
definition's `call()` returns. The Request is also exact after cv/ref is
removed. A plain `Response` callback is already normalized to
`ServiceResult<Response>`; the caller asks for the wrapper, not for the
`Response` itself. Owning and borrowed wrappers are not interchangeable. There
is no conversion and no universal owning response container here.

For the Query of the first complete example, a typed visitor could earlier
keep the response and the selection apart explicitly:

```cpp
using Result = ts::ServiceResult<Reply>;
Result outcome = Result::failure(ts::ServiceStatus::Unavailable);
const Query request{1};
const ts::PackedId id = ts::idOf<model, "device/Query">();
const bool selected = services.visit(id, [&](const auto& definition) {
    using Definition = std::remove_cvref_t<decltype(definition)>;
    if constexpr (std::is_same_v<typename Definition::Request, Query> &&
                  std::is_same_v<typename Definition::Result, Result>)
        outcome = definition.call(request);
});
```

For a single known Request/Result in the low-level form, `callRaw` is enough:

```cpp
const Query request{1};
const auto result = services.callRaw<ts::ServiceResult<Reply>>(
    ts::idOf<model, "device/Query">(), request);
assert(result.status() == ts::NativeCallStatus::Ok && result.hasValue());
assert(result.value().status() == ts::ServiceStatus::Ok);
assert(result.value().hasValue() && result.value().value().sequence == 7);

const auto borrowed = localServices.callRaw<ts::BorrowedServiceResult<Reply>>(2);
assert(borrowed.hasValue() && borrowed.value().valueOrNull() == &device.cached);
const auto ping = localServices.callRaw<ts::ServiceResult<void>>(3);
assert(ping.hasValue() && ping.value().hasValue());
```

| `NativeCallStatus` | Meaning |
| --- | --- |
| `Ok` | The exact endpoint result was delivered, an application failure included |
| `NotFound` | The position/ID is invalid at its original width, or the group/row is absent |
| `SignatureMismatch` | The exact Request, the no-request form or the Result wrapper does not match |

The shape checks precede the callback and the binding availability check.
`NotFound` and `SignatureMismatch` do not call the Service and do not
construct an endpoint Result. An empty compatible slot gives the selection
`Ok` and, inside, `ServiceStatus::Unavailable` with no response.
`result.hasValue()` means only that the inner wrapper exists: it is **not**
`result.value().hasValue()` and not application success. For example,
`Ok + ServiceStatus::Busy` has the outer `hasValue() == true` and the inner
`hasValue() == false`. `value()` requires the outer to be engaged;
`valueOrNull()` returns null for a selection failure. The native selection
statuses are not the encoded dispatch or wire codes.

`NativeCallResult<Result>` **owns the Result wrapper**, even when the Result is
a `BorrowedServiceResult<T>`. The outer `valueOrNull()` points at this very
wrapper; a named outer result has to live until the last use of the pointer.
The outer accessor is available only for `&` / `const&`, and `&&` /
`const&&` are explicitly deleted for both kinds of inner wrapper. This does
not change `NativeCallResult::value()`: a mutable rvalue gives `Result&&`, a
const rvalue the existing `const Result&&`. `result.value().valueOrNull()`, by
contrast, takes the pointer from the inner wrapper: for an owning
`ServiceResult<T>` it borrows the owned payload, and for a
`BorrowedServiceResult<T>` the external application T. In the second case the
lifetime of T is set by the owner, not by the outer result. Do not confuse
these two pointer levels. The accessor of a `BorrowedServiceResult<T>` itself
on a temporary stays allowed, because destroying a borrowed wrapper does not
destroy the external T. This does not extend the lifetime of the response or of
the Request that the response may refer to.

`NativeCallResult<Result>::successFrom(factory)` requires the exact `Result`
and builds it directly in the final storage. Runtime dispatch returns the
prvalue endpoint wrapper into that storage, with no additional move, no
optional accumulator and no dummy response. An owning result occupies the
bytes of its own payload; the caller chooses where to keep the wrapper and
budgets the callback stack. A borrowed wrapper borrows the response under the
same lifetime contract; callRaw does not extend the lifetime of the request or
response. The encoded Workspace and local-object policy remain a separate
contract of their own.

Runtime calls require an lvalue table or catalog and check the input width
before narrowing. A typed `visit` remains the option for different
Request/Result pairs or custom handling. The static `call<Position/Id>` keeps
its exact API; wire bytes are handled through `callEncoded`. Runnable
coverage: [NativeCalls.cpp](../../tests/core/ergonomics/NativeCalls.cpp).

`RootTypes` holds the positional pairs `Request0, Response0, Request1,
Response1, ...`: two roots for every Service, `Void` included, with repeats
kept. `RegistryRootTypes` holds the unique types in order of first appearance
and is used only to build the Registry. A catalog has both aliases and keeps
the order of the groups and pairs. `staticSize` counts the Services in a local
table or in a catalog group, and `TypeStorage<Registry>` has a pair for every
Service. `ServiceTypePair` has `requestTypeId` and `responseTypeId`;
`ServiceTypeCatalog` holds the matching positional array.
`model.view().serviceTypeIds(id)` returns an optional pair. `Model::typeId<T>()`
and `model.types()` work with the complete registry; a TypeId is not an
endpoint ID.

<a id="8-erased-encoded-api-та-storage"></a>

## 8. The erased encoded API and storage

| API | Result | Meaning |
| --- | --- | --- |
| `ServiceEntry::callEncoded(input, output, workspace)` | `EncodedCallResult` | A checked payload operation of one row |
| `ServiceIndex::find(id)` | `const ServiceEntry*` | A checked lookup, nullptr for an invalid or absent ID |
| `ServiceIndex::callEncoded(id, input, output, workspace)` | `EncodedCallResult` | Lookup and a bounded call |
| `ServiceIndex::catalogs()`, `count()` | A pointer, `uint32_t` | The borrowed catalog array and the group count |
| `callServiceEncoded(modelView, id, input, output, workspace)` | `EncodedCallResult` | The compiled ModelView boundary with the exact ABI tag |

`ServiceEntry` holds `context`, the raw `invoke`, `name`, `requestWireBytes`,
`responseWireBytes` and `scratchBytes`. Call the checked `callEncoded`, not a
raw pointer without preflight. An Index built from user-supplied catalog
pointers and a count requires coherent live backing rows; `find` checks IDs,
not forged pointers.

The input must have the exact request wire length. The output has to hold the
whole successful response **before the callback**, even if the application
callback then refuses. A no-request input is an empty span, and a Void
response needs zero payload capacity. The codec checks the native
representation, including a canonical bool 0/1; the application's channel,
range and mode checks remain callback policy.

The boundary order: lookup → input/output length checks → scratch overlap and
capacity → decode the complete request → select the target → invoke → encode
the response. No application callback runs on a length, representation or
capacity preflight failure. Encoding a borrowed response may refuse a
payload/native-object alias only after the callback; an encoded failure does
not roll back side effects the callback made.

The input and output spans may overlap, partial overlap included: the decoded
native request is formed before the first output byte. But if a Service needs
a Workspace, both supplied spans must be disjoint from the Workspace storage.
The output for a borrowed response payload has to be disjoint from the
referenced native object; keep the transport buffers apart from live owner
objects.

The encoded storage policy uses the default local-object budget of 32 bytes
(`TELEMETRY_STRUCTURED_LOCAL_BYTES`), configurable consistently in all TUs.
The Request gets the local budget first; the actual owning result wrapper uses
the remainder. The other native objects are created in aligned Workspace
leases. A zero budget forces the owning and request object storage through the
Workspace. A Void or borrowed response needs no owning response object
storage; a borrowed response without a large request can work with zero
scratch.

`scratchBytes` is the sum of the required request and result reservations at
worst-case alignment. `model.maxServiceScratch()` is enough for one fresh
Workspace operation; `model.maxScratch()` covers all endpoint families. The
native object size, the wire size and the result-wrapper size differ. The
local budget is not a bound on the full call stack. Real callback frames and
nested calls need a measurement of their own.

The request lease lives until the response encoding; the result lease is
released before the request lease. The Workspace and the byte storage are
external, and lease release is LIFO. A callback cannot retain a decoded
request reference or a leased result after the call returns. Nested or
concurrent operations need a budget for all live leases, or separate
Workspaces. See [Workspace](../../lib/telemetry/codec/Workspace.hpp) and
[StoragePolicy](../../lib/telemetry/codec/StoragePolicy.hpp).

<a id="9-application-status-та-dispatch-status"></a>

## 9. Application status and dispatch status

| `ServiceStatus` | Code | Meaning |
| --- | --- | --- |
| `Ok` | 0 | A successful response or a successful Void operation |
| `InvalidArgument` | 1 | The callback rejected the business request |
| `Unavailable` | 2 | The native binding is unavailable, or application data or the operation is absent |
| `Busy` | 3 | The callback cannot perform the request right now |
| `Failed` | 4 | The application operation ended in failure |

| `DispatchStatus` | Code | Encoded meaning |
| --- | --- | --- |
| `Ok` | 0 | The application status was delivered; a refusal has a zero payload |
| `NotFound` | 4 | An invalid or absent endpoint ID |
| `InvalidPayload` | 5 | A length, representation, scratch overlap or borrowed-response alias refusal |
| `BufferTooSmall` | 6 | The output is insufficient for the declared successful response |
| `WorkspaceTooSmall` | 7 | There is not enough aligned request/result storage |
| `InternalError` | 8 | An internal result-construction invariant was not met |
| `Unavailable` | 9 | The binding target was absent before the callback |

`EncodedCallResult` has `dispatch`, `endpointStatus` and `written`. Check
dispatch first. On `Ok` the endpointStatus is meaningful:

- `Ok + ServiceStatus::Ok`: the response payload is in `output[0..written)`;
  written equals the declared response wire size, zero included for Void or an
  empty response struct.
- `Ok + InvalidArgument/Unavailable/Busy/Failed`: an application refusal,
  written is zero, there is no response payload.
- `dispatch != Ok`: the application result was not delivered; the default
  endpointStatus is not a confirmation of success, written is zero.

The default constructors of the encoded result's fields do not create a
ready successful reply. Send a payload only in accordance with the returned
dispatch, status and written. The in-process result layout is not a packet
envelope; the transport has to encode its own status fields and correlation.
The frozen canonical payload and the descriptor are defined by
[WireV3](../WireV3.md), the transport flow by
[TransportWalkthrough](TransportWalkthrough.md).

<a id="10-lifetime-state-та-повторні-запити"></a>

## 10. Lifetime, state and repeated requests

Owners, named callables, name memory, slots, local tables and catalogs are
borrowed and stable until the last invocation or view use. Tables are
noncopyable and nonmovable: runtime contexts may borrow table-owned bindings.
The borrowing `get`, row pointers, traversal and catalog `index` APIs require
lvalue tables. A ModelView/ServiceIndex copies views, not ownership.

Serialize calls, owner mutation, slot bind/reset/destruction and Workspace
access externally. A const method does not make the underlying mutable state
atomic. A plain owning response gives a native object of its own, but the
snapshot coherence of its members has to be ensured by the callback; a
borrowed response additionally requires a stable object during the caller's
use and the encoding. The library adds no cross-Service transaction, no lock
and no deferred target deletion.

A repeated call calls the callback again. A request ID, timeout, caching,
repeat suppression or idempotency is defined by the transport or the
application. After a timeout the outcome of the operation may be unknown; the
library performs no retry. An operation that queues work has to copy the
request into its own memory; a Service does not keep it after the return. A
status of Busy or Failed does not roll back application changes already made.

<a id="11-джерела-та-runnable-приклади"></a>

## 11. Sources and runnable examples

- [ServiceDefinition and the factory overloads](../../lib/telemetry/service/Service.hpp).
- [ServiceTable/ServiceEntry and encoding](../../lib/telemetry/service/ServiceTable.hpp).
- [ServiceCatalogTable/ServiceIndex](../../lib/telemetry/service/ServiceCatalogs.hpp).
- [ServiceResult](../../lib/telemetry/result/ServiceResult.hpp),
  [BorrowedServiceResult](../../lib/telemetry/result/BorrowedServiceResult.hpp),
  [BorrowedValue](../../lib/telemetry/result/BorrowedValue.hpp).
- [Native.cpp](../../examples/user_guide/Native.cpp): Query/Snapshot,
  borrowed Settings, a plain void, an explicit status-only result and a
  borrowed response that refers to the request.
- [Encoded.cpp](../../examples/user_guide/Encoded.cpp): an owning and a
  borrowed large Report, insufficient scratch with no callback, and
  application refusals.
- [Browser payload tools](https://github.com/shpegun60/telemetry-ux/blob/a336b8c2984d5adf235b0791b545a37d3da3cc8b/examples/structured_client/README.md): exact
  integer64, unknown enum codes, the request editor and payload decoding.
- [Device integration](../../examples/device_integration/README.md):
  ordinary business types behind the runtime facade and serialized framed
  dispatch.
- [Fields](Fields.md), [Commands](Commands.md),
  [TransportWalkthrough](TransportWalkthrough.md).

Authors: Ruslan Kovtun (shpegun60), codexAi. [MIT](../../LICENSE).

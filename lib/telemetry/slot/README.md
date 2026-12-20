# Runtime binding slots

The slots are in [lib/common](../../common/README.md): `<common/DelegateSlot.hpp>`,
`<common/DelegateRefSlot.hpp>`, `<common/FunctionSlot.hpp>`, `<common/ContextFunctionSlot.hpp>`
and `<common/OwnerSlot.hpp>`.

Generic delegate callbacks must preserve mutable reference parameters. A slot such as
`DelegateSlot<void(int&) noexcept>` accepts `[](auto& x) noexcept { ... }` or
`[](auto&& x) noexcept { ... }`, but rejects an unconstrained
`[](auto x) noexcept { ... }` that could copy the value.
Same-type read-only references are supported: `[](const auto& x)` observes a
const reference even when the slot accepts `int&`, and a `const int&` slot may
bind a by-value callback. For an overloaded or generic class, binding resolves
the slot's exact signature and invocation calls that same member specialization.
This prevents another overload with default arguments, an ellipsis or a
volatile qualifier from silently copying a mutable-reference argument. A
by-value template without a distinct reference specialization remains rejected.
Borrowed `DelegateRefSlot` callbacks and direct method owners must
remain alive until the last invocation; pass actual objects, not pointer or
smart-pointer variables. `OwnerSlot` is the explicit rebindable-object API.

Authors: Ruslan Kovtun (shpegun60), codexAi. License: MIT; see [LICENSE](../LICENSE).

Tables borrow a slot at a stable address. Bind it after constructing application
state, replace its target, or reset it without rebuilding the table or schema.
All five types are noncopyable and nonmovable, with `bind`, `reset`, `available`
and `explicit operator bool`. No runtime mode chooses between their strategies.

`DelegateRefSlot::bind<&function>()` resolves a GNU weak target when binding.
If it is absent, the slot remains empty. With GCC's
`-fno-delete-null-pointer-checks`, even a defined function address can have
undecidable presence during constant evaluation. A reference slot cannot bind
such a target in `constexpr` because its two-word delegate has no later
availability check; bind that slot during startup instead. Direct
`field<&function>` and `command<&function>`
definitions may remain constexpr because their invocation checks the linked
target and reports absence through the field or command result.

| Type | Stores | Owns target | ARM32 storage |
| --- | --- | --- | --- |
| `OwnerSlot<T>` | `T*` | No | 4 bytes |
| `FunctionSlot<Sig>` | Function pointer | No | 4 bytes |
| `ContextFunctionSlot<Sig>` | Function pointer and `void*` | No | 8 bytes |
| `DelegateRefSlot<Sig>` | `tiny::delegate_ref` | No | 8 bytes |
| `DelegateSlot<Sig, Bytes, Align>` | `tiny::delegate` with inline storage | Yes | Payload plus delegate overhead/alignment |

`Sig` is `R(Args...) noexcept`. The default owned capacity is 32 bytes and its
default alignment is `alignof(std::max_align_t)`; both are template parameters.
Callback invocation must be nothrow. Callback parameter/value-result types must
match the slot's value types without implicit numeric or user-defined conversion.
Parameters may add read-only reference qualification, and read-only inputs may
be copied; mutable reference inputs must retain a reference. Compatible reference
results and discarding a result for `void`
are supported. A concrete or signature-resolvable generic/overloaded call
operator is accepted; otherwise use an explicit typed lambda adapter.
Owned callable construction from the given
source, movement and destruction must also be nothrow and fit the chosen size
and alignment. Oversized targets are rejected even if a consumer enables the
companion delegate library's heap fallback. Slots never allocate target storage.

## Public operations

Default construction leaves every slot empty. `OwnerSlot<T>::Owner` is `T`;
callable slots expose their exact `Signature` and `Function` pointer types.
For a context slot, `Function` includes the extra first `void*` argument.

| Slot / operation | Contract |
| --- | --- |
| `OwnerSlot::bind(owner)` | Borrow an actual compatible object lvalue, including supported cv/base adjustment; temporary and proxy owners are rejected |
| `OwnerSlot::get()` | Nullable borrowed owner pointer; no lifetime extension |
| `FunctionSlot::bind(function)` | Copy one exact noexcept function pointer; `nullptr` selects absence |
| `FunctionSlot::get()` | Copy the selected function pointer |
| `ContextFunctionSlot::bind(function, context)` | Copy both words; null context is permitted, null function selects absence |
| `ContextFunctionSlot::get()` | Copy a `Target` with public `function` and `context` members |
| `DelegateRefSlot::bind<&function>()` / `bind<&Method>(owner)` | Select a known free function or borrow an actual method owner |
| `DelegateRefSlot::bind(function_or_callable)` | Copy an exact function pointer or borrow a named callable; deduced capture-free temporaries can convert to a pointer |
| `DelegateSlot::bind(callable)` | Own a nothrow, signature-compatible closure in fixed inline storage |
| Delegate slots: `bind(nullptr)` | Reset the borrowed target or destroy the owned closure |
| Every slot: `reset()` | Clear selection; an owning delegate destroys its current closure, while a context slot clears both words |
| Every slot: `available()` / explicit bool | Check current selection without invoking the callback |
| Callable slots: `invoke(args...)` | Invoke the engaged selection with the declared signature |
| Delegate slots: `get()` | Borrow a `Target` view from an lvalue slot; copied views still depend on that slot |

Context/delegate `Target` types provide explicit bool and `invoke(args...)`.
Delegate targets cannot be default-constructed or extracted from an xvalue
slot. A context target is a value snapshot; its referenced context remains
borrowed. Resetting the slot does not change an already copied context target.

## One field/command interface

```cpp
using namespace telemetry;
inline ContextFunctionSlot<float() noexcept> contextRead;
inline DelegateRefSlot<float() noexcept> borrowedRead;
inline DelegateSlot<float() noexcept, 32> ownedRead;
inline DelegateSlot<WriteResult(float) noexcept, 32> ownedWrite;
struct ConfigureRequest { float limit; };
inline DelegateSlot<CommandResult(const ConfigureRequest&) noexcept, 32> configure;

inline constexpr FieldTable fields{
    field("Context", contextRead),
    field("Borrowed", borrowedRead),
    field("Owned", ownedRead, ownedWrite),
};
inline constexpr CommandTable commands{
    command("Configure", configure),
};
```

For context callbacks, the actual function receives an extra first `void*`
argument. The context is borrowed; null is permitted when the callback can
handle it. Availability depends on the function pointer alone.

```cpp
contextRead.bind(+[](void* p) noexcept {
    return static_cast<Meter*>(p)->voltage();
}, &meter);
borrowedRead.bind<&Meter::voltage>(meter);
// Or borrow a stable named closure; the closure must outlive its binding.
auto getter = [&meter]() noexcept { return meter.voltage(); };
borrowedRead.bind(getter);

// Owned closure: correction is copied; meter is still borrowed.
ownedRead.bind([correction = 1.02f, &meter]() noexcept {
    return meter.voltage() * correction;
});
ownedWrite.bind([&meter](float value) noexcept { return meter.setLimit(value); });
configure.bind([&meter](const ConfigureRequest& request) noexcept { return meter.configure(request.limit); });

auto value = fields.read<2>();         // optional<float>; native callback.
auto write = fields.writeAs<2>(250);     // Checked int -> float conversion.
auto result = commands.call<0>(ConfigureRequest{250.f});  // One complete native request.
ownedRead.reset();                    // Subsequent reads return nullopt.
```

The same slots work through global catalog tables and runtime indexes. Getter
and setter slots may be different kinds, but their native value types must
match exactly. Enums, aggregates and arrays use the same native typed endpoint interface. Direct
objects, free functions and ordinary borrowed callables acquire no slot checks.

`DelegateRefSlot` additionally supports `bind<&freeFunction>()`, `bind(function)`
and capture-free temporary lambdas converted to function pointers. Method owners
are stable object lvalues. Named stateful/capturing callables are borrowed without
copying. Explicit `bind<const Callable>(...)` selects borrowing, so a temporary
is rejected even if that class also converts to a function pointer. The deduced
`bind(temporaryCaptureFreeCallable)` form may still copy its function pointer.
`DelegateSlot` copies lvalue callables or moves rvalues, including
move-only closures. It intentionally has no borrowing/method-owner overload:
capture an owner reference in its owned closure, or use `OwnerSlot`/`DelegateRefSlot`.

## Absence and lifetime

Slots do not assign field/command meanings to absence. Telemetry checks their
presence before invoking a callback: an empty owning getter produces `nullopt`,
and an empty borrowed getter produces an empty `BorrowedValue`. An empty
setter/command reports `Unavailable`; a native Service returns failure with
`ServiceStatus::Unavailable`. Encoded operations use `DispatchStatus::Unavailable`
for an absent selected target. A field with no
setter remains `ReadOnly`. Native numeric conversion and encoded request validation preserve their
checked failure rules before owner mutation.
Binding/reset does not change a descriptor's declared capability or descriptor fingerprint.

Callable slots expose `get()` snapshots/views for adapters and `invoke()` with
the precondition that the target is engaged. There is no `operator()` accepting
an unchecked call. A function/context snapshot keeps its selected target;
delegate snapshots are views and do not copy/extend target lifetimes. Their
`get()` requires an lvalue slot; extracting a Target from a temporary or an
xvalue slot is rejected. Function/context snapshots are independent values.
The views
avoid copying `delegate_ref` to a temporary stack object on GCC at `-Os`.
Delegate adapters use the companion library's checked `call_or` path; invalid
direct invocation of an empty delegate slot terminates instead of calling null.

Every slot must outlive all referring tables and active calls. `OwnerSlot`,
context slots and borrowed delegates do not extend any target's lifetime.
An owned delegate owns the closure object, not objects captured by reference.
Capture short-lived values by value; reset borrowed references before destroying
their objects. Temporary slots and borrowed target temporaries are rejected.

Bind/reset, destruction and access require external serialization. In particular,
an owned callback must not reset or replace its own slot while executing: that
would destroy its executing closure. Replace it after the call returns. No locks,
atomic counters or deferred deletion are inserted on any slot's invocation path.

`DelegateRefSlot` and `DelegateSlot` use the bundled tiny_delegate
header with the documented [owning-assignment correction](../../delegate/README.md).
Its configuration macros must agree in all translation units, as when
using tiny_delegate directly. Include the individual non-delegate slot headers
when a consumer wants that subset without including the delegate header.

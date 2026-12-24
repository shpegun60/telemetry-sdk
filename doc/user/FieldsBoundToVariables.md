# Fields bound to variables

[Fields](Fields.md) · [Native API](NativeApi.md) · [Model](Model.md) ·
[the check](../../tests/core/field_variables/README.md)

A Field can be bound straight to a variable or a struct member, with no
getter and no setter: `ts::field("Config", config)`. It reads the variable
through a const reference and a write assigns to it. A client never sees the
difference: a Model of variable Fields writes the same descriptor bytes as the
same Model of getters and setters, because the descriptor carries only the
name, the type and whether the Field can be written.

```cpp
#include <telemetry/Telemetry.hpp>
namespace ts = telemetry;

namespace adc {
enum class Mode : std::uint8_t { Idle, Run };
struct Config { std::uint32_t rateHz; Mode mode; bool enabled; };
struct Samples { std::array<std::int16_t, 64> raw; std::uint32_t sequence; };

inline Config config{1000, Mode::Idle, true};
inline const std::uint32_t serial = 77;   // const: read-only
inline float temperature = 0;             // written by the firmware, read-only outside
inline Samples samples{};                 // filled by a DMA interrupt

inline ts::WriteResult checkConfig(const Config& value) noexcept
{
	return value.rateHz <= 10000 ? ts::WriteResult::Applied : ts::WriteResult::InvalidValue;
}
inline void reconfigure(const Config& value) noexcept { /* apply the new rate */ }

struct IrqGuard {
	std::uint32_t primask = 0;
	void lock() noexcept { primask = __get_PRIMASK(); __disable_irq(); }
	void unlock() noexcept { __set_PRIMASK(primask); } // restores, never enables blindly
};
inline IrqGuard irq;

inline constexpr auto branch = ts::group("adc",
    ts::field("Config", config, &checkConfig, &reconfigure),
    ts::field("Serial", serial),
    ts::field("Temperature", std::cref(temperature)),
    ts::field("Samples", ts::guarded(samples, irq)));
} // namespace adc
```

## Read-only or writable

Constness decides, as C++ reads it:

| Declaration | Field |
| --- | --- |
| `ts::field("Rate", rate)` on a non-const variable | writable: a write assigns `rate` |
| `ts::field("Serial", serial)` on a `const` or `constexpr` variable | read-only |
| `ts::field("Temperature", std::cref(temperature))` | read-only, though the firmware itself writes `temperature` |
| `ts::field("Rate", std::ref(rate))` | writable, the same as the plain variable |
| `ts::field("Gain", config.gains[0])` | a member or an element is a variable like any other |

A write to a read-only Field returns `WriteResult::ReadOnly`, as for a Field
with no setter. The variable is borrowed: it must outlive the Field, which a
variable with static storage does.

## A check before, a notification after

```cpp
ts::field("Config", config).check(&checkConfig)                        // check only
ts::field("Config", config).check(&checkConfig).onWrite(&reconfigure)  // check, then notification
ts::field("Config", config).onWrite(&reconfigure)                      // notification only
```

The same hooks can be given in place, as the third and fourth arguments:
`ts::field("Config", config, &checkConfig, &reconfigure)`, with `nullptr` for
no check. Both forms make the same Field, of the same type.

- The check, `WriteResult(const T&) noexcept` (or taking `T` by value), sees
  a written value before the assignment. Anything but `Applied` is the write's
  result and leaves the variable as it was.
- The notification, `void(const T&) noexcept`, runs after the assignment with
  the value now held - to recompute what depends on it.
- `noexcept` is asked for as of any bound function, where exceptions are on
  ([`noexcept` and exceptions](NativeApi.md#noexcept-and-exceptions)).
- Each is bound as a getter or setter is: a function pointer is copied, a
  capture-free lambda becomes one, a named functor or `std::ref(functor)` is
  borrowed, a slot is borrowed ([binding forms](Fields.md#3-усі-форми-declaration)).
- A check or a notification on a read-only variable is a build error, and so
  is `check()` or `onWrite()` on a Field with a setter, which checks and
  notifies in the setter itself.

## Live or a snapshot

A plain variable Field is **live**: `read()` returns a `BorrowedValue` of the
variable itself - no copy, no snapshot. The encoded read writes the reply
straight from the variable. If an interrupt or a DMA changes the variable
while the reply is encoded, the reply can hold part of the old value and part
of the new one. For a variable only the firmware's own task writes, between
telemetry operations, that is the cheapest and right choice.

`ts::guarded(variable, guard)` is a **snapshot**: every read copies the whole
value with `guard.lock()` held and lets it go after the copy, and every write
assigns under it. The guard is the application's - a critical section, a
mutex, a spin lock; the Field only needs `lock()` and `unlock()` and borrows
it. `read()` then returns an owning `std::optional<T>`,
and the encoded read copies into the Workspace before encoding.
`ts::guarded(std::cref(variable), guard)` is a read-only snapshot. The check
and the notification run outside the guard.

| | Plain variable | `guarded(variable, guard)` |
| --- | --- | --- |
| `read()` | `BorrowedValue<T>`, the variable itself | `std::optional<T>`, a copy taken under the guard |
| Encoded read | from the variable, no scratch | copied into the Workspace, then encoded |
| Write | assignment | assignment under the guard |
| A concurrent writer | may be seen half-way | never seen half-way, if it takes the same guard |

## Writing a guard

A guard is any object with `lock()` and `unlock()`, both `noexcept` where
exceptions are on ([`noexcept` and exceptions](NativeApi.md#noexcept-and-exceptions)); the Field borrows it, so it lives as long as the Field - an `inline` object
beside the variable is the simple way. What it locks out is the writer of
the variable, so the guard follows the writer:

| The variable is written by | Guard |
| --- | --- |
| an interrupt | a critical section that saves and restores PRIMASK (above), so it also works where interrupts are already off |
| one interrupt only | that interrupt alone, so others keep their latency: `NVIC_DisableIRQ(DMA1_Stream0_IRQn)` / `NVIC_EnableIRQ(...)` |
| a FreeRTOS task | `taskENTER_CRITICAL()` / `taskEXIT_CRITICAL()`, or a mutex (`xSemaphoreTake` / `xSemaphoreGive`) when the copy is long - never a mutex against an interrupt |
| another host thread (an emulator, a test) | a `std::mutex` behind `noexcept` wrappers: `void lock() noexcept { m.lock(); }` |

Two things a guard does not do:

- **It does not stop a DMA.** Masking an interrupt leaves the DMA controller
  writing memory. Bind the Field to the copy the DMA's half- or
  complete-transfer interrupt makes (or to the finished half of a ping-pong
  buffer), never to the buffer the DMA is filling; the guard then keeps that
  interrupt out of the copy.
- **It does not shorten itself.** Under the guard runs one copy of the whole
  value, `sizeof(T)` bytes - microseconds for a kilobyte on a Cortex-M7, but
  added to the interrupt latency of everything the guard masks. For a large
  value, mask only its writer's interrupt, or use a mutex where a task writes.

## Members by path, without a copy

`ts::read<model, "adc/Config.rateHz">()` on a variable Field - or on a Field
whose getter returns `const T&` - reads only that member. On a Cortex-M7 at
`-O2` and `-Os` it compiles to the same instructions as `config.rateHz`
itself: one load from the variable's address. The check holds a 1 KiB struct
to that, and a write through a plain variable Field to the assignment
itself ([tests/core/field_variables](../../tests/core/field_variables/README.md)). A
guarded Field copies the whole value under the guard first, which is its
point.

## What is refused at build time

- a temporary: `ts::field("Config", Config{})` - a Field binds a variable that outlives it;
- a `volatile` variable: it can be neither read through a const reference
  nor copied as a whole - read it in a getter that copies it, under the guard
  it needs;
- a check or a notification on a const variable or `std::cref`;
- a check that does not return `WriteResult`, a notification that returns a
  value, either one taking another type, or either one not `noexcept`;
- a guard whose `lock()` or `unlock()` is not `noexcept`.

A type the variable cannot hold - a pointer, a container, a struct that is not
a trivial aggregate - is refused with the same message as for a getter.

A variable Field takes a range, a unit and a default like any Field:
`ts::field("Gain", gain).range(0, 10).unit("V/V")`. That range is only shown to the
client. `ts::setting<0, 10>("Gain", gain).unit("V/V")` shows it and refuses a write
outside it ([Value limits](ValueLimits.md#a-field-of-its-own)).

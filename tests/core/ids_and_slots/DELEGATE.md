# Bundled delegate assignment regressions

`DelegateBytesCheck.py` holds the bundled header to the SHA-256 in
[lib/delegate/README.md](../../../lib/delegate/README.md): it is upstream's v1.2.2,
byte for byte, line endings aside. `run.py` calls it first; it needs no network.
The cases below came into upstream with that release and stay here as well,
because the slots rely on them.

`DelegateInlineCheck.cpp` and `DelegateHeapCheck.cpp` are maintained executable
checks in the shared `tests/core/ids_and_slots/run.py` gate. They share `DelegateAssignmentChecks.hpp`
and emit exactly `CHECKS 898` and `CHECKS 1764`, respectively.

Both delegate families must prepare owning replacements while the previous target
is alive. Cases cover complete targets and callable subobjects at nonzero offsets,
lvalue/rvalue sources, self-move, function-pointer members and conversion objects.
The heap profile also moves a same-type delegate embedded in the old target.

The default profile forbids allocation through a replacement global `operator new`.
The opt-in heap profile checks allocation failure, source-construction exceptions,
deallocation after an allocating constructor throws, and mutable-lvalue-only and
volatile-rvalue-only source categories. The exception-control flag is volatile so
the compiler cannot elide an allocation by proving that its constructor must throw.

The tests also record the intended extra inline move for prepared assignment.
An owning lvalue assignment performs one source copy and one noexcept transfer;
delegate move assignment performs two noexcept transfers. Invocation and public
object layout do not change. Borrow/bind targets still need externally surviving
storage; replacing an owner with a borrow into its destroyed target violates that
existing lifetime contract.

The lifetime-reentry matrix additionally covers both owning families with inline
and (where enabled) heap targets. Target destruction occurs through explicit
reset, replacement by a function/callable/delegate and owner destruction.
Recursive reset, lvalue/rvalue callable assignment, function conversion,
move-assignment, move-from-owner and borrowed assignment cannot escape the active
transition. Rejected sources retain their ownership and are not copied, moved or
converted. Resource counters must balance without allocating in the default gate.

Moved-from destructors explicitly refer to both the source owner and the real
destination, including placement-construction of a destination at a known address.
A target move constructor also attempts reentry during direct owner construction.
The owner is empty throughout these transitions, including ownership queries.
The former alias-assignment, throwing-copy and allocation-failure checks remain.

The shared runner executes these tests in its ordinary and ASan/UBSan profiles.
They can also be compiled directly with C++17 or C++20 and `-I lib`.
Exception-injection controls run only when C++ exceptions are enabled; the
898/1764 counts above describe those host runs. The shared ARM gate compiles the
applicable assignment cases at `-O2` and `-Os` with exceptions and RTTI disabled.
It does not execute them on an MCU.

`DelegateNullAllocationCheck.cpp` enables heap fallback and a returning assertion
hook. Its 85 checks cover class-specific noexcept allocation returning null,
failed construction and lvalue/rvalue assignment while retaining both inline and
heap old targets, no source constructor call, ordinary false-valued functors, and
empty delegate move assignment still clearing the destination.

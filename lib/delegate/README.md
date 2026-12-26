# tiny_delegate dependency

Unmodified header and MIT license from
[tiny_delegate v1.2.2](https://github.com/shpegun60/delegate/releases/tag/v1.2.2),
commit `dc9bc5220b8133f95ed1eeae68b3276b8d2b717d`.

Header SHA-256:
`e1fd07281e988a310158a7bceee18112841492f73fc6a36e0c38080ac69db0e0`.
Git preserves its original bytes.
[DelegateBytesCheck.py](../../tests/core/ids_and_slots/DelegateBytesCheck.py)
compares the header with this number, line endings aside and without the network,
so a change made here fails. A correction goes to the upstream repository, and
its release comes back whole: the header, the license, the tag, the commit and
the number.

Telemetry's compact Getter/Setter implementation does not depend on this header.
Its `DelegateRefSlot` and `DelegateSlot` do use it; the CMake component `core`
brings this dependency for the complete public umbrella. No Qt dependency, separate
compilation or machine-specific path is required.

All translation units in a program must use the same header revision and
configuration macros. A program that also takes the COBS library compiles it
against this one header, never against a second copy.

What an owned target may rely on - the replacement prepared before the old
target ends, a failed copy or allocation that keeps it, and an owner that is
empty and refuses assignment while its target changes - is upstream's contract
since v1.2.2. The checks that hold it here are in
[DELEGATE.md](../../tests/core/ids_and_slots/DELEGATE.md).

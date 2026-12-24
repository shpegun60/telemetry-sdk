# Fields bound to variables

[`run.py`](run.py) holds [Fields bound to variables](../../../doc/user/FieldsBoundToVariables.md)
to what the SDK does. No board is used.

- [`main.cpp`](main.cpp), built and run: a variable Field borrows the variable
  (the read's address is the variable's) and sees it as it is now; a write
  assigns it; the Model's Config is checked, assigned, then notified with the
  value held, and a value the check refuses leaves the variable and notifies no
  one; a member and an element by path; a `const` variable and `std::cref` are
  read-only and still read in place; `std::ref` with `nullptr` for the check
  notifies only; `guarded()` copies before the guard is let go (the guard moves
  the sequence on as it unlocks), with one lock and one unlock per read and the
  assignment under it; `guarded(std::cref(...))` is read-only; the encoded read
  and write through the Model's runtime entries, the check included, and a const
  variable's encoded write refused as ReadOnly; and a Model of variable Fields
  writes the same descriptor bytes as the same Model of getters and setters.
  A `setting<low, high>()` takes both its bounds and refuses the next value
  outside, NaN, one element of an array and the encoded write; `0.1` as a bound
  of a `float` is `0.1f`; the client is told the range as `range()` tells it.
  In front of a setter - a method, a function, a slot, a lambda, an object with a
  call operator - the same: inside the range it is called once per write, outside it
  and for NaN not at all, by path and through bytes; its own refusal stays, an empty
  owner slot is Unavailable, and `range()` alone lets 99 through.
  The program must report exactly its 45 checks with no failure, and again
  built with `TELEMETRY_VALUE_LIMITS=0`, where the range is kept but not shown.
- [`Negative.cpp`](Negative.cpp), compiled: `CASE=0` holds every accepted form
  and must build; each refused case must fail with its own message - a
  temporary, a `volatile` variable, a check on a const variable, a notification
  on `std::cref`, a check that does not return `WriteResult`, a check of
  another type, a notification that returns a value, a hook that is not
  `noexcept`, a guard that is not `noexcept`, and `guarded()` of a temporary;
  and a `setting()` of a const variable, of a `bool` or of a temporary, with its
  bounds the wrong way round or outside the type, with a second `range()`, and
  with a `check()`; and a `setting()` of a setter with the range written last, with
  a setter that answers `bool`, and of a struct.
- [`Arm.cpp`](Arm.cpp), with `--arm-cxx`, compiled for Cortex-M7 at `-O2` and
  `-Os` and disassembled: a member and an element of a 1 KiB struct read by
  path - from a variable Field and from a `const T&` getter - are the same
  instructions and relocations as the direct load, and a write through a plain
  variable Field the same as the assignment. A write through a `setting()`, of a
  variable and of a method, is the same as the two comparisons written by hand. A
  control pair that differs must be told apart.

```sh
python3 tests/core/field_variables/run.py --cxx g++ --build-dir /tmp/field-variables
python3 tests/core/field_variables/run.py --cxx clang++-18 --sanitize --build-dir /tmp/field-variables-san
python3 tests/core/field_variables/run.py --cxx g++ --arm-cxx arm-none-eabi-g++ --build-dir /tmp/field-variables-arm
```

# The types of a device in a Qt program

What [the page](../../doc/user/DeviceTypes.md) promises, against the relocated installed package. No board; only
ephemeral localhost sockets. `Devices.hpp` is a thermostat in six firmwares and a pump, behind a port that counts what
arrives.

```sh
python tests/device_types/run.py --build-dir <fresh-external-directory> --qt-prefix <Qt kit> --cxx g++
```

- **Refusal** (`Refusal.cpp`). A program that wants everything all the time - it polls every millisecond, writes, calls,
  subscribes, reads files, renames the device and connects again by itself - meets a device with another description:
  - no request of a value, no write, no call and no subscription reached the device, counted at the device; what did
    reach it is on a list, and everything else fails the check;
  - one connection, not a second one; the program is told once, when all of it is over; the words, the name, the
    model, the firmware and the whole description of that device;
  - the firmware changed under a connected program; the right firmware back; a program that connects again whatever
    it was told; a write whose answer was lost before that, after which another device can be connected;
  - a device that does not give its name, or goes away while it is asked for it; the user who gives up meanwhile;
  - a device without a description: its files are read by a program without types, and it is refused by one with them;
  - no set, one, two and not said, two of one name, a name that is not there, and "" for none; a program that was built with
    types and has none.
- **Changes** (`Changes.cpp`). Every kind of change with its line in English; another product told from another firmware, and
  from a renamed group; 20,000 values that all changed and an array of 16,000 numbers in one description; what is no
  description. `run.py` then holds the lines to those the build says ([changes.py](../../tools/telemetry_codegen/changes.py)),
  for each two of fourteen descriptions, both ways, and for a thousand pairs made at random ([pairs.py](pairs.py)), whose types,
  sizes, counts, nesting and order changed under names that stayed (`Layouts.hpp` has the plain cases). Nothing is told as
  changed that reads as it did.
- **Typed** (`typed/`). Programs made by `telemetry_device_types()`:
  - `Typed.cpp`: one value read three ways, every shape of a value written and read, a Command and a Service, read-change-write
    from inside the answer, one change at a time whoever makes it, -5 for a `u32`, a lost answer, an asker that is gone, a
    connection of another device, a session that is gone;
  - `Words.cpp`: Qt's `signals`, `slots` and `emit` as they are, and a group called `signals`;
  - `Kit.cpp`, `Through.cpp`: the types in a library, whose description a linker would leave out. Static, linked directly,
    `PRIVATE`, `PUBLIC`, `INTERFACE`, through a chain of three, through an object library, several ways at once and without
    keywords; an object library, linked and as sources; a shared one; by its file alone, where typed code takes the description
    along and a program that works by name is told at its first connection. No way ends in a connection compared with nothing;
  - `Awkward.cpp`: groups and values with the names of what the generated class is made of, and a group in a group of the same name;
  - `errors/`: each file has to fail, with its reason, at the line that ends with `// here`.
- **Project** (`project/`). A program as it lives, in a folder with a space: by name without Python; the description put in;
  nothing changed and nothing built; another unit, whose places are named until a build succeeds; a renamed value in typed
  C++; cleaned; built as Release, which does not know the project's folder; the description taken away and put back; two
  sets in a call each, and the same once more; the mistakes of the CMake line in words; the SDK's folder inside the project.
- **The installed code generator** does all that the one in the repository does.
- **The example** ([examples/device_types](../../examples/device_types/README.md)) is built and run as its page says: with the right
  firmware it works, the next one is refused, and with the next one's description the renamed value does not compile. The
  page and the example show the same code.

What needs neither a compiler nor Qt - the names of the typed device, and which places of QML and C++ are told of - is in
[tests/codegen/test_session.py](../codegen/test_session.py).

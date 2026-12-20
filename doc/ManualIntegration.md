# Adding the SDK to a project without CMake

An STM32CubeIDE project (or any build that is not CMake) cannot call `find_package(Telemetry)`.
It adds the SDK by hand: some source files, some include directories, sometimes a definition.
CMake writes that list for it, from the same component graph that builds the SDK for everyone else,
so the list cannot drift from the build and nobody keeps it up to date. qmake used to be the second,
hand-kept description of the same graph; it is gone (see [release notes](ReleaseNotes.md)).

## 1. Get the list for your components

Pick the components the program uses ([Modules.md](Modules.md); the NUCLEO example and most devices
need `device`) and let CMake install, once, on any computer:

```sh
cmake -S /path/to/telemetry-sdk -B /tmp/sdk-build -G Ninja \
  '-DTELEMETRY_COMPONENTS=device' -DCMAKE_INSTALL_PREFIX=/tmp/sdk-prefix
cmake --build /tmp/sdk-build --target install
```

`/tmp/sdk-prefix/share/telemetry/manual-integration/` now holds two files with the same content:

- `manual-integration.md`, for people: per component the components it needs, its sources, its
  include directories and its definitions.
- `manual-integration.json`, for tools: the same under `components.<name>`, with
  `sources`, `include_directories`, `definitions`, `language_standard`, `needs` and
  `for_microcontroller`.

Every path is relative to the SDK source root (the folder that holds `VERSION`), and each component's
lists already contain everything it needs, transitively. Components that need Qt are listed as
`for_microcontroller: false` and carry no files. The list is for one SDK version (`sdk_version` in the
JSON): take the SDK sources and the list from the same revision, and install again after updating the SDK.

## 2. Add it to STM32CubeIDE

1. **The SDK sources.** Put the SDK in the workspace as a Git submodule or a plain folder beside the
   project (say `third_party/telemetry-sdk`). Nothing is copied into the project.
2. **Sources.** Add exactly the files under `sources`, no others. *File > Import > General >
   File System*, choose the SDK folder that holds a source, tick that file, and choose *Create links
   in workspace*; or add the files to a `.cpp` of your own as `#include "…/Dispatcher.cpp"` lines
   ([`lib/telemetry/DeviceSources.cpp`](../lib/telemetry/DeviceSources.cpp) is that file for `device`; the
   check below keeps it equal to the generated list). Do not add a whole folder as a source folder:
   `lib` holds sources of other components that this program does not need.
3. **Include directories.** *Project > Properties > C/C++ General > Paths and Symbols > Includes >
   GNU C++*, add every entry of `include_directories` as a file-system path (`lib`,
   `lib/boost_pfr/include`, `lib/magic_enum`, …), each prefixed with the SDK folder. Tick *Add to all
   configurations*.
4. **Definitions.** The same page, *Symbols*: every entry of `definitions` (none today). Project-wide
   switches do not go there by default: they live in the project's own `telemetry_config.hpp`
   (defaults and every switch: [`lib/telemetry/Config.hpp`](../lib/telemetry/Config.hpp)), found on the
   include path like `lwipopts.h` or `FreeRTOSConfig.h`. Put its folder on the include path of
   **every** configuration (Debug and Release in CubeIDE) and of every unit. A unit whose include path
   misses it silently takes the defaults, and since every value joins the structured ABI tag, units built
   with different settings then fail to link where compiled SDK code is linked. A compile definition
   (`-D`) also works; setting one switch both ways is a compile error. The
   program may add its own; the NUCLEO example sets `TINY_DELEGATE_ENABLE_HEAP_FALLBACK=0` to forbid
   the delegate's heap fallback.
5. **Compiler settings.** *C/C++ Build > Settings > MCU GCC C++ Compiler > Language standard:* ISO
   C++20 (`-std=c++20`; the list's `language_standard`). Recommended for a small image:
   `-ffunction-sections -fdata-sections -fno-exceptions -fno-rtti`, and `-Wl,--gc-sections` in the
   linker. Section garbage collection removes whatever the program does not use, so a source that the
   list names but the program never calls costs no Flash.
6. Build. A missing source is a link error (an undefined `dispatchEncoded`, `process`, …); a missing
   include directory is a compile error. Both mean the list was not followed, not that the list is
   incomplete.
7. **The task that owns the server needs a large stack.** `DeviceServer::receive()` runs a request and
   your getters on the calling task's stack. Measured on a Cortex-M7 with this toolchain's compiler, the
   deepest request (a Batch of 32 items) used 2860 bytes at `-Os` and 4352 at `-O0`, the other profiles
   less. Give that task at least **4 KB** in a Release (`-Os`) configuration and **6 KB** in a Debug
   (`-O0`) one, plus the frames of your own getters and the interrupts' exception frames; the
   [table, the margin and what was not measured](../lib/integration/tcp/README.md#the-stack-of-the-task-that-owns-the-server)
   are with the server. A stack of 1-2 KB, common for a small FreeRTOS task, is too small.

## 3. What the list guarantees

- It is written by `cmake/ManualIntegration.cmake` during every CMake configure, from the sources each
  target compiles and the include root of each staged header set recorded by
  `cmake/ManualIntegrationRecord.cmake`, which `cmake/Modules.cmake` calls where it makes the targets.
  Changing a component in `Modules.cmake` changes the list; there is nothing else to edit.
- [`tests/manual_integration/run.py`](../tests/manual_integration/README.md) proves it on every pull
  request, in the Cortex-M7 CI job: it installs the SDK with every component that is not for a
  computer, then compiles and links the `device` program for Cortex-M7 with `arm-none-eabi-g++` and no
  CMake, from the installed list alone. Leaving out one listed source stops the link, and leaving out
  any listed include directory stops the compile; the check runs both and fails if either still
  builds.
- The headers of a component are not isolated here as they are under CMake (`find_package` gives a
  target only the headers of its own closure; here the include root `lib` shows every SDK header). A
  CMake build therefore stays the stricter test of what a component includes.

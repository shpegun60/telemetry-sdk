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

(On Windows any folders do, for example `C:/work/sdk-build` and `C:/work/sdk-prefix`; the CMake and
Ninja that come with the Qt installer under `C:\Qt\Tools` are enough. This step only writes the list;
the firmware itself is built by CubeIDE.)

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
2. **Make the project a C++ project first.** A project that CubeMX or a Cube firmware package
   generates is a C project (it has the C nature only), and CubeIDE then does not build a `.cpp`
   file at all: no error is shown for the file, it is just missing from the object list, and the
   build fails later with *undefined reference* to whatever the file defines. Convert it once
   (CubeIDE's *Convert to a C/C++ Project* command; what it has to achieve is the project nature
   `org.eclipse.cdt.core.ccnature`, which is what was added by hand to `.project` when this was checked
   - the command itself was not clicked, the check ran headless). The Cube template's configurations
   already carry the G++ compiler and G++ linker tools. Check *C/C++ Build > Settings > Tool Settings
   > MCU G++ Linker > General > Linker Script* names the same `.ld` file as the GCC linker: the G++
   linker is the one that links once the project has a `.cpp`, and with the field empty the build stops
   with *Cannot find the specified linker script*. Calls from the C `main.c` into the SDK go through an `extern "C"` function of your own `.cpp`.
3. **Sources.** Add exactly the files under `sources`, no others. *File > Import > General >
   File System*, choose the SDK folder that holds a source, tick that file, and choose *Create links
   in workspace*; or add the files to a `.cpp` of your own as `#include "…/Dispatcher.cpp"` lines
   ([`lib/telemetry/DeviceSources.cpp`](../lib/telemetry/DeviceSources.cpp) is that file for `device`; the
   check below keeps it equal to the generated list). Do not add a whole folder as a source folder:
   `lib` holds sources of other components that this program does not need.
4. **Include directories.** *Project > Properties > C/C++ General > Paths and Symbols > Includes >
   GNU C++*, add every entry of `include_directories` as a file-system path (`lib`,
   `lib/boost_pfr/include`, `lib/magic_enum`, …), each prefixed with the SDK folder. Tick *Add to all
   configurations*. A relative entry is relative to the build directory (`Debug` or `Release`, inside
   the project folder), not to the project folder: for an SDK three folders above the project it is
   `../../../../third_party/telemetry-sdk/lib`, one more `../` than the project-relative path. Use
   the page of the **G++** compiler (the C and the C++ compiler keep separate lists; the SDK is not
   needed by the C one).
5. **Definitions.** The same page, *Symbols*: every entry of `definitions` (none today). Project-wide
   switches do not go there by default: they live in the project's own `telemetry_config.hpp`
   (copy [`telemetry_config_template.hpp`](../lib/telemetry/telemetry_config_template.hpp): every switch with
   its default), found on the include path like `lwipopts.h` or `FreeRTOSConfig.h`. Put its folder on the include path of
   **every** configuration (Debug and Release in CubeIDE) and of every unit. A unit whose include path
   misses it silently takes the defaults, and since every value joins the structured ABI tag, units built
   with different settings then fail to link where compiled SDK code is linked. A compile definition
   (`-D`) also works; setting one switch both ways is a compile error. The
   program may add its own; the NUCLEO example sets `TINY_DELEGATE_ENABLE_HEAP_FALLBACK=0` to forbid
   the delegate's heap fallback.
6. **Compiler settings.** *C/C++ Build > Settings > MCU G++ Compiler > Language standard:* ISO
   C++20 (the list's `language_standard`; the check built *GNU C++20*, `-std=gnu++20`, with GCC 14.3.1). Recommended for a small image: *Do not use exceptions* and *Do not use RTTI*
   (`-fno-exceptions -fno-rtti`) on the same page, *Place each function / data item in its own section*
   (`-ffunction-sections -fdata-sections`, on in the check without being touched) and *Garbage collect unused sections*
   (`-Wl,--gc-sections`, on in the check without being touched) in the G++ linker. Section garbage collection removes whatever the program does not use, so a source that the
   list names but the program never calls costs no Flash.
7. Build. A missing source is a link error (an undefined `dispatchEncoded`, `process`, …); a missing
   include directory is a compile error. Both mean the list was not followed, not that the list is
   incomplete.
8. **The task that owns the server needs a large stack.** `DeviceServer::receive()` runs a request and
   your getters on the calling task's stack. Measured on a Cortex-M7 with this toolchain's compiler, the
   deepest request (a Batch of 32 items) used 2860 bytes at `-Os` and 4352 at `-O0`, the other profiles
   less. Give that task at least **4 KB** in a Release (`-Os`) configuration and **6 KB** in a Debug
   (`-O0`) one, plus the frames of your own getters and the interrupts' exception frames; the
   [table, the margin and what was not measured](../lib/integration/tcp/README.md#the-stack-of-the-task-that-owns-the-server)
   are with the server. A stack of 1-2 KB, common for a small FreeRTOS task, is too small.
9. **Which board it is.** Give the device an ID from the chip's own number, `HAL_GetUIDw0()` to
   `w2()`, and never a constant: with one ID in every board they are one device to the program that
   connects ([how](user/GettingStarted.md#step-11-say-which-device-it-is)).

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
- Each header a component installs also compiles alone against the installed package
  (`tests/modules/run.py`, in the same CI job), so an `#include <telemetry/...>` of any single header
  needs nothing the component does not install. The vendored `boost::pfr` / `magic_enum` trees are
  not part of that check.
- The headers of a component are not isolated here as they are under CMake (`find_package` gives a
  target only the headers of its own closure; here the include root `lib` shows every SDK header). A
  CMake build therefore stays the stricter test of what a component includes.

## 4. Checked on a real project

The steps above were followed on 2026-12-21 on a real STM32CubeIDE project for the NUCLEO-H7S3L8
(STM32H7S3L8, Cortex-M7), built with CubeIDE 2.0's own headless build (`headless-build.bat -data
<workspace> -importAll <project> -cleanBuild Template_Boot/<Debug|Release>`, GCC 14.3.1), never with
STM32CubeCLT. The project was the Cube firmware package's `Templates/Template` (the C `Boot`
project, an LED blinking), with the `device` list from section 1: the nine listed sources linked
into the project (*Create links in workspace*, which CubeIDE stores as `linkedResources` in
`.project`), the three listed include directories on the G++ compiler, ISO C++20,
`-fno-exceptions -fno-rtti`, and one `.cpp` of the program's own (a `DeviceServer` answering a LIST
request, called from `main.c`). It was built outside the repository. Nothing was flashed.

| Configuration | Flags | Flash (text + data) | RAM (data + bss) |
| --- | --- | ---: | ---: |
| Release | `-Os` | 22 440 bytes (22 344 + 96) | 5 024 bytes (96 + 4 928) |
| Debug | `-Og` | 32 472 bytes (32 356 + 116) | 5 044 bytes (116 + 4 928) |
| Debug, as the template ships it (no optimisation level set) | none | does not link: FLASH overflowed by 292 bytes | - |

The RAM figure is the static image only (the linker's `.data` and `.bss`); the task stack the server needs (step 8) is on top of it.

What the check showed, all now stated in the steps above:

- The Cube template is a C project. A `.cpp` file in it is silently not built (no message), and the
  link fails with an undefined reference to what it defines; *Convert to C++* is step 2.
- With the conversion the G++ linker links, and its linker-script field starts empty: the build
  stops with *Cannot find the specified linker script* until it names the `.ld` file.
- The compiler's include paths are relative to the `Debug` / `Release` build directory.
- The H7S3L8 has 64 KB of internal Flash. The SDK's `device` component plus the template fits in
  `-Os` (about a third of the space) and in `-Og`, but not in the template's `-O0` Debug
  configuration. Use `-Og` for Debug on this part, or run the program from the external memory.
- The one-file alternative (`lib/telemetry/DeviceSources.cpp`, one translation unit) builds in
  Release `-Os` to 20 920 bytes of Flash (20 824 + 96), 1 520 bytes less than the nine separate
  files, (probably because the compiler sees the sources together; not isolated). Add it instead of the list, never both.
- What was not established: Debug with the instrument's real firmware, other optimisation levels,
  and running the image (the board was not connected).

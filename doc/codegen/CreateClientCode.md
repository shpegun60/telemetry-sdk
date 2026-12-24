# Create client code

`CreateClientCode.bat` in the SDK's folder opens a small window that makes code for one device.

**What the code is for.** A Telemetry device describes its own values and commands. From that description the program
makes code for *a program of yours* that talks to the device, in C++, TypeScript or JavaScript. With it you write
`device.read<"measure/Voltage">(…)`: a wrong path or a wrong type is an error when your program is built, not in the
field. It is not code for the device's firmware, and to only look at a device you do not need it: the Telemetry client
shows any device as it is.

## Start it

1. Unpack the whole SDK into a folder. From inside the zip file it cannot start.
2. Double-click `CreateClientCode.bat`.

The program needs Python 3.10 or newer. When the computer has none, it asks:

- **Y** downloads Python 3.13 from www.python.org, about 30 MB, checks that it is the expected file, and installs it for
  your user only. No administrator is asked, and no other program on the computer is changed.
- **Any other answer changes nothing,** and nothing is downloaded before you answer. You can install Python yourself, from
  a USB stick too, and start the file again.

Windows may ask once whether to run a file that came from the internet.

## Make the code

1. **Say where the device is.** On the network: its address and port. On a serial port: the port and the baud rate. Or
   open a `descriptor.bin` that was saved from the device with the Telemetry client. Press `Read device`. It is only read;
   nothing is written to it. A device talks to one program at a time, so disconnect the others first.
2. **See that it is the right one:** its name, its ID, its firmware and what it holds. `Show them all` lists every value
   with its unit and its range.
3. **Choose** the languages, the namespace and the folder. The code goes into a folder of the device's own name in the one
   you choose. That name is in plain Latin letters, as some build tools cannot use a space or another alphabet in a path.
4. **Read the list.** Every file is there with what will happen to it - new, updated, the same, removed - before anything
   is made. Then press `Create 9 files`.

Next time the program remembers all of it. After a new firmware: start it, Enter, Enter.

## What to do with the files

The last page shows the path to add to your program and its first lines, which read a value of this very device; both can
be copied.

- **C++:** add the folder `cpp` to the include paths, beside [the SDK itself](../Modules.md).
- **TypeScript, JavaScript:** put the folder `ts` or `js` beside your own files. Nothing else is needed.

The connection is your program's own part. Start from a whole program: [C++ over TCP](../../examples/static_client_tcp/README.md),
[TypeScript](../../examples/client_web/README.md). What the code offers is told in
[Generated C++](GeneratedCppApi.md) and [Generated JS/TS](GeneratedTsJsApi.md).

- **Do not change these files; make them again** when a new firmware changes what the device describes. Until then your
  program and the device no longer match, and the client says so when it connects.
- **Something you did change is not lost.** The program names those files first and keeps your version beside the new
  one, as `Types.hpp.mine`.
- **Keep `manifest.json`.** It tells the program which files are its own.
- The files may go into your version control. The same device gives the same files, byte for byte.

## When something is in the way

The window says what it saw and what to do. Two things it cannot know:

- *The device is busy with another program*, but none is open: a program that was ended without closing its
  connection may hold the device for some seconds more.
- *Another program is using this folder*: a file in it is locked. An editor that only has the folder open is no obstacle.
  Nothing was changed; close the other program and press the button again.

Without the window: [the same from the command line](CodeGenerator.md). What is remembered is in one file,
`Telemetry SDK\create-client-code.json` in `%APPDATA%`; without it the program begins anew.

# Telemetry release notes

Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

[Documentation](README.md) · [Migration guide](StructuredTelemetryV3MigrationGuide.md) ·
[API Map](user/APIOverview.md)

## What may still change

The API is frozen, but for what is so new that nobody has worked with it. Its comment says "May
still change.", and [`api/unfrozen.txt`](../api/unfrozen.txt) names it. You may use it like the rest.
A later version of the same major number, `1.8.0` for one, may rename it, change it or take it away;
this file then says what to write instead. Everything else keeps its promise. Once the comment no
longer says so, the thing is frozen like the rest and stays so.

## Since 1.7.0, not released yet

Compatible: no call and no header changes, and every description is read as before. What goes over the wire in another form
is what a device pushes by itself.

**Firmware that is built anew with this pushes to hosts that are built anew, too.** A device of 1.7.0 or before goes on as it
is with every host. A `DeviceServer` of this version pushes in another form, which a client built before does not know: its
`watch()` is refused, "the device does not push values". The client application polls then; a program of your own that only
watches shows nothing. So build the program first, then the firmware.

- **Pushed values come up to four times as often.** They had their names with them, 8 bytes beside each `float`; now host and device
  agree on a list once, and a push has the values alone. On a serial line of 115,200 baud 300 values come 9.2 times a second,
  where 167 of them were pushed and the rest read 2.5 times; 50 come 46.6 times for 18, 10 come 132 for 72
  ([counted](../tests/wire_cost/table.md)). [A NUCLEO gave](../examples/nucleo_h7s3l8/measure/Lists.md) 9.2, 46.5 and 100, for no period is shorter
  than 10 ms; at 921,600 baud 300 came 72.6 times for 17.2. Nothing changes in a program or in the firmware's own code.
  [How it works](DevicePushedValues.md). May still change.
- **`watch()` takes members and elements:** `session.watch({"scope/Frame.Samples[3]", "motor/Limits.Current"}, ...)`. Those that
  are of one Field are of one reading. An array larger than a reply needs one number more on the device,
  `DeviceServerOptions::partBytes`: with 4,096 single elements of a `float[1024]` go over a serial line that never carried the whole.
- **A pushed value is guarded twice.** A push proves by a CRC-32 that it is of the list that the host wrote, byte for byte. Of 16 million
  frames damaged on purpose 33 passed the line's own check sum, and none this one.
- **With `changed()` a lost push is mended.** All values come again each heartbeat, whatever else goes on changing, so an old one
  stands for one heartbeat at the most, and one more if that push is lost, too. Until now the heartbeat was empty, and what was lost
  with a push stood until it changed again; so it is still with a device built before, and `missed` says it.
- **A device made later goes on pushing to these programs and pages.** Of what a program does not know in it, a mode is not asked for and a state is
  that of one value, which was not read. All else holds.
- `WatchValues::deviceMs` is the device's own clock as it read the values.
- In firmware: `pushFields` counts values, a member and an element too, at 12.5 bytes of RAM each where it was 14, and `rxBytes` no longer
  limits them. The NUCLEO's showcase takes 632 bytes of flash more and 100 of RAM less. `server.push()` is a
  `BasicListEndpoint` now, and to look at only: its `active()`, `sequence()` and `capability()` are there as before,
  `items()` and `subscription()` are not, and `settings()` is new.
- **A web page has it, too.** `push.js` takes a list where the device offers it and ids where it was built before, and a page that has parsed the
  description and gives `start()` what the device offers stays as it is. **Two kinds of page change a line, or they have no pushes from such a
  device:** one with generated code that parses no description gives `items: watchItems([adc.channel1.Gain])` in the place of its `ids`, and one
  that calls `start()` without the capability gives it. `problem` tells both.
- New in `push.js`: `watchItems(model, paths)` for members and elements, `problem`, which says in words why `start()` was false or that the
  device refused, and the place of each value, `item.index`. It weighs 25.7 KB where it was 11.5, and 7.5 for 3.4 with gzip; minified 4.4. Take
  the files of `web/` together: `push.js` needs the `telemetry.js` of the same version.
- [A page that watches a device](../examples/web_watch/README.md) over one WebSocket, and the device and its web server beside it: what to take
  into a page and a firmware of your own, and which files the device has to keep. New.
- `ConnectionSession::pushProblem()` says why a device does not push. One that is newer than the program was said to list no
  `subscribe.bin`; now it is "the device pushes values in a form that this program does not know: build it with a newer SDK", and
  `admissionChanged()` comes when it is known. A program built with 1.7.0 or before still says the wrong thing. May still change.
- For a host without Qt: `BasicListSubscriber`, with `submitDue()` as `Subscriber` has it. For a program that asks how many values fit:
  `ConnectionSession::listCapability()`. May still change.
- **A question before a Command.** `ts::command<&reset>("Reset").ask("All settings go back to the factory's.")`, or `.ask()` without a
  sentence, and the same of a Service: the description says that a person is to be asked before the call. It guards against a slip of the hand and is no lock: the device
  carries out a call that comes, and a Modbus master is not asked ([Commands](user/Commands.md#ask-before-it-runs)). May still change.
- **How many decimals to show.** `.unit("V").decimals(1)` on a `float`, a `double` or an array of them, `telemetry::decimals("gain", 2)` for a
  member: 230.1 where 230.100006 stood. It is for the eye, and every number is sent, compared and recorded whole. One `std::array` does not
  take a Field with decimals and one without ([Value limits](user/ValueLimits.md#how-many-decimals-to-show)). May still change.
- Both are read by `RuntimeSchema` (`limits().decimals`, `askBefore()`), the web client and the Python parser, are constants of generated code,
  columns of `inspect`, rows of `descriptionChanges()` and words of the build: "motor/Reset asks before it runs now". **To show them
  is for your window**: the library asks nobody and rounds nothing.
- A device that uses neither takes the flash it took ([figures](FlashCost.md)); one that serves its description piece by piece, from a
  `DescriptorFile` over a `Descriptor`, 64 bytes less.
- A C++ client took a description with a range, a unit or a step of no byte, which the other two refuse, and refused one of a
  struct with `defaults()` and a member that has no members of its own. Both are as in JavaScript and Python now.
- **Generated C++: make it anew with this SDK** when a device gets a question or decimals. What a generator of 1.7.0 or an older one makes of
  such a device stops the build with an `#error` in `TelemetryBindings.hpp`, and in `RpcBindings.hpp` with it. Every other client since 1.0.0 passes
  over what it does not know.
- `DescriptionChange::What` has two values more, `Ask` and `Decimals`, at its end. A `switch` over it without a `default` does not compile
  with `-Werror` until it names them.
- The NUCLEO's [showcase](../examples/nucleo_h7s3l8/showcase/README.md) has one of each: `motor/Trip` asks, and two values have their decimals.
- **A device may say why it does not take a file:** `resource::Status::NoRoom`, there is no room for it, and `Busy`, not now but perhaps in a
  moment. Your `write()` and `save()` return them, `read()` the second ([when to return which](user/Resources.md#no-room-and-not-now)). May still change.
  **A program built before this version does not know them: over TCP its connection ends, over a serial port that one write fails.** So
  build the programs anew before the firmware says them over TCP. Nothing in the SDK says them by itself.
- **A number that a program does not know is the refusal of one request now, and not the end of the connection**: of a file, a Field, a
  Command, a Service, of one value in a set and of one step in a Batch, in C++, in JavaScript and for the program that makes client
  code. In words: "the device reported an error this program does not know (number 12)", and of a write or a call ": it may have been
  done". The numbers reach you as they came, so a `switch` over a `Status` of a device needs its `default`. The next number that a
  device learns costs no program its connection.
- **The command line tool** says "was not written" and "was not run" only where that is certain, and otherwise ": it may have been done". Its exit codes
  are as they were. An `RpcError` in JavaScript has the same words.
- A rename that the device has no room for, or cannot take or save now, says so. After a number without a name the name is read back before
  "not renamed" is said. A subscription that the device refuses has these words too.
- A `switch` over `resource::Status` without a `default` does not compile with `-Werror` until it names the two.

## 1.7.0: a reading that the serial line lost is asked for again

Compatible: no call, no header and no wire format is taken away or changed. What is new is `ConnectionSession::lostAnswers()`; what
takes another time is a serial device that does not answer.

- **A reading whose answer a serial line lost is asked for again**, where it stood still for 30 s and then ended the connection. An
  answer that is late is asked after first, with a small request that every device answers in its turn, so a slow device is never
  read twice. A Field, ReadMany, a Batch that only reads, files and the lease of a subscription are asked again, twice at most; a
  write, a Command, a Service, a piece of a file and a new name are sent once, as ever. Firmware of any version since 1.0.0 is
  served so, and stays as it is. [What exactly](client/QtConnectionSession.md#an-answer-that-the-serial-line-lost). Two things to know:
  a getter that takes something away as it is read, the next event of a queue say, runs again when its answer was lost; and
  a server of your own has to [answer in order](DeviceFileConventions.md#one-request-at-a-time-and-the-answers-in-order), also
  across its files.
- `ConnectionSession::lostAnswers()`, `lastLostAnswer()` and `answerLost()` say how many the line lost on this connection. May still
  change.
- **A serial device that answers nothing to a reading is given up after 10 s**, where it took the 30 s of a request. A getter that
  takes longer than 10 s ends the connection now, where it was waited for up to 30 s. **A limit that you give yourself is
  waited for as before:** `read(..., 20000)` for a getter of 15 s, and `maxTimeoutMs` as well, with which a device that is off is
  noticed after 30 s, as ever. A write, a Command, a Service and a piece of a file wait their whole limit.
- **When the line loses the same answer three times, the person is told so**: "The line on COM6 loses answers: a value was asked for
  three times and did not arrive. A shorter or a shielded cable helps, or a lower baud rate."
- For a transport or a loop of your own: `client::Packet::limitMs`, `client::defaultTimeoutMs` and `DeviceTransport::gaveUp()`
  ([how](client/QtTransport.md)). May still change.
- The NUCLEO example builds its image for another rate, `-Baud 9600`, and for a line that damages its bytes, `-DamageOneIn 100000`
  ([a bad line](../examples/nucleo_h7s3l8/showcase/README.md#a-bad-line)).
- **The NUCLEO's second example is for whoever opens it second.** What was `bench` is
  [`showcase`](../examples/nucleo_h7s3l8/showcase/README.md), started with `FlashShowcase.bat`. Its page begins with the first five
  minutes: waves on the Plot, a signal beside its spectrum, a motor that speeds up. New in it: the board sends up to 64 values by
  itself, and `/cfg/settings.csv` holds ten of its settings, taken whole with the last piece or not at all. A frame of the scope and its
  spectrum are one value each now, so `scope/Samples` is `scope/Frame.Samples`.
- A `MyDevice.hpp` of your own on that board may say `pushFields` and `files` too. One that does not is built as before.
- For whoever changes the protocol: [`measure`](../examples/nucleo_h7s3l8/measure/README.md), two images for the same board that say what 10, 50
  and 300 values cost it, read, pushed and by Modbus RTU on the same line, and what they cost it on 1 January 2027.
- `DescriptionChange` in C++ that names only some of its members, `{.what = ..., .path = ...}`, compiles with `-Wextra -Werror`.
- A device's push that falls due while its transmitter is busy waits until it is free and goes out then, with the values of
  that moment. Until now it was skipped at once, when the loop asked `outgoing(now, writable)` all the time as
  [the page of the server](../lib/integration/tcp/README.md) shows it: beside a file of 64 KiB from the device 4 pushes came
  where a loop that asked only when it could send had 32. Now it is the same for both. Busy for a whole period, a push is
  still missed, and the host sees it in the sequence. The firmware is built anew for it; nothing of its own changes.
- A subscription to many Fields is taken in a fraction of the time when their IDs grow, as they do in the order of the description: each
  is compared once to see that none stands twice, and not with all before it. 167 values took a NUCLEO 1.9 ms, at every
  renewal of the lease, and its loop did nothing else. IDs in any other order take about what they took. For a firmware built anew.

## 1.6.0: less flash for units and ranges, and a large device that builds faster

Compatible: no call, no header and no wire format changes.

- `SerialTransport::open()` called again while the device was still being found out: the time of the first request went on and
  could end the new opening, a slow port's above all, with "No answer on COM7". Each opening has its own time now. A
  `ConnectionSession` was not affected: it takes a new transport for each connection.
- A Field with a unit, a range, a default or a step has the code of a Field without, where each kind had its own: 40 bytes of
  flash less for a `float` and 194 for a `float[64]`, once for each group that has both.
- **Units, ranges, defaults and steps take less flash.** Build the firmware again and each number that has one is 40 bytes smaller
  or more, an array 36 and once its own size, a `bool` or an enum with a default 100. The NUCLEO's bench device takes 59,802 bytes where
  it took 62,354. For a `constexpr` Model nothing else changes: not the code, not the RAM. What a client reads is the same for
  every Model.
- [What a Field and its options cost in flash](FlashCost.md), measured, and what to do where flash is short.
- The code generator's `inspect` with its JSON sent to a file or another program, `generate --plan` and `ports` ended with an error
  on Windows when a name had a letter outside the code page. What they print is UTF-8 there now, as the table was.
- A struct or an enum called `arguments`, `eval`, `extends`, `finally` or `typeof` gave generated TypeScript that did not compile.
  The type is `types.finally_2` there now. Its name in C++ stays, and so does the one in `device.js`, beside the new one.
- The generated `TelemetryBindings.hpp` and `RpcBindings.hpp` were refused for every device that declares a unit, a range, a step or
  a default. They work with it now, and a struct has the limits of its members there.
- `TypeReflection<T>::initial` gives the defaults of a struct that has no initialisers and cannot be given any
  ([Value limits](user/ValueLimits.md)). May still change.
- **A new member in the middle of a struct says where it stands**, and so does one that is gone: "room/Settings.Tf is new and stands
  before Kd", in `descriptionChanges()` and in the warnings of the build. C++ that writes such a struct in braces may still compile, and
  its numbers from there on go into other members; not when a member only has another name, which is told as gone and as new in one
  place. `DescriptionChange::standsBefore` has the name of the member after it. May still change.
- **A large device with a getter for each Field builds faster.** One `unit()` or `range()` anywhere in it made the compiler spell the
  whole Model for each Field: 1,000 Fields took 131 s of GCC and take 20 now.
  [What a large device costs the compiler](Scalability.md#what-a-large-device-costs-the-compiler) has the figures and what to do
  when it stops at its own limit.

## 1.5.0: a serial port that holds nobody up, and a board that says which one it is

Compatible: no call, no header and no wire format is taken away or changed. A Qt program with a serial port changes nothing and has
this after its next build.

**A program no longer stands still while a serial port opens.** The port of `SerialTransport` has a thread of its own:
`open()` returns at once, a driver that does not come back is given up after 8 seconds, and it holds neither another port
nor the end of the program ([how](client/QtTransport.md#a-serial-port-that-is-slow-taken-or-gone)).

**What did not work is said to a person**: "COM6 is in use by another program. Close it there, then connect again." where
"Cannot open serial port: Access is denied" or "Serial Descriptor discovery timed out" stood. A program that compares these
texts has to compare the new ones.

- A device pulled out is said at once, also where its driver on Windows reports an access refused. That was heard of only
  when a request had waited in vain.
- How long finding out what the device is may take follows the baud rate; it was three minutes at any. A device that stops
  answering is given up by the time of one request, as before.
- When a request was not answered in its time, `lastError()` says "The device on COM6 stopped answering. Connect again when
  it runs." and no longer "Session is no longer current; reconnect explicitly". The request ends as it did, a read with
  `Timeout`.
- `open()` comes back before the port is open: `transportError()` for one that does not open follows some milliseconds later,
  and until then `peerAddress()` is empty and `locallyQuiescent()` false.
- After `close()` the port is free for another opener as before, unless its driver takes longer than 0.1 s to let it go
  ([what then](client/QtTransport.md#a-serial-port-that-is-slow-taken-or-gone)).
- The files may be listed again on a firmware built with an SDK before 1.1.0. That ended the connection to it.
- `setTimeout()` does not bound the opening of the port.

**The list of the serial ports, without a pause**: `SerialPorts` looks for them on a thread of its own and says what each
one is ([how](client/QtTransport.md#which-serial-ports-there-are-serialports)). `QSerialPortInfo` asks every driver while the
program waits.

**Another device after a pulled cable.** A connection mostly ends with a request on its way, and after that `ConnectionSession` took only the same
target again, until the program was started anew. `giveUpRecovery()` lets the next connection be to any device: call it where a person connects
([more](client/QtConnectionSession.md)). `lastError()` names it where it said "Reconnect the previous peer to finish session recovery". Code that tries
again by itself does not call it and looks for the device that went.

**A device made from an example says which one it is.** The [server loop](../examples/device_server_loop/README.md), the
[device integration](../examples/device_integration/README.md) and the [NUCLEO](../examples/nucleo_h7s3l8/my_device/README.md)
examples serve `/telemetry/identity.bin` with the chip's own number as the ID; they served none. Look into the firmware you
made from one: without an ID a program does not know your board again, and with one ID in every board it takes them all for one
device ([what to write](user/GettingStarted.md#step-11-say-which-device-it-is)).

The NUCLEO example reads the calibration of the chip's thermometer there too, once and before the caches are switched on, as ST's
HAL asks of that area. It read it at every read of the temperature.

New: `ConnectionSession::giveUpRecovery()` and `target()`; `qt/SerialPorts.hpp`; and for a medium of your own that says its failures in its own words, the protected
`LinkTransport::setOptions()`, `Texts::unsolicitedFrame` and `malformedFrame`, and `SessionTransport::unanswered()`.
[They may still change](#what-may-still-change).

## 1.4.0: the types of a device in a Qt program

Compatible: an application changes nothing. No wire format, no fingerprint and nothing on the device's side changes,
and code generated without the new option is what it was, byte for byte.

**A Qt program with the types of its device** ([page](user/DeviceTypes.md), [example](../examples/device_types/README.md)).
Put the device's description into the project as `device/descriptor.bin`, one line into `CMakeLists.txt`, and build:

```cmake
telemetry_device_types(thermostat)
```

```cpp
thermostat::Device device{session};
device.room.Limit.read(this, [this](const auto& now) {
    if (!now)
        return say(now.problem());
    device.room.Limit.write(this, now.value() + 0.5F, [this](const auto& answer) {
        say(answer ? "done" : answer.problem());
    });
});
```

- **Another firmware is refused as a whole**, at every connection, before anything is read, written, called or subscribed
  to. `lastError()` says which device it is, or that it is another product; `refusedDevice()` has its description. There is
  nothing to switch on for that, and nothing to switch it off. A program without types compares nothing.
- **What is otherwise in it is said**: `descriptionChanges()` gives rows and lines such as "room/Limit is in K now, was in °C"
  or "room/Settings has its members in the order Ki, Kp, Kd now, was Kp, Ki, Kd".
- **A mistake does not compile**: a misspelt name, a write to a value the device only lets be read, a fraction into a whole
  number, a `double` into a `float`.
- **The build makes the types** when the description changes, with Python 3.10 and without the device. Then it names, with file
  and line, the places in QML and C++ that use a value whose unit, range, type or access is another now, or a struct whose
  members stand in another order, are gone or new, and every name the device lacks. Two devices have a folder each.
- An installed SDK has the code generator with it when it has `qt_connection`: `share/telemetry/tools`. So it can also read a
  device's description, over TCP or a serial port.

The checks and `FlashMyDevice` take COBS at its commit `da93b2f` now. Its sources are those of `2e0abf2`, byte for byte.

New: `ConnectionSession::setTypes()`, `types()`, `RefusedDevice`, `refusedDevice()`; `qt/DeviceTypes.hpp`,
`qt/DescriptionChanges.hpp`; `telemetry_device_types()`; `generate --qt-session`.
[They may still change](#what-may-still-change).

## 1.3.0: a Qt program by names

Compatible: an application changes nothing. No wire format and no fingerprint changes.

**New things may still change for a while**, and say so:
[What may still change](#what-may-still-change). 1.3.0 is the first version that has such.

**A Qt program reads, writes and calls by name, and is told in words** ([page](user/QtByName.md),
[example](../examples/qt_by_name/README.md)):

```cpp
const auto limit = session.endpoint("room/Limit");
limit.read<float>(this, [this, limit](const auto& now) {
    if (!now)
        return say(now.problem());
    limit.write(this, now.value() + 0.5F, [this](const auto& answer) {
        say(answer ? "done" : answer.problem());
    });
});
```

- One shape of answer for a value, a write and a call: true when done, `value()`, `problem()`. `busy()`,
  `refused()` and `unknown()` tell apart a change that has to wait, the device's no, and a write or a call that may have
  been done although no answer came.
- The answer comes once, on a turn of the event loop of its own, so the next request may go straight into it, and
  not at all once the object that asked is gone. Nothing is sent twice.
- A misspelt name or a wrong type is in Qt's log, also when nobody looks at the answer.
- The calls of before - `read(callback)`, `write(value, callback)`, `call(request, callback)` - are what they were.

**A device that another program is using says so.** Connecting to it ended with "The remote host closed the
connection". Now `lastError()` says "Another program is using this device, it seems", what to do about it, and what
else it may be.

**A board with something to show.** Double-click
[`FlashBench.bat`](https://github.com/shpegun60/telemetry-sdk/blob/v1.6.0/examples/nucleo_h7s3l8/bench/README.md), and a NUCLEO-H7S3L8 serves waves, a scope with its
spectrum, a motor that starts, trips and stops, and one value of every type, with nothing connected to it: to try
a client, or a program of your own, with a device that moves. The page says what to try. The simple example to begin
your own device from is `my_device`, as before.

**`COBS_ROOT` set in your own `CMakeLists.txt` is heard.** With the SDK added by `add_subdirectory()`, an ordinary
`set(COBS_ROOT ...)` before it was lost, and the serial transport asked for it all the same.

**Text for a whole number is decimal**, or `0x` for hex. Given to a write by name, `"010"` was eight, as C reads it, and
the device got 8; it is ten now. A `0b` text, which was never described, is refused.

## 1.2.0: code for one device, from a window

Compatible additions to the code generator. No wire format, no fingerprint and no listed name changes.

**`CreateClientCode.bat` opens a window that makes the code.** Double-click it in the SDK's folder: read a
device over the network or a serial port, or open a saved `descriptor.bin`, choose the languages and the
folder, see what will happen to every file, press one button. The last page shows the lines that read a
value of this very device. Where there is no Python 3.10 it asks first; only Y downloads and installs one
([page](codegen/CreateClientCode.md)).

**An update of generated code cannot leave half of it.** Whatever stops it - a full disk, a locked file,
the program ended - the folder holds whole files, and the next run finishes the update or takes it back.
On Windows an editor that has the folder open no longer makes an update fail. `--keep-changed` keeps a file
you changed by hand beside the new one, as `Types.hpp.mine`.

**The generator answers a program.** `--plan --json` says what an update would do and writes nothing;
`--json` gives every answer and every problem a fixed name with its facts
([page](codegen/CodeGenerator.md#answers-for-a-program)). Without the new options every output and exit
code is what it was, but for the words of a `fetch` whose file the device refuses, does not let be read or
gives in a wrong size: they name the reason.

**What a device declares is in the generated code, and can be read.** Units, ranges, steps and defaults are
constants ([C++](codegen/GeneratedCppApi.md), [JS/TS](codegen/GeneratedTsJsApi.md#units-ranges-steps-and-defaults));
`inspect --table` and `--csv` list a descriptor for a person or a spreadsheet
([page](codegen/CodeGenerator.md#read-a-descriptor-inspect)).

**An IDE shows each public header under its module.** With CMake the headers stand in the targets
(`telemetry_core` and the others), where Qt Creator used to list all of them under *CMake Modules*. The
libraries and the installed package are what they were.

**Running CMake again no longer builds everything again.** The SDK copied its headers into the build directory
anew on every run, so each object of your project was older than they are. A copy is renewed now when the content of its
header has changed, and all of them are when the SDK is another version. (Between two releases the version stays the
same: after unpacking an archive of `main` over another one, take a new build directory. So should a script on
Linux that builds a project, replaces the SDK and builds again at once: CMake keeps the time of a copied file there in
whole seconds, and a header replaced in the second in which an object was compiled looks older than it.)

## 1.1.0: an ordinary class is bound as it is, and the compiler checks the buffers

Compatible additions. No wire format, no fingerprint and no listed name changes, so a device and a
host of 1.0.x and 1.1.0 work together. Two things to know before you update:

- **Settings that were skipped without a word may begin to act.** If your project has a
  `telemetry_config.hpp`, look at its include guard. With `TELEMETRY_CONFIG_HPP`, the name an editor
  gives it, everything in the file was skipped: the SDK's own `Config.hpp` had the same guard. 1.1.0
  reads it. So go through the switches in it before you build, and take out what you do not want: a
  feature switched off there, for example, is now really off. A file with `#pragma once` or another
  guard was read before and means what it meant.
- **A build that passed before may stop, on purpose:** a `DeviceServer` whose buffers are too small
  for its `Model` (below).

**An ordinary class is bound as it is.** A class that knows nothing of telemetry needed a `noexcept`
on every bound function and a setter that returns `WriteResult`. Now:

```cpp
class Motor {
public:
	float speed() const { return speed_; }
	void setSpeed(float next) { speed_ = std::clamp(next, 0.0f, 3000.0f); }
	void stop() { speed_ = 0; }
private:
	float speed_ = 0;
};
inline Motor motor;
inline constexpr ts::Model model{
    ts::group("motor", ts::field<&Motor::speed, &Motor::setSpeed>("Speed", motor),
              ts::command<&Motor::stop>("Stop", motor))};
```

- A setter that returns nothing answers `Applied` always, as a `void` Command answers `Executed`. A
  class that clamps or ignores a value tells the client nothing this way; a read shows what it kept.
  To say it, return `WriteResult`.
- `noexcept` is not asked for where exceptions are off (`-fno-exceptions`, as firmware is usually
  built). Where they are on it is, as before. `TELEMETRY_REQUIRE_NOEXCEPT` set to 0 or 1 in
  `telemetry_config.hpp` says it outright, for example 0 in a host test of a firmware's Model. The
  library's calls stay `noexcept`: an exception that leaves a bound function ends the program
  ([details](user/NativeApi.md#noexcept-and-exceptions)).
- This holds for a method, a function, a lambda, a callable object, an `OwnerSlot`, a variable's
  `.check()` and `.onWrite()` and its guard, for Fields, Commands and Services.
- The messages of what is still refused name the way out.

**`setting<low, high>()`: a range written once, shown and kept.** `range()` only shows the limits: a
variable with `.range(100, 5000)` and no check stores 50, a setter that returns nothing is called with
it, and the answer is `Applied`. Now one line does both:

```cpp
ts::setting<100, 5000>("BlinkPeriod", blinkPeriodMs).unit("ms").defaultValue(500)   // a variable
ts::setting<0, 3000, &Motor::speed, &Motor::setSpeed>("Speed", motor).unit("rpm")   // a class as it is
ts::setting<0, 100>("Level", getter, setter)                                        // lambdas
```

A write outside the range, NaN included, answers `InvalidValue`: the variable stays as it was, and a
setter is not called. It takes a number or an array of numbers; `range()` is as it was
([details](user/ValueLimits.md#a-field-of-its-own)).

**A `DeviceServer` whose buffers cannot serve its `Model` does not compile.** One write, one call and
one read go whole. With `rxBytes` smaller than the largest request of the `Model`, or `txBytes`
smaller than its largest reply, that Field, Command or Service could never work: the first request
closed the connection, or the read was refused. The compiler knows both sizes and now says which
option is too small, the bytes it has and the bytes it needs (the frame header is 32 of them). The
default 512 and 2048 are enough for requests of 480 bytes and replies of 2016.

- Make the buffer as large as the message says.
- Or say it is meant: `.partOfModel = true` in the options. One `Model` may be served over a large
  link and a small one; the small one then serves only what fits, as in 1.0.x.

**`subscribe.bin` says what the buffer takes.** It announced `pushFields` whatever `rxBytes` was, so
a subscription to more Fields than one request holds (118 at 512 bytes, 22 at 128) closed the
connection. It announces the smaller number now. `Subscriber::start()` in C++ and
`PushSubscriber.start()` in the web runtime take the device's capability as one more argument and
return false for what it does not offer; without it they do as before.

**A name too long for the device is refused before it is sent.** A rename writes the whole
identity, up to 292 bytes, and a device with small buffers closed the connection.
`ConnectionSession` knows from `batch.bin` how long a request may be: `rename()` refuses such
a name in words, and `maxNameBytes()` says how much room there is. It is no longer constant and
changes with `identityChanged`.

**A host over a serial line may list the files again.** Up to 1.0.2 a list from the start was taken
for a new host: it ended the session, the subscription and the request ids. Now a `DeviceServer`
takes a second write of `session.bin` for the next host. A list only quiets the pushes, until a
request of the session comes or for about a second after the last file request.

- `SerialTransport` drops what the device still sends to the host before, until it has a session.
  A transport of your own over one line does the same with `LinkTransport::Options::sharedLine`.
- A file request is no longer refused at random while a push is arriving.
- A hand-made host that reads files and never writes `session.bin` ends no session. After a host
  that left without a word it meets that host's pushes until their lease ends
  ([details](../lib/integration/tcp/README.md#the-ready-way-deviceserver)).

**All settings in one file of your project.** `telemetry_config.hpp` on the include path has set the
SDK's switches before, as `FreeRTOSConfig.h` does for FreeRTOS, but no document began with it. Now
[telemetry_config_template.hpp](../lib/telemetry/telemetry_config_template.hpp) shows all six with
their defaults: copy it, uncomment what you change
([details](user/NativeApi.md#project-settings-telemetry_confighpp)). A switch means what it meant; a
file with the guard `TELEMETRY_CONFIG_HPP` is read now, see above.

**`tiny_delegate` is v1.2.2, byte for byte.** `lib/delegate` held v1.2.1 with corrections of its own;
they are in the release now. A check compares the header with its SHA-256. The code of the SDK's own
ARM checks keeps its size.

**Two board benches build again.** `tests/structured_protocol/h7s` and `tests/rpc/mailbox/h7s` had not
compiled since the flat catalogs left the API. CI compiles every board bench now, without a board.

## 1.0.2: a device announces what its buffers take

A correction release. Everything that compiled still compiles; no wire format and no fingerprint
changes. One constructor takes three more arguments, with defaults. A firmware takes the fix by
being built with this version; a host needs nothing.

**The error.** A host learns from `/telemetry/batch.bin` and `/telemetry/read-many.bin` how large
a request the device takes and how large a reply it can give, and splits what does not fit. A
`DeviceServer` announced the protocol's largest numbers whatever its `rxBytes` and `txBytes` were:
a Batch of 65535 bytes from a receive buffer of 512, a ReadMany of 32 Fields from one of 128. A
host that believed it sent the whole request, the device closed the connection, and the watch or
the Batch never ran. With the default buffers a Batch of 30 Commands of 8 bytes was enough.

**Now** both files say `rxBytes` and `txBytes` less the 32-byte frame header, at most the
protocol's largest: 480 and 2016 bytes for a Batch and still 130 and 514 for a ReadMany with the
default 512 and 2048. The clients always honoured the numbers, so with a firmware built on this
version a longer watch or Batch goes in several requests, and one that cannot be split is refused
by the client with `BufferTooSmall` before anything is sent. The same holds over a link of whole
frames.

**Very small buffers.** The format has a smallest announcement: 6 and 10 bytes for ReadMany, 10
and 14 for Batch. A device whose buffers are under that plus the header (38 and 42 bytes, 42 and
46) announces it and opens as before. It admits no Field in a ReadMany and nothing with an
argument or a value in a Batch; each Field can still be read on its own.

**A profile built by hand.** `EncodedProfile` does not know the Server's buffers and still
announces the protocol's largest unless it is told. Its constructor already took the Batch's
limits; three arguments after them are ReadMany's:

```cpp
// rx and tx are 256 bytes each.
constexpr std::uint16_t body = 256 - telemetry::protocol::encoded::headerBytes;
tcp::EncodedProfile profile{descriptorBytes, fingerprint, 32, body, body, 32, 130, body};
```

If you build one, name your buffers: see [the TCP server](../lib/integration/tcp/README.md).

**A file a host writes: give the piece's size, with the default buffers too.** `files::FileWriter`
sends pieces of 1024 bytes unless told otherwise, and a `DeviceServer` takes 512 (`rxBytes`) unless
told otherwise. So with both defaults a file longer than 496 bytes closes the connection. This
version does not change that: `start()` takes the piece's size as its third argument, and
`batch.bin` now says what fits. [Device file conventions](DeviceFileConventions.md) has the sum: 496
bytes for the default buffer.

## 1.0.1: the Static client over TCP example builds

A correction release. No installed header, CMake target, ESM export, generated name or wire
format changes, and nothing in an application has to.

**The error.** [examples/static_client_tcp](../examples/static_client_tcp/README.md), the C++
client generated from your own model over TCP, did not compile in `1.0.0`. It called
`TcpTransport::connectToWithEncoded`, which had been removed before the release. It now sets the
target and opens the transport:

```cpp
transport.setTarget(host, port);
transport.open(qt::Opening::encoded(session));
```

Its README and [AsyncClient](client/AsyncClient.md) named the removed call too. No CI job built
the example, so nothing said so.

**So that it is said next time.** Every suite in [tests/](../tests/README.md) has a CI step now.
Three had none: `static_client_tcp`, `stack_measure` and `editor` (the clangd check).

**The repository.** The tests are arranged by topic, and the dated evidence records left
`doc/evidence`; tag `v1.0.0` keeps them.

## 1.0.0: the API frozen

The SDK is version `1.0.0` and its API is frozen. CMake's package policy is now
`SameMajorVersion`: a `1.1` package satisfies `find_package(Telemetry 1.0.0 ...)`, where
`0.1.0` accepted only its own minor.

**Frozen (source compatibility).** Every library is header-only or static, so no ABI is
promised, only the source an application compiles. Frozen are the installed headers of the
38 components outside `detail/`, the CMake package `Telemetry` with its component and
target names, the eight ESM exports with their `.d.ts`, the generator's command line and
generated names, and the numbers of `Status` and `ValueStatus`. [api/listing.txt](../api/listing.txt)
lists them; CI regenerates it and fails when the committed copy is stale.

**Not frozen.** Anything under `detail/`, and the vendored `boost` and `magic_enum` trees.
The wire formats are not part of this version: they keep their own, descriptor 3.1, Encoded 1
and structural metadata 1, and do not change with it. The installed `SDKMetadata.json` said
descriptor `[3, 0]` while every decoder reads 3.1 only; it says `[3, 1]` now (metadata only,
no wire change), and `tests/sdk_packages` holds it equal to the decoders.

**Policy.** An addition is a minor or patch release. Removing or changing a listed line
needs a higher major version and a release note in the same pull request; on a pull request
CI fetches the base and fails otherwise. The lines
[that may still change](#what-may-still-change) do not. A change inside a signature that no compiled
consumer uses (a default argument, a narrowed template) is not in the listing and stays
the reviewer's.

**What the listing does not guard.** [api/listing.txt](../api/listing.txt) guards only against
part of the incompatible interface changes; it does not guarantee compatible behaviour. Behaviour
is held by the regression suites, which stay as important as before: the four-surface
`tests/sdk_conformance`, the `tests/client_web` traces, `tests/docs` and the Cortex-M7
compile-and-link job in CI.

**`ValueStatus::InvalidPayload` is 4, with 3 reserved - frozen and confirmed.** 3 was the
Dynamic client's `TypeMismatch`, which no client produced. The number stays 4 because
recordings and the client's JSON export already store it; renumbering would misread them.
The owner confirmed this on 2026-12-21: a number stored in a file or sent on a wire is part
of the contract, so it is listed with the other frozen numbers and does not change.

**Versions.** The owner's policy, in plain words: `1.0.x` fixes errors without breaking the
API; `1.1.0` adds compatible features; `2.0.0` is for incompatible changes. `1.0.0` means the
public API is stable enough to use, not that the library is perfect.

## 2026-12-21: A request that ends with its admission says `Stale` in every client

A request cancelled because its admission ended - by `invalidate()` or `close()` - is
`Cancelled` with the value status `Stale` in all four clients (C++ and JS, Static and
Dynamic). The Dynamic clients already said so; the Static clients said `NoValue`: a typed
C++ result (`Result<T>`, not `Result<void>`), a Static JS single result, a ReadMany and a
Batch. Code that tested `valueStatus === NoValue` on a `Cancelled` Static result after
`invalidate()` or `close()` tests `Stale` now; `status` is unchanged. An explicit
`cancel()` of one request is not an ended admission and keeps `NoValue`. Also, Dynamic JS
`confirmQuiescence()` now accepts the evidence after a recovery, as the C++ clients do.

## 2026-12-20: 38 CMake components instead of 49, and none of them heavier

The components that only staged one header, or that a program takes together with
its neighbour, are folded. Selecting a component alone still adds no object code
and no dependency on Qt, a Model or Resource that it did not have: every folded
part is a header, and a Cortex-M7 program that selects one builds to the same
`.text`, `.rodata`, `.data`, `.bss` and stack frames as before (the table is in the
pull request). `find_package(Telemetry COMPONENTS ...)` and `TELEMETRY_COMPONENTS`
still accept the old names, and `Telemetry::<old>` is the same target as
`Telemetry::<new>`, so no build has to change at once; the new names are the ones the
documents and tests use.

| Old name | Now |
| --- | --- |
| `read_many_static_client`, `batch_static_client` | `client` |
| `read_many_client`, `batch_client` | `dynamic_client` |
| `read_many_workbench`, `batch_workbench` | `workbench` |
| `resource_wire` | `resource` |
| `encoded_wire`, `rpc_wire`, `identity_wire`, `modbus_wire`, `values_wire` | `wire` |

What a selection now also sees, as headers only: `client` the other typed header and
`wire`; `dynamic_client` and `workbench` the ReadMany and Mixed Batch headers and,
through `client`, `wire`. Declined: `files_workbench` into `workbench` (it needs
`files_client` and so the Resource headers), `tcp_wire`, `link`, `tcp_link`,
`values_reader` and the servers, each of which would give a consumer a dependency it
does not have. The dead header-filter patterns of `core` (`client`, `protocol`) and
`resource` (`telemetry`) are gone; `resource` now ships `resource/protocol/Wire.hpp`
and `Packets.hpp`, so only `Protocol.hpp` stays with `resource_protocol`. The one table
of components is [Independent modules](Modules.md#components).

## 2026-12-20: One way to open a transport: a target, then an opening

`SessionTransport::open` takes an `Opening` instead of an integer. `Opening` is made only
by `Opening::descriptorOnly()` (the Descriptor alone; nothing is written to the device) and
`Opening::encoded(session)` (the Encoded profile under a nonzero session); it has no
conversion from an integer, so `open(0)` does not compile. `encoded(0)` still ends in
`transportError()`, as a zero session did. `TcpTransport` and `SerialTransport` keep
`setTarget(...)` and `open(...)`; every other way in is removed:

| Removed | Replaced by |
| --- | --- |
| `TcpTransport::connectTo(host, port)` | `setTarget(host, port)`, `open(Opening::descriptorOnly())` |
| `TcpTransport::connectToWithReadMany(host, port, session)` | `setTarget`, `open(Opening::encoded(session))`: it admits a device with ReadMany and no Batch, and the reverse |
| `TcpTransport::connectToWithEncoded(host, port, session)` | `setTarget`, `open(Opening::encoded(session))` |
| `SerialTransport::connectTo(port, baud)` | `setTarget(port, baud)`, `open(Opening::descriptorOnly())` |
| `SerialTransport::connectToWithEncoded(port, baud, session)` | `setTarget(port, baud)`, `open(Opening::encoded(session))` |
| `SerialTransport::setReadManyDiscovery(bool)` | nothing to set: after `ready`, check `readManyCapability()` and close with your own words |
| `LinkTransport::discover()`, `discoverWithReadMany()`, `discoverWithEncoded()`, `discoverSerial()` (protected) | one protected `discover(Opening)`; `Options::deviceListsProfiles` says whether the device lists its profiles (serial) |
| `DescriptorBootstrap` and `DescriptorDiscovery`: `reset(bool requireReadMany)`, `resetOptionalReadMany()`, `resetSerial(session, bool requireReadMany)` | `reset()`, `resetOptionalEncoded(session)`, `resetSerial(session)` |

What changes in behaviour: a device with no `read-many.bin` used to be refused in discovery
(`Refusal::Capability`) when ReadMany was required; it now connects, and the caller that
requires ReadMany checks `readManyCapability()` after `ready` (the Inspector example closes
the connection and says why). A malformed capability file stays `Refusal::Capability`. A
zero session is reported through `transportError()` once the caller's turn has ended on
both media (TCP reported it at once). `ConnectionSession` is unchanged:
`connectTcpReference()` and `connectTransport()` stay, and it opens with
`Opening::encoded(lastSession + 1)`. A class that derives from `SessionTransport` overrides
`open(Opening)`.

## 2026-12-20: The serial transport is a link and a framer under LinkTransport

`SerialTransport` no longer keeps its own timers, staging and discovery loop: it is a
`LinkTransport` over a `SerialLink` (the port) and a `CobsFramer` (the COBS frames),
as `TcpTransport` is over `TcpLink`. Nothing public changed: `connectTo`,
`connectToWithEncoded`, `setTarget`, `open`, `setReadManyDiscovery`, `epochSession`,
`setWriteChunkBytes`, `setTimeout` and the static limits are as they were, and so are
the bytes on the line, the airtime deadline, the epoch-session fallback, the error
texts and the `peerAddress()` JSON; `tests/serial_trace` holds that. `SerialTransport`
is now a `LinkTransport` (so also a `SessionTransport`); it is `final`, so nothing
derives from it.

What a serial session gains is what a TCP one has with files: when the device lists its
files but its descriptor cannot be used, the session stays open for the files
(`filesOnly()`, `filesOnlyReached()`) instead of failing, Resource requests can be
staged and their replies are delivered, `discoveryProgressed()` reports the descriptor
being read, and a device's push is delivered as `pushReceived()` instead of ending the
connection. Resource frames still have to fit the serial profile's 2048-byte body. A program
that drives `SerialTransport` directly and waits for `descriptorReceived()` or
`transportError()` must also handle `filesOnlyReached()`: a device with a listed but
unusable descriptor used to end in `transportError()` and now ends in `filesOnlyReached()`. The
`read_many_uart` example does.

For `LinkTransport` subclasses: `Options` carries a `Texts` member (the wording of the
failures; the defaults are TCP's), `Link::writesWholeFrames()` marks a medium that fails
a short write, two protected hooks, `discoveryExchangeTimeoutMs()` and
`packetTimeoutMs()`, set a deadline per exchange (and refuse a packet), and
`discoverSerial()` is discovery for a device that lists its profiles.

## 2026-12-20: An admission says why it was refused in every client

JS Static `admit(header, session)` returned a `boolean`; the other three clients
return a status. It now returns `ClientStatus` too, so a program learns why an
admission was refused in all four. **Breaking for JS Static callers:**
`Status.Ok` is `0`, which is falsy, so `if (!client.admit(...))` now takes the
success branch as the failure branch. Write `client.admit(...) !== Status.Ok`.

| Refusal | JS Static before | JS Static now (as the other clients) |
| --- | --- | --- |
| admitted | `true` | `Status.Ok` |
| client `close()`d | `false` | `Status.Closed` |
| a recovery pending | `false` | `Status.RecoveryRequired` |
| a request, a confirmation or the missing `confirmQuiescence()` in the way | `false` | `Status.Busy` |
| session not a non-zero 32-bit integer; header not bytes | `false` | `Status.InvalidArgument` |
| header of the wrong length or one the descriptor identity refuses | `false` | `Status.NotAdmitted` |

JS Dynamic `admit(schema, header, session)` passes the same status through. Two
refusals changed to say what C++ Dynamic says: a session of `0` or out of range was
`NotAdmitted` and is now `InvalidArgument`; a header that does not match the schema
was `InvalidArgument` and is now `NotAdmitted`, and so is a schema that is not a
parsed `RuntimeSchema` (C++ Dynamic: `!schema.valid()`).

Return types of the session lifecycle, per client (only `admit` differed):

| Member | C++ Static | C++ Dynamic | JS Static | JS Dynamic |
| --- | --- | --- | --- | --- |
| `admit` | `Status` | `Status` | `ClientStatus` (was `boolean`) | `ClientStatus` |
| `confirmQuiescence` | `bool` | `bool` | `boolean` | `boolean` |
| `invalidate` | `void` | `void` | `void` | `void` |
| `close` | `void` | `void` | `void` | `void` |
| `resetSession` | none | none | `void` | none |

`confirmQuiescence` answers a yes-or-no on evidence in all four, so it stays a
boolean; no client was given a member it did not have.

## 2026-12-20: qmake support ends; a project without CMake takes the list CMake generates

The `.pri` manifests under `lib/`, the `.pro` files of examples and tests, and the qmake test
runners and CI jobs are removed. CMake is the only description of the component graph. The
`CONFIG += telemetry_*` / `resource_telemetry*` selections go with them; their CMake components are
`core` (`telemetry.pri`), `resource` and `resource_protocol` (`resource.pri`), `resource_adapter`
(`resource_telemetry`), `rpc_server` (`resource_telemetry_rpc`), `rpc_sessions`
(`resource_telemetry_rpc_sessions`), `rpc_client` (`telemetry_client_rpc`), `encoded_backend`,
`rpc_backend`, `encoded_server`, `read_many_client`, `batch_client`, `batch_server`, `tcp_server`,
`tcp_encoded_profile`, `dynamic_client`, `inspector` and `workbench`.

A project that cannot use CMake (STM32CubeIDE) adds the SDK by hand from a list CMake generates from
the same graph: every install writes `share/telemetry/manual-integration/manual-integration.md` and
`.json` (per component: its sources, include directories, definitions and the components it needs).
Nobody edits the list, and the Cortex-M7 CI job compiles and links a device from the installed list
alone, with no CMake, and fails when a source or include directory is missing from it. How to use it:
[Adding the SDK to a project without CMake](ManualIntegration.md). The examples that qmake
built are built by CMake (`examples/structured_client`) or by the test runners.

## 2026-12-20: One client API: one `ValueStatus`, one set of operation names

The four clients (C++ Static and Dynamic, JS Static and Dynamic) say the same thing
the same way. A program's outcomes do not change; only names, one number and one
argument order do.

**One `ValueStatus`.** `client::ValueStatus {Ok, Stale, NoValue, InvalidPayload}` is
defined once, in `client/ClientResult.hpp`, and `dynamic::ValueStatus`,
`read_many::ValueStatus` and `batch::ValueStatus` are that type. Gone:
`client::StaticValueStatus`, `read_many::StaticValueStatus` and
`batch::StaticValueStatus` (say `ValueStatus`), the JS `BatchValueStatus` (say
`ValueStatus`; it was the same object), and the value `TypeMismatch` of the Dynamic
client's status. No client ever produced `TypeMismatch` for a binding that is
current: its three sites (a Dynamic result, a ReadMany result, a Batch result) ran
only after `isCurrent()` had passed, which already means the contract matches, and
now report `Stale` if they were ever reached. Code that names
`ValueStatus::TypeMismatch` stops compiling; delete the branch.

**The numbers are fixed.** `client::ValueStatus` is `Ok = 0, Stale = 1, NoValue = 2,
InvalidPayload = 4`, pinned by `static_assert`s beside the enum. 3 was the Dynamic
client's `TypeMismatch`; it is reserved, never produced and never reused. The
Dynamic client's numbers are therefore exactly what they were, and the UX
recordings, which store them (`value_status` in `batches` and `samples`, and the
client's JSON export), keep their meaning: no schema change, no reader mapping.
The Static clients' `InvalidPayload` changes from 3 to 4. Nothing stores a Static
client's number: no wire frame carries it (the wire has its own item status), and
the UX library and the client record only results of the Dynamic client
(and its ReadMany and Batch). Code that compares by name does not notice.

**Operation names.**

| Client | Before | Now |
| --- | --- | --- |
| C++ Dynamic | `readField`, `writeField` (`read`, `write` already forwarded to them) | `read`, `write` |
| JS Dynamic | `readField`, `writeField`, `writeFieldPreserving` | `read`, `write`, `writePreserving` |
| C++ Static, C++ Dynamic | `admitDescriptor(header, session)` beside `admit` | `admit(header, session)` only |
| C++ Static, C++ Dynamic | `invalidateAdmission()` beside `invalidate()` | `invalidate()` only |
| JS Static | `openSession(session, header)` | `admit(header, session)` (the arguments swap) |
| JS Static | `invalidateAdmission()` | `invalidate()` |
| C++ Static, JS Static | `confirmSessionClosed(session)` of the client | `confirmQuiescence({session, true, true, true})`; the Backend hook `confirmSessionClosed` stays |

The Workbench and Inspector models keep their own `readField(binding, callback)`:
they are models over a client, not one of the four clients. JS Static keeps
`resetSession()`. Its client-level `confirmSessionClosed(session)` is gone: call
`confirmQuiescence({session, txReleased: true, oldFramesExcluded: true,
remoteSessionClosed: true})`. The backend hook of that name stays.

There are no deprecated aliases: the old names are removed, not kept for a release.

## 2026-12-20: The slot and detail headers that only forwarded are gone

Ten headers left from the move to `lib/common` only included their new place. Include
that place instead: `<telemetry/slot/TelemetryDelegateSlot.h>` is `<common/DelegateSlot.hpp>`,
and likewise for `TelemetryDelegateRefSlot.h`, `TelemetryFunctionSlot.h`,
`TelemetryContextFunctionSlot.h`, `TelemetryOwnerSlot.h` and `TelemetrySlotTraits.h`
(`<common/SlotTraits.hpp>`); `<telemetry/detail/Owner.hpp>`, `Target.hpp` and
`SlotCallable.hpp` are `<common/Owner.hpp>`, `<common/Target.hpp>` and
`<common/SlotCallable.hpp>`; `<telemetry/core/Compiler.hpp>` is `<common/Compiler.hpp>`.

## 2026-12-19: A session over the transport it is given

`qt::ConnectionSession::connectTransport()` takes any `qt::SessionTransport`,
given where it connects: `TcpTransport` with `setTarget(host, port)`, or
`SerialTransport` with `setTarget(port, baud)` ([how](client/QtConnectionSession.md#another-medium-connecttransport)).
`read_many_serial` connects a session over a PTY, reads a Field and connects again.
`connectTcpReference()` stays and calls it.

`LinkTransport` now derives `SessionTransport`. A class of one's own over it says
`target()`, where it connects (`"tcp:host:port"`, `"serial:COM6"`), and
`open(requestedSession)`, which connects and discovers under that ID.

## 2026-12-13: A getter that ends the connection while a push is made

`qt::DeviceListener` closed the server inside it when a Field's getter, run for a
device-pushed value, ended the connection or ran an event loop in which the
client left. It now ends right after, as it did for a request.

## 2026-12-13: A device served from a computer

`tcp::DeviceServer` owns no socket, so every emulator and test wrote its own
around it. `qt::DeviceListener`, the optional component `qt_device_server` on Qt
Network, is that part: it opens a TCP port, takes one client at a time, feeds the
server what arrives and sends what it gives, the reply before a push and never
more than one frame ahead of the network
([how](../lib/integration/tcp/README.md#from-a-computer-devicelistener)).
Nothing changes for a firmware: the portable components have no Qt, no socket and
no new dependency.

## 2026-12-13: The limits of a Service's reply

A path reads a Service's request, so the units and ranges its reply declares -
already in the descriptor, with the reply's struct - had no reader. C++
`RuntimeSchema::limits(service->responseTypeId, "voltage")` and JS
`typeLimits(model, service.responseTypeId, 'voltage')` read them by type; the
rules are those of a path ([Value limits](user/ValueLimits.md#what-a-client-reads)).
Nothing changes on the wire or for a producer.

## 2026-12-13: One get<I>() shape for a ReadMany and a Batch item

The last point of ROADMAP A1 (the client's `doc/CLIENT_SYMMETRY.md`, S1). A Static
ReadMany result's `get<I>()` gave the item and a Static Batch result's an
optional item; both now give the item, usable directly
(`item.hasValue()`, `item.value()`, `item.operation`) or as an optional
(`item->hasValue()`, `*item`, `if (item)`). An item is true when it came from a
reply read whole. A Batch item no reply published - the Batch timed out, was
cancelled, or its reply could not be read - is false, has no value and carries
the Batch's outcome without its payload, never a success (`MalformedReply` when
that outcome itself says Ok).

A Batch item is no longer a `std::optional`, so two of its uses change:
`has_value()` does not compile - write `if (item)` - and `value()` gives the
typed value, where the optional's gave the item (now `*item`). Do not name the
result `std::optional<StaticBatchItemView<T>>`: built from an item, such an
optional is always engaged. `auto` is right.

## 2026-12-13: A Batch's outcomes kept when a value cannot be read (C++ Dynamic)

The last step of ROADMAP A2. A Batch reply read whole with a successful item's
DTO that is not canonical no longer publishes zero items in the C++ Dynamic
client: every item keeps its outcome - Accepted, Executed, refused - and carries
`InvalidPayload` with no value, as the C++ Static and both JS clients already
did. A reply that breaks the Batch wire rules still publishes no item.

## 2026-12-13: One rule for admitting again

ROADMAP A5 (the client's `doc/CLIENT_SYMMETRY.md`, G4), the owner's rule of 13
December 2026: every re-admission needs confirmed quiescence, and the client's
own generation is kept apart from the wire session
([one rule](client/AsyncClient.md#one-rule-for-admitting-again)).

- The C++ Static client and the JS Static client now take
  `confirmQuiescence({session, txReleased, oldFramesExcluded, remoteSessionClosed})`
  before every admission after the first, as the Dynamic clients already did:
  C++ `admit()` returns `Busy` without it, JS `openSession()` returns `false`.
  `confirmSessionClosed(session)` stays as the older name for a recovery.
  `client::Quiescence` is the evidence type for every C++ client
  (`dynamic::Quiescence` is the same).
- The wire session no longer has to rise: it is non-zero, and after the evidence
  it may repeat (the Encoded backend's and both Static and Dynamic clients'
  "newer session" checks are gone). Each client counts its own admissions -
  C++ `generation()`, JS `generation`, the Dynamic clients' epoch and token - and
  Static ReadMany and Batch bindings check it, so a binding of an earlier
  admission is refused even when the wire session is the same.

## 2026-12-13: One rule for a reply that cannot be read (JS and TS)

ROADMAP A2, the JS and TS clients, after the C++ ones. Every JS result carries
`valueStatus` (`ValueStatus`: `Ok`, `NoValue`, `InvalidPayload`, `Stale`;
`BatchValueStatus` is the same object): a decoder that throws, or a ReadMany body
that is not canonical, now resolves with status `Ok` and `InvalidPayload` - it
was `CodecError` - and a session replaced during decoding gives `Ok` and `Stale`.
ReadMany items carry their own `Ok` or `NoValue`; a Batch whose values cannot be
used gives every item its status, as C++ does. A Service whose response type is
Void (`responseTypeId` 0) has `NoValue`. The Dynamic client and the Session read
the Static result's status instead of inferring it from `CodecError`. C++
`Result<void>` carries `valueStatus` too, always `NoValue`. The four-surface
conformance suite now covers a reply corrupted in transit and a write whose reply
is lost ([one rule](client/AsyncClient.md#one-rule-for-a-reply-that-cannot-be-read)).

## 2026-12-13: Descriptor discovery on a microcontroller

ROADMAP A4 (the client's `doc/CLIENT_SYMMETRY.md`). `files::DescriptorDiscovery`
(`<integration/files/Discovery.hpp>`, module `files_client`) is the discovery
before admission - the file list, the descriptor, `session.bin`, `read-many.bin`
and `batch.bin` - without Qt or heap, for a client on a microcontroller
([how](DeviceFileConventions.md#on-a-microcontroller-filesdescriptordiscovery)).
The Qt transports' `qt::DescriptorBootstrap` is now its Qt face, with the same
profiles and refusals; `descriptor()`, `capability()` and `batchCapability()`
return their bytes by value, and it moves but does not copy. `qt_transport`
depends on `files_client`. A Resource path check (`validPath`) no longer reaches
`std::string_view::substr()`, whose `out_of_range` throw a client built without
exceptions would otherwise link.

## 2026-12-13: One rule for a reply that cannot be read (C++)

ROADMAP A2 (the client's `doc/CLIENT_SYMMETRY.md`: G1-G3), the C++ clients;
JS/TS follow. The owner's choice, 13 December 2026:
- **G1.** A Static typed operation whose reply cannot be read as its response
  completes with status `Ok` and the new `Result<T>::valueStatus`
  `InvalidPayload`, no value - it was `CodecError`. The device did it, so the
  operation is not to be sent again as failed. Code that called `value()` after
  `succeeded()` checks `hasValue()`: `value()` aborts without one.
- **G2.** A reply of another operation than the request's is `InvalidPayload`
  everywhere: the Static typed operation reads no value from it, and the Dynamic
  single operation, ReadMany and Batch say `InvalidPayload` where they said
  `TypeMismatch` (kept for a schema that no longer matches a binding).
- **G3.** A Static ReadMany reply that cannot be read whole publishes no item's
  id or status, as the Dynamic one does
  ([one rule](client/AsyncClient.md#one-rule-for-a-reply-that-cannot-be-read)).

## 2026-12-13: A value kept after its callback, and a Batch request that owns its bytes

ROADMAP A8 (the client's `doc/CLIENT_SYMMETRY.md`: D4 and D5).
`runtime::OwnedValue<Bytes>` (`<telemetry/runtime/OwnedValue.hpp>`) copies a
view's bytes - a whole value or a part of one - with its schema and type, inline,
and reads them later through `view()`, `Stale` once that schema is replaced
([usage](client/DynamicClientUsage.md#a-value-after-its-callback)).
`batch::BatchRequest<Items, Bytes, Scratch>` holds a Batch's payloads and its
request scratch, and `batch::batch(client, binding, request, callback)` submits
it ([Mixed Batch](client/MixedBatchEncoded.md)). Neither uses the heap.

## 2026-12-13: A Field written from a plain value

ROADMAP A7 (the client's `doc/CLIENT_SYMMETRY.md`: D2). The Dynamic client's
`write(binding, value, callback)` and a path handle's `write(value, callback)`
take a number, a bool or an enum's integer for a whole scalar or enum Field and
encode it as the Field's own scalar - no `DynamicValueWriter`, original bytes or
scratch ([usage](client/DynamicClientUsage.md#admission-and-calls)). A value that does
not fit the Field - out of range, a fraction or a non-finite number for an
integer, a bool for a number or the reverse - is refused with `InvalidArgument`
and nothing is sent.

## 2026-12-13: A Dynamic client for a PC without sizing anything

ROADMAP A6 (the client's `doc/CLIENT_SYMMETRY.md`: D1 and D3). D1, an endpoint
by path and `findCommand`/`findService`, was already there. D3:
`runtime::OwnedSchema` (`<telemetry/runtime/OwnedSchema.hpp>`) copies a
descriptor and parses it into tables sized from its own counts, so a PC program
guesses no array budget; `dynamic::HostDynamicClient<N = 16>`
(`DynamicClient<N, 16384, 1536>`) has callback room for a ReadMany's or a
Batch's completion, which the default 192 bytes refuse
([on a PC](client/DynamicClientUsage.md#on-a-pc)). Both allocate or are large: a
microcontroller keeps the caller-sized workspace and the defaults.
## 2026-12-13: The generator emits C++, JS and TS only

ROADMAP B5 (the client's `doc/CLIENT_SYMMETRY.md`). The GUIs use the Dynamic
client, which reads a device's descriptor at run time; the Static GUI left the
UX library earlier, and with it the `telemetry-ux-codegen` extension that the
generator's QML target and UX starters called. They go now: `--targets qml` and
`--ux-starter` are refused before anything is written, the emitter seam
(`tools.telemetry_codegen.emitter_api`) and the module-free `telemetry-codegen`
distribution that pinned core and UX together are removed - install
`telemetry-codegen-core` - and so are `GeneratedQmlApi.md` and
`UXGeneratorExtension.md`. Generated C++, JS and TS, `--client-runtime`,
`--structural-metadata` and `--wire-editing` are unchanged.
## 2026-12-13: The generated client linked for a Cortex-M7

ROADMAP A3 (the client's `doc/CLIENT_SYMMETRY.md`: S5, closing G7). The
generated (Static) client was compiled for ARM but never linked in the
Cortex-M7 job. [`tests/client_handles/arm.py`](../tests/client_handles/README.md#on-a-cortex-m7)
now links a read, a write, a Command and a Service by path for a Cortex-M7 at
`-Os` and `-O2` and holds each image to no allocation, no path text and budgets
for its code (8000 and 11000 bytes) and its largest stack frame (640 and 512
bytes); with ARM GCC 13.2 it measured 6264 and 8444 bytes, frames of 512 and
384. The CI's Cortex-M7 job runs it.

## 2026-12-13: A push nobody asked for reaches the host

ROADMAP SUB-2 (1). `ConnectionSession` no longer drops a push this session
did not ask for - another session's, or one a device sends on its own: it goes
to `setUnsolicitedPushCallback(callback)` with its session, sequence and
Fields (ReadMany items with their ids), and `unsolicitedPushes()` counts it on
the connection ([the Qt session](client/QtConnectionSession.md#device-pushed-values-watch)).
`subscribe::parseAnyItems(body)` reads such a push's Fields against no
subscription; `BasicSubscriber::session()` names the session a subscription
was made on, so a stopped watch's last pushes stay its own.

## 2026-12-13: One name per idea in the Static and Dynamic clients

ROADMAP A1 (the client's `doc/CLIENT_SYMMETRY.md`: N1, S1, S2, S3). Nothing
is removed; the older names stay:
- the Static client admits and invalidates as the Dynamic one does:
  `admit(header, generation)` and `invalidate()` (`admitDescriptor`,
  `invalidateAdmission`);
- the Dynamic client reads and writes as the Static one does: `read(binding,
  callback)`, `write(binding, payload, callback)` (`readField`, `writeField`);
- one `client::StaticValueStatus` for a ReadMany and a Batch item -
  `read_many::StaticValueStatus` and `batch::StaticValueStatus` name it;
- a ReadMany item has `valueIf()`, the value or `nullptr`, as a Batch item has;
- `get<I>(result)` for a ReadMany or a Batch result, without `.template` in a
  generic callback ([ReadMany](client/StaticReadMany.md), [Batch](client/StaticBatch.md));
- the generated client names the Batch's storage with its codec:
  `device_api::client::BatchStorage<decltype(request)>`.

A ReadMany result's `get<I>()` still gives the item and a Batch result's an
item that may be missing; the confirmation of a closed session
(`confirmSessionClosed`, `confirmQuiescence`) waits for one re-admission rule
(N3).

## 2026-12-12: Modbus RTU and device identification

ROADMAP MB-1, MB-1e. `modbus::Server::serveRtu(frame, reply)` serves one RTU
frame - address, PDU, CRC-16 - and gives the reply frame; a bad CRC, a short
frame or another device's address gets no reply, and a broadcast write runs
unanswered. `rtuFrameSilenceMicroseconds()` and `rtuCharacterGapMicroseconds()`
give the silences a UART finds frames by. Finding frames stays the
application's, as the socket is for TCP.

Function code 43/14, Read Device Identification, answers from
`setIdentity(identity)` - the `IdentityFile` behind `identity.bin` - and from
the map's new `mb::vendor("...")`: vendor, model, firmware, the user's name and
the unit's id, at conformity level 0x83 ([the user guide](user/ModbusServer.md#serve-it),
[the design](ModbusMap.md#rtu-and-device-identification-mb-1e)).

## 2026-12-12: Commands and Services on the Modbus map

ROADMAP MB-1, MB-1d. A Modbus map now carries every Command and Service
after its Fields. Each is a request and a call number in holding registers
and a response and a status in input registers ([the user guide](user/ModbusServer.md#commands-and-services),
[the design](ModbusMap.md#commands-and-services-mb-1d)):
- one write of the whole request and a new call number is one call, run
  before the reply; its outcome is the reply - normal, or exception 03, 06 or
  04;
- the same number again does not call a second time and gets the first
  answer, so a master can repeat a lost request;
- the status holds the last call number and its code (0 none, 1 done, 2
  accepted, 3 busy, 4 failed, 5 invalid argument); the request reads back as
  last called, a Service's response as last answered.

`mb::only`, `mb::except` and `mb::pin` take a call by its path; `readOnly()`
leaves calls out; a scale on a call does not compile. The lock names each part
(`"control/Scale#request"`, `#call`, `#response`, `#status`).

The formats move on: the run table behind `TMBR` and `modbus.bin` (TMB1) are
version 2. A TMB1 entry is 32 bytes, adding the endpoint's category and the
run's part; `wire/ModbusMapWire.hpp` and `modbus_map.py` still read version 1.
`ConnectionSession` checks each entry against the descriptor's endpoints of
its category. `modbus_map.py verify --write` never writes a call's part.

A map without Commands or Services compiles no call code and keeps no call
state: on Cortex-M7 its server's code grew by 104 bytes (6,200 against 6,096,
the 32-byte entries) and its RAM stayed 48 bytes.

## 2026-12-12: the Modbus lock and modbus_map.py

ROADMAP MB-1, MB-1b. An optional lock freezes the automatic layout of a
Modbus map, so a SCADA project's addresses never move. The lock is
`telemetry_modbus_lock.hpp`, kept beside `telemetry_config.hpp` and picked up by
`__has_include`. Under it:
- a locked Field keeps its address;
- new values go after the last address of their table;
- a removed or resized Field leaves a hole that is never reused;
- pins still win over the lock.

`mb::lock(lines)` gives one map its own lock, and `mb::noLock()` gives it none.
Build errors refuse lock lines that overlap, a locked Field over a pinned one,
and a line of no width or past address 65535.

`modbus::Server` keeps its run table in flash behind a `TMBR` marker (version,
length, hash). [tools/modbus_map/modbus_map.py](../tools/modbus_map/README.md)
is standard-library Python 3.10. It reads that table and the packed descriptor
from an `.elf`, or from any image read whole, and has three commands:
- `record` writes the lock;
- `check` fails when the lock would change;
- `verify` polls a running device by its `modbus.bin` or the client's CSV
  export.

`telemetry_modbus_lock(target [LOCK file] [CHECK])` adds the post-build step
in CMake. The `modbus_server` component installs it, with the tool and the
descriptor parser the tool reads images with. Checked by tests/modbus_layout
(the locked layout and 5 new build refusals) and by tests/modbus_map:
- built images in three variants: a fresh lock, an unchanged rebuild, an
  append, a retirement, a line retired by hand;
- the refusals;
- `verify` against the host server;
- `telemetry_modbus_lock()` from an installed, relocated SDK.

## 2026-12-12: the host reads the Modbus map

ROADMAP MB-1, the SDK part of MB-1c. `wire/ModbusMapWire.hpp` (component
`modbus_wire`) checks the bytes of `/telemetry/modbus.bin` and reads its header
and entries, without Qt or a heap. `ConnectionSession` reads the file once a
connection is ready, after the identity, and offers it as `modbusMap()` only
when its fingerprint is the descriptor's and every entry names one of its
Fields; otherwise `modbusMapState()` is `Unreadable` and `modbusMapProblem()`
says why ([QtConnectionSession.md](client/QtConnectionSession.md#the-devices-modbus-map)).
`modbus.bin` joins the protocol files a host may not write. Checked by
tests/modbus_server (the parser) and over TCP by tests/device_files
(`ModbusMap.cpp`: a served map, none listed, empty, another descriptor's, a
Field the descriptor lacks, a damaged entry, a cut file, a files-only
connection, a reconnect).

## 2026-12-12: the Modbus server holds a written value to its range

ROADMAP MB-1, the last part of MB-1a. A value a Modbus master writes outside
the VL-1 range its Field or member declares is answered with exception 03
before the setter runs. This is the device-side twin of the client's check,
since a SCADA never sees the range. The ranges come at compile time from the
attribute areas the descriptor carries, into a constant table of a few bytes
per range. A scaled value is held to the range after its scale, and nothing
is built when `TELEMETRY_VALUE_LIMITS` is 0
([tests/modbus_server](../tests/modbus_server/README.md)).

## 2026-12-12: the Modbus server, modbus.bin and the switch

ROADMAP MB-1, the rest of MB-1a but the device-side range check
([how to use it](user/ModbusServer.md)). `telemetry::modbus::Server<map>`, the
new component `modbus_server` ([Server.hpp](../lib/integration/modbus/Server.hpp)),
takes one request PDU and writes its reply, and `serveTcp()` does the same for
one Modbus TCP ADU.

- **Function codes:** 01, 02, 03, 04, 05, 06, 15 and 16.
- **Calls:** one getter call per Field per request, and one setter call. A
  write over only some of a struct's or an array's values reads the Field
  first; a whole one does not.
- **Values:** the word order is the map's; a scaled value is rounded and
  saturated, and NaN reads as the signed minimum or the unsigned maximum.
- **Exceptions:** the design's table. A write over part of a value, or to a
  read-only value, gets 02. A value its type or enum cannot hold gets 03, and
  Busy gets 06. A write over several Fields stops at the one that refuses.
- **Run time:** `serve(bool)` and `setUnit(id)`.
- **Cost:** no heap; the only storage is one value buffer and the Model's
  Field scratch. On Cortex-M7 at `-Os` the code is about 5.2 KB.
- **The map as a file:** `file()` is `/telemetry/modbus.bin` (TMB1). It has
  one 24-byte entry per value, expanded from the runs as it is read, and its
  header carries the descriptor's fingerprint and the map's hash.
  `tcp::DeviceServer<model, {.modbus = true}>` takes the server first and
  lists the file after the telemetry's.
- **The switch:** `TELEMETRY_MODBUS` (Config.hpp, default 1, in the
  structured ABI tag). At 0 every map is empty, the Server answers nothing and
  `.modbus` lists nothing.

[tests/modbus_server](../tests/modbus_server/README.md) checks 56 requests and
reads of the file. It reads `modbus.bin` from a `DeviceServer` and parses it on
its own, then drives the server over a real TCP port with a master written on
the Python standard library and with pymodbus 3.16.3. It also builds
everything with the switch off and holds the Cortex-M7 object to no heap.

## 2026-12-12: a Modbus map from the Model, decided at compile time

ROADMAP MB-1, the first part of MB-1a ([the design](ModbusMap.md)).
`telemetry::modbus::map<model>(options...)`
([Map.hpp](../lib/telemetry/modbus/Map.hpp)) lays a Model out in the four
Modbus tables at compile time:
- a writable Field goes to holding registers, a read-only one to input
  registers, and a scalar bool to coils or discrete inputs;
- a struct or an array is one block, with a bool inside it taking one register;
- every other Field follows in the Model's order after the highest pinned
  address of its table.

The options are `only`, `except`, `readOnly`, `readOnlyAsHolding`, `pin`,
`scaled`, `wordOrder` and `unit`. A pin and a scale name a whole Field. The
result is a sorted table of 24-byte runs, one per Field, found by binary
search. Nothing reaches the descriptor, and a Model without a map pays
nothing.

The build refuses a path that names nothing, a member path in a pin or a
scale, overlapping pins, a map past 65535, a scale on a non-number or one that
is not positive, an option written twice, and a pin outside the scope
([tests/modbus_layout](../tests/modbus_layout/README.md)). The server, which
answers function codes 01-06, 15 and 16 over Modbus TCP, and `modbus.bin`
come next.

## 2026-12-12: a step in the value limits

ROADMAP VL-2. The SDK advisory tag `0x04` Step joins Range, Unit and Default
([WireV3](WireV3.md#value-limits-range-unit-default-and-step)): one number in
the value's own type, finite and greater than zero, on the same records as
Range. A struct names it in `memberLimits` with `telemetry::step(member,
value)`, a Field takes `.step(value)`; a step that is not exactly a value of
the type, zero or negative is a build error. It is the increment a client's
editor moves the value by and no grid: a value between steps is still
accepted. The C++ `RuntimeSchema::limits(path).step` (`hasStep()`), the JS
`valueLimits(...).step` and the Python parser's `'step'` read it; a host that
predates it skips the tag like any advisory one. The descriptor suite's
"every tag class" case moved its unassigned advisory tag from `0x04` to
`0x05`.

## 2026-12-12: the device and host component sets; the interrupt contract

API-2, findings (11), (12) and (13)(e).
- Two component sets:
  - `device` (`<telemetry/Device.hpp>`, `Telemetry::device`) and `host`
    (`<telemetry/Host.hpp>`, `Telemetry::host`, no Qt), each bringing what it
    needs.
  - `lib/telemetry/DeviceSources.cpp` compiles a device from one source in a
    project without CMake. Its two clashing private helpers no longer clash
    ([tests/component_sets](../tests/component_sets/README.md)).
- Which calls may run in an interrupt:
  - None that runs getters or encodes a reply. A table in
    ApplicationIntegration says which.
  - `TELEMETRY_ASSERT_OWNER()`, empty by default, runs at the start of
    `receive()`, `receiveFrame()` and `pump()`, so a project can check where
    they run.
- `api::client::Device device{client};` deduces the client's type; the
  documents spell it so.

## 2026-12-11: one verb per kind at the runtime-ID layer

API-2, finding (9), its breaking part, decided by the owner on 11 December
2026. The result family now follows from the name, not from a template
argument:

| Call | Before | Now |
| --- | --- | --- |
| A Command | `commands.call(id[, request])` | the same |
| A Service, owning reply | `services.callAs<Reply>(id[, request])` | `services.call<Reply>(id[, request])` |
| A Service, borrowed reply | `services.callBorrowed<Reply>(...)` | the same |
| The exact native result with its routing | `commands.callAs(...)`, `services.callAs<ServiceResult<Reply>>(...)` | `commands.callRaw(...)`, `services.callRaw<ServiceResult<Reply>>(...)` |

`callAs` is gone; there is no alias. Fields keep `readAs<T>` and `writeAs`.
Nothing changes on the wire or in size
([tests/ergonomics](../tests/core/ergonomics/README.md)).

## 2026-12-11: if (reply) for a Service result

API-2, finding (9), its additive part. `ServiceResult<T>` and
`ServiceResult<void>` gain `explicit operator bool`, the same as `hasValue()`.
Every handle result except the two status enums (`WriteResult`,
`CommandResult`) now reads `if (result)`: a Field read, a borrowed result, a
flat call result, and now a Service. Nothing converts implicitly
([tests/ergonomics](../tests/core/ergonomics/README.md) `ResultAccessors.cpp`).

## 2026-12-11: a misspelt path says so in a chained call

API-2, finding (7). A handle from `DynamicClient::endpoint(path)` keeps why its
path did not resolve. A chained `endpoint("adc/Confg").handle.read(cb)` is now
refused with `InvalidArgument`, and `handle.accepts(operation)` returns
`NoEndpoint`, `NoMember` or `MemberOfCall` for `describePath()`. Before, the
empty handle looked like a lost admission (`NotAdmitted`). With no admission
the status is still `NotAdmitted`
([tests/client_handles](../tests/client_handles/README.md)).

## 2026-12-11: endpoints by path, values as Qt holds them

API-2, finding (6). `qt::ConnectionSession::endpoint(path)` resolves a Field, a
Command or a Service once:
- `read()`, `write(value)` and `call(request)` go through the session's queue,
  so a write no longer waits up to a second for `wake()`.
- A member's path reads the member.
- Refusals come with a status and an optional `QString* problem`.

Values travel as a `QVariant`. `qt::toVariant()` and `qt::encodeValue()`
([qt/Values.hpp](../lib/integration/qt/Values.hpp)) handle a number, a bool, an
enum's name, text for any of them, a `QVariantMap` for a struct and a
`QVariantList` for an array, and say in words why a value does not fit.

Under it, `workbench::submitOperation()`
([Operations.hpp](../lib/integration/workbench/Operations.hpp)) submits one
FieldWrite, Command or Service on the Workbench's FIFO beside its editors, as a
mutation, and `runtime::DynamicValueView::schema()` names the schema a view
reads with. Checks: [tests/device_files](../tests/device_files/README.md)
`Endpoint.cpp`.

## 2026-12-11: watch() by paths, each push decoded

API-2, finding (5). `qt::ConnectionSession::watch(paths, options, callback)`
watches Fields by their paths:
- Each push reaches the callback as `read_many::WatchValues`: per Field, the
  position of its path, the device's status and its value as a
  `DynamicValueView`.
- A misspelt path, a Command, a struct, an array or a part of a Field is
  refused before anything is sent.
- `WatchOptions::every(ms)` and `changed(ms)` name the two modes.
- Both `watch()` overloads take an optional `QString* problem` that says in
  words why a watch cannot start.

The decoding is portable and heap-free: `read_many::BasicWatchPaths<N>`
(`read_many_client`) resolves paths against a `RuntimeSchema` and decodes a
push's items. `dynamic::PathStatus` gains `NotPushable`, `Repeated` and
`TooMany`, with their wording in `describePath()`.

Checks: [tests/push](../tests/push/README.md) `Watch.cpp` and
[tests/device_files](../tests/device_files/README.md) `Watch.cpp`.

## 2026-12-07: watch() on a ConnectionSession

ROADMAP SUB-1, slice 3. `qt::ConnectionSession` reads `subscribe.bin` as the
connection becomes ready (`pushSupported()`, `pushCapability()`) and
`watch(ids, options, callback)` subscribes, renews at half the lease, replaces
(stop first, start once it is answered, so no old push reaches the new
callback) and ends (`stopWatching()`, the connection); `watchState()`,
`watchProblem()` and `watchChanged()` say where it stands. `subscribe.bin` joins
the protocol files a host may not write. Two findings of the API review (API-2)
go with it: `tcp::Server::session()` gives the profile's session as soon as
`session.bin` binds it, so a subscription may be written before the first read,
and `EncodedBackend::onReply` passes a push by instead of ending the request in
flight as malformed ([tests/device_files](../tests/device_files/README.md),
[tests/async_client](../tests/async_client/README.md)).

## 2026-12-07: a subscription of the device's own size

ROADMAP SUB-1. How many Fields one subscription names is now the device's:
`BasicSubscriptionEndpoint<N>` holds N and its capability says so
(`SubscriptionEndpoint` is `<32>`, as before); the push reads them in
ReadMany's batches of 32 and may exceed ReadMany's 514 bytes, up to the
capability's `pushBytes`. The wire's own bounds are 16377 ids and a 65535-byte
push. On the host, `BasicSubscriber<N>` (`Subscriber` is `<32>`) and
`start(settings, ids, session, file)`; `sw::Subscription` is the settings
alone (mode, period, heartbeat, lease) and the ids travel beside it;
`ItemsResult` is read with a range-for instead of an array of 32.
`sw::maxItems`, `sw::maxSubscriptionBytes` and `sw::maxPushBytes` are gone:
`defaultMaxItems`, `subscriptionBytes(count)`, `defaultPushBytes` and the
`wire*` bounds replace them. `web/push.js` takes the same bounds. TSB1 stays
version 1: only its bounds widened, before any release.

## 2026-12-07: device-pushed values through the Qt TCP transport

ROADMAP SUB-1, slice 3. The push headers are installed: `SubscribeWire.hpp`
with `encoded_wire`, the device's `SubscriptionEndpoint` with
`resource_adapter` and the host's `Subscriber` with `files_client`
([Modules.md](Modules.md)). The TCP `FrameReader` of a host frames a push
under either reply (a Resource reply never starts with the TEQ1 magic), and
`expect()` in the middle of a TEQ1 frame now applies from its end instead of
refusing; a Resource frame in progress and a request reader still refuse.
`LinkTransport` emits a push as `DeviceTransport::pushReceived(bytes,
arrivalNs)`, never as `packetReceived`, and no longer fails on bytes after a
Resource reply: they are framed as Encoded, so a push passes and anything else
fails there ([tests/link_transport](../tests/link_transport/README.md)).
`ConnectionSession` choosing push over polling follows.

## 2026-12-06: device-pushed values through a client's queue

ROADMAP SUB-1, slice 2. `submitDue(subscriber, client, now)` hands the
subscription's writes - the first, the renewals, the stop - to the async
`DeviceClient`'s or the `DynamicClient`'s own queue through
`submitResource`, so they go out in order with the requests; a reply that is
not an Ok WRITE ends the subscription on the host
([tests/push](../tests/push/README.md)). The emulated device and the clients
follow in their repositories, the web runtime and `ConnectionSession` in slice 3.

## 2026-12-06: device-pushed values beside replies, the host's Subscriber

ROADMAP SUB-1, slice 2 begun. `Subscriber` (lib/integration/encoded) is the
host's half of a subscription, independent of transport and client: `due(now)`
gives the subscribe.bin WRITE to send (the first, a renewal at half the
lease, the stop), `onPush(frame)` checks a push against the session, the
subscription and the last sequence and gives its Fields, the pushes missed
and whether it was a heartbeat; `isPush()` routes a frame away from the
request client. [tests/push](../tests/push/README.md) now runs the TCP Server
with the push pump between replies and a host on one connection. The C++
clients' `subscribe` and the emulated device follow.

## 2026-12-06: device-pushed values, the design and the device core

ROADMAP SUB-1, its first part, slice 1. [Device-pushed values](DevicePushedValues.md)
fixes the contract: `/telemetry/subscribe.bin` gives the capability on read
and takes the host's subscription on write (`TSB1`); the device then sends TEQ1
frames with flags 2 and operation 8 carrying a ReadMany reply body - every
subscribed Field each period (Every), or only the changed ones with a
heartbeat (Changed) - under a lease the host renews. `SubscribeWire.hpp` holds
the bytes both ways; `SubscriptionEndpoint` serves the file and makes pushes
when the application calls `pump()`, skipping (never queueing) a push the
transmitter cannot take ([tests/push](../tests/push/README.md)). The TCP server,
the clients and the web runtime follow in the next slices; requests and
replies are unchanged.
## 2026-12-06: device-pushed values in the web runtime

ROADMAP SUB-1, slice 3 begun. `web/push.js` (and `push.d.ts`, exported from
`web/index.js`) holds the subscribe.bin capability and subscription, the push
frame and its items, and a `PushSubscriber` with the C++ Subscriber's calls;
[tests/push_web](../tests/push_web/README.md) holds it to a real device's
capability, writes and pushes. The WebSocket connection's routing and the Qt
`ConnectionSession` follow.

## 2026-12-06: using only what you need

ROADMAP SUB-1, its second part. [Using only what you need](user/UsingOnlyWhatYouNeed.md)
and [YourOwnParts.cpp](../examples/user_guide/YourOwnParts.cpp), built and run
by the documentation checks: the codec alone in a frame of the application's
own, a Service as a hand-made endpoint that assembles what it likes, settings
through telemetry beside a fast stream written by hand, and the application's
own transport calling the encoded dispatch. Nothing in the SDK changes.
## 2026-12-06: value limits - ranges, units and defaults

ROADMAP VL-1, the SDK part. The descriptor's SDK advisory tags `0x01` Range,
`0x02` Unit and `0x03` Default have a contract ([WireV3](WireV3.md#value-limits-range-unit-default-and-step)):
on a Field record one item for the Field's value, on a Struct Type record one
item per member in the member shape. A struct writes its members' limits in
`TypeReflection<T>::limits = telemetry::memberLimits(range(...), unit(...),
defaults())` - the initialisers are the defaults, or only the members named -
and a Field takes `.range()`, `.unit()` and `.defaultValue()` after any binding
form. Member names, number types, exact bounds, units and defaults inside
their range are checked at build time. `TELEMETRY_VALUE_LIMITS` (Config.hpp,
default 1, in the structured ABI tag) at 0 compiles none into the image. The
C++ `RuntimeSchema::limits(path)`, the JS `valueLimits(model, path)` and the
Python parser's `limits` read them and refuse the same malformed items
([Value limits](user/ValueLimits.md), [tests/value_limits](../tests/core/value_limits/README.md)).
Descriptors without limits keep their bytes. Not yet: the editor's refusal of
an out-of-range value before sending, the clients' display (after a design
pass), and the C++ native bindings of `telemetry-codegen`, which still refuse
a descriptor that carries attributes.

## 2026-12-06: Fields bound to variables

ROADMAP FR-1. `ts::field(name, variable)` binds a Field straight to a variable
or a struct member, with no getter and no setter: read through a const
reference, written by assignment. Constness decides - a `const` variable or
`std::cref(variable)` gives a read-only Field. `field(name, variable, check)`
runs `WriteResult(const T&) noexcept` before the assignment (anything but
`Applied` leaves the variable as it was); `field(name, variable, check,
applied)` and `field(name, variable, nullptr, applied)` also call
`void(const T&) noexcept` after it. `ts::guarded(variable, guard)` takes every
read as a copy under the application's guard (`lock()`/`unlock()`, noexcept)
and every write as an assignment under it; a plain variable Field stays live,
read in place. A temporary, a `volatile` variable and a hook on a read-only
variable are build errors with their own messages. Nothing changes on the
wire: a Model of variable Fields writes the same descriptor bytes as the same
Model of getters and setters. A member read by path compiles on a Cortex-M7 to
the member's own load ([Fields bound to variables](user/FieldsBoundToVariables.md),
[tests/field_variables](../tests/core/field_variables/README.md)).

## 2026-12-06: the identity file in the web client

ROADMAP I-1, its follow-up. `decodeIdentity(bytes)` in `web/telemetry.js` (and
`telemetry.d.ts`) reads `/telemetry/identity.bin` as the C++ reader does and
returns `{id, name, model, firmware}`; bytes that are not an identity throw a
`TelemetryFormatError` with the C++ reader's words and the refusal's name as
`problem`. `tests/device_files/IdentityGolden.hpp` holds one identity's bytes:
the C++ test checks that `identity::write` makes exactly them, and
[tests/identity_web](../tests/identity_web/README.md) that the web reader decodes
them to the same texts and refuses every changed byte as the C++ reader does.

## 2026-12-06: telemetry-cli

ROADMAP S7-A. [telemetry-cli](../tools/telemetry_cli/README.md) lists, reads,
writes, calls and watches a device over the TCP reference profile from a shell
or a script, through an installed `qt_connection` component and the session's
own Workbench.

- **Commands.** `list`; `read PATH...` (a member or an element by its path);
  `write PATH=VALUE...` with each value read back; `call PATH [NAME=VALUE...]`
  for a Command or a Service; `watch PATH...` every `--interval`, `--count`
  times. Writes and calls need `--allow-changes`.
- **Output.** JSON on stdout, CSV for `read` and `watch` with `--csv`; a 64-bit
  integer past 2^53 is its digits as a string, an enum its name. A failure is
  one line on stderr and an exit code: 1 refused, 2 the command line, 3 no
  connection.
- **Checks.** [tests/telemetry_cli](../tests/telemetry_cli/README.md) builds the
  tool against a relocated installation and runs every command, its refusals
  and its exit codes against a real Model served over TCP, sanitized in CI.
- **Later.** A Python package.

## 2026-11-29: descriptor v3.1 only

ROADMAP API-1, step R6. The owner, 26 November 2026: "All the old descriptors
too - we migrate nothing, there is not one project on this library yet."
Descriptor v3.1 is the only descriptor version; v3.0 descriptors are refused.

- **Decoders.** The C++ `RuntimeSchema`, JS `web/telemetry.js` and Python
  `tools/telemetry_codegen/parser.py` accept header minor 1 only and refuse
  minor 0 with one error worded alike: "Descriptor v3.0 is not supported: this
  SDK reads descriptor v3.1 only" (C++ `ParseError::Version` with
  `telemetry::runtime::versionRefusal`, JS `versionRefusal`, Python
  `VERSION_REFUSAL`). Minor 1 no longer has to carry a type name, an attribute
  area or the tree.
- **Producer.** Every descriptor is minor 1. `TELEMETRY_TYPE_NAMES 0` and
  `withoutTypeNames(model)` still strip every type name; the descriptor stays
  v3.1, without names.
- **Removed.** The testing-only `telemetry/testing/V30Model.hpp` (checks of the
  catalog engine name `telemetry::detail::CatalogModel`); the generator's v3.0
  input path and its pinned outputs `tests/codegen/v30_output_hashes.json`; the
  checks that existed only for v3.0. The goldens `mixed.hex`, `edge.hex`,
  `empty.hex` and `values.hex` are v3.1 now; historical hardware receipts stay
  as archived evidence.
- **Docs.** [WireV3](WireV3.md) describes v3.1 only;
  [migration guide](StructuredTelemetryV3MigrationGuide.md#v31-only-v30-descriptors-are-refused).

## 2026-11-25: one way - the group tree, paths and handles

ROADMAP API-1, step R3. The SDK has one way to describe and address a device:
the group tree (`Model{branches...}` with `ts::group(name, items...)`), paths
and handles, on the device, the generated Static clients and the Dynamic
clients. The flat Model, the public `makeId` and the per-family generated
symbols are removed.

- **Removed from the public C++ API.** The flat `Model{fields, commands,
  services}`; `FieldCatalogTable`, `CommandCatalogTable`, `ServiceCatalogTable`,
  the catalog form of `group(name, table)`, `emptyFields`, `emptyCommands` and
  `TableGroup`; `makeId` and `tryMakeId`; typed access by a compile-time ID
  (`fields().read<id>()`, `write<id>()`, `get<id>()`, `readAs<T, id>()`,
  `commands().call<id>()`, `services().call<id>()`); `model.flat()`. The
  catalog engine stays under the tree as `telemetry::detail::CatalogModel`.
- **Kept.** `idOf<model, "path">()`, `model.idOf<"path">()` and `handle.id`
  (store an ID with the descriptor's fingerprint); `groupOf`/`indexOf`;
  runtime-ID access through `model.fields()`, `commands()` and `services()`;
  `model.view()` and the runtime indexes; local tables without a Model.
- **Generator.** One form for v3.0 and v3.1 input: group namespaces and objects
  hold the endpoint constants (`api::adc::Config`, TS `adc.Config`) beside their
  subgroups; there are no `fields::`, `commands::` or `services::` namespaces
  or family objects, and an endpoint's manifest `symbol` is its symbol in its
  group. The extension hook (`emitter_api`) stays generic; its IR version is
  2, so an extension built for the per-family symbols is refused by version.
- **v3.0.** Hosts read v3.0 descriptors as before. Frozen v3.0 goldens stay as
  bytes, produced by the testing-only `telemetry/testing/V30Model.hpp`, which
  is not installed and not included by `Telemetry.hpp`.
- **Checks.** `tests/structured/group_tree/Removed.cpp` proves each removed form
  fails to compile from `Telemetry.hpp` alone and that the testing producer is
  unreachable from it. SDK CI no longer builds the pinned UX generator (its QML
  consumer and the UX extension suite) or the UX Inspector serial suite, whose
  demonstration peer still uses flat catalogs; the serial suite returns pinned
  to the UX commit that moves that peer to the tree.

Before and after for existing code:
[migration guide](StructuredTelemetryV3MigrationGuide.md#one-way-the-group-tree-paths-and-handles).

<a id="2026-11-20-descriptor-v31---імена-типів-дерево-груп-шляхи-й-handles"></a>

## 2026-11-20: descriptor v3.1 - type names, the group tree, paths and handles

[PR #65](https://github.com/shpegun60/telemetry-sdk/pull/65) adds descriptor
v3.1 as an additive contract on top of the frozen v3.0.

- **Type names, on by default.** Every enum and struct in the
  descriptor gets a name from the code: the nearest scope and the type name (`adc::Config`).
  `TypeReflection<T>` with `typeName("...")` replaces the name, with `noTypeName()`
  removes it. The `TELEMETRY_TYPE_NAMES` switch (1 by default) lives in
  [Config.hpp](../lib/telemetry/Config.hpp) together with the other SDK switches;
  a project sets it in its own `telemetry_config.hpp` or through `-D`.
  [Fields: type names](user/Fields.md#8-type-names-in-the-descriptor).
- **The group tree.** `ts::group(name, items...)` mixes subgroups, Fields,
  Commands and Services; `Model{adc::tlm::branch, metrology::tlm::branch}`
  mounts the branch files. Dispatch stays O(1), structured ABI revision 6.
- **Paths and named handles.** One path notation `group/.../endpoint.member[i]`
  for the device, the hosts and the generator. On the device
  `inline constexpr auto gain1 = telemetry::endpoint<model, "adc/channel1/Gain">;`
  resolves the path at compile time; then `gain1.read()`, `gain1.write(2.5f)`,
  `reset.call()`. A handle compiles to the same code as `makeId`; the free
  `telemetry::read/write/call/idOf<model, "path">()` remain.
  [Model: group tree](user/Model.md#group-tree-a-model-from-branch-files),
  [example](../examples/group_tree/README.md).
- **Hosts and the generator.** `RuntimeSchema`, `web/telemetry.js` and the Python parser
  read the names, the attribute area and the tree; the generator gives named types,
  group namespaces and handles in the generated and Dynamic clients
  ([GeneratedNamesAndHandles](codegen/GeneratedNamesAndHandles.md)).

<a id="сумісність-старі-hosts-і-новий-пристрій"></a>

### Compatibility: old hosts and a new device

A device rebuilt with this SDK sends descriptor v3.1 as soon as it has an
enum or a struct (the group tree always). **Hosts older than this SDK refuse such a device**
(descriptor minor 1). Choose one:

1. rebuild the host with this SDK;
2. regenerate the static SDK from the new descriptor: user code
   compiles unchanged, because every existing generated symbol keeps its name and
   signature;
3. put `#define TELEMETRY_TYPE_NAMES 0` in the device's `telemetry_config.hpp`:
   the descriptor of a flat model is then byte for byte equal to v3.0,
   and the fingerprint does not change.

Unchanged are `Model{fields, commands, services}`, tables,
`ts::group(name, table)`, `makeId`, the typed `fields.read<id>()` and the generated
symbols (`detail::Type_N` included). A flat model without enums and structs still
sends v3.0. Values stays 3.0. The fingerprint of a device with an enum or a struct
changes once, so recorded sessions bound to the fingerprint
start again. The value of `TELEMETRY_TYPE_NAMES` is part of the structured ABI
tag: rebuild all SDK object files with the same switches.
The [migration guide](StructuredTelemetryV3MigrationGuide.md#descriptor-v31-type-names-and-the-group-tree)
describes the steps.

## 2026-10-11: owning result pointer lifetime

[`5d2bb93`](https://github.com/shpegun60/telemetry/commit/5d2bb937880cb5c47da5399420469803d5ecf8ac)
tightens the compile-time contract of the three owning wrappers:
`ServiceResult<T>`, `NativeCallResult<T>` and `FieldReadResult<T>`.
`valueOrNull()` is now available only for `&` and `const&`; the `&&` and `const&&`
forms are deleted. The same applies to `FieldReadResult::operator->()`.
Store the result in a variable before taking the pointer. Even the short
`makeFieldResult()->member` is now rejected: it uses the same
accessor as the unsafe storing of a pointer from a temporary.

`value() &&` remains for moving out. A reference obtained from a temporary
through `value()` or `operator*()` does not extend the wrapper's lifetime; carry
the value itself or keep the owning result alive. The borrowed wrappers refer
to an external object and are not changed in this commit.
The full [result contract](user/NativeApi.md#16-borrowed-lifetime-and-consistent-data)
and the [tests](../tests/core/ergonomics/README.md#owning-result-pointer-lifetime)
describe these differences.

<a id="повна-чиста-перебудова-consumer"></a>

### A full clean rebuild of the consumer

After updating, **fully rebuild all translation units and static/shared
libraries of the consumer with the current headers and the same configuration macros**.
Include the dependent projects, precompiled headers and C++ plugins if they
use these templates. Old object files must not be mixed with new ones.
The standard clean/rebuild action of your build system should remove the earlier objects;
a manual incremental link is not a compatibility check.

A ref-qualifier is part of the type of a pointer-to-member-function. For code that explicitly
names this type, add `&` or `const&`, for example:

```cpp
using Result = telemetry::FieldReadResult<Config>;
using MutableAccessor = Config* (Result::*)() & noexcept;
using ConstAccessor = const Config* (Result::*)() const& noexcept;

const auto mutableAccessor = static_cast<MutableAccessor>(&Result::valueOrNull);
const auto constAccessor = static_cast<ConstAccessor>(&Result::valueOrNull);
```

A ref-qualifier also changes the C++ mangled symbol when the compiler emits an
out-of-line method. The change does not give universal binary ABI compatibility with
old precompiled C++ objects, even if the wrapper's layout did not change.
The unchanged verified ARM instruction/stack probes and twelve firmware
`.bin` files mean that exactly those [verified images](../tests/resources/evidence/README.md)
are unchanged, not all possible consumer builds.

The accessor bodies, the member layout, the canonical payload bytes and wire v3.0 were not
changed by this commit; no new runtime checks were added. A clean rebuild is needed
because of the C++ source/type/symbol contract. After it, run your own application
tests; the library's qualification does not replace the check of your firmware.

<a id="2026-10-11-навігація-публічним-api"></a>

## 2026-10-11: navigating the public API

[`535e550`](https://github.com/shpegun60/telemetry/commit/535e550a5675b5dd4a995b2a933075dae056f653)
adds the [API Map](user/APIOverview.md) and
[NativeOnly](../examples/user_guide/NativeOnly.cpp), and the references separate the
Native / Encoded / Codec / Resource scenarios without a new runtime API.
The documentation-only part of this slice does not change the library headers.

## 2026-10-11: audit follow-up

The disjoint-output contract of DescriptorFile and the numeric/raw-bit contract of
JS for NaN were made precise. The Markdown file/heading link check now runs in CI;
bounded input corpora were added for resource, encoded payload and JS boundaries.
Production dispatch/codec were not changed. The full
[results and the new H7S receipts](https://github.com/shpegun60/telemetry-sdk/blob/v1.0.0/doc/evidence/audit-2026-10-11/README.md)
separate the host checks, the offline compiler gates and the six images actually executed.

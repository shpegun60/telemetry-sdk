# A Qt program with the types of its device

[Guide](README.md) · [Values by name](QtByName.md) · [Example](../../examples/device_types/README.md) ·
[The session](../client/QtConnectionSession.md)

A program that works [by name](QtByName.md) finds out while it runs whether the device has `room/Limit`. A program with
types knows it when it is built: a misspelt name does not compile, and `device.room.Limit` is a `float` because the device
says so. For that it is made for one description of the device, and it uses no device with another.

These names are new in 1.4.0. They [may still change](../ReleaseNotes.md#what-may-still-change).

- [By name or with types](#by-name-or-with-types)
- [Add the types](#add-the-types)
- [Use them](#use-them)
- [What does not compile](#what-does-not-compile)
- [Another firmware is refused](#another-firmware-is-refused)
- [What makes a description another one](#what-makes-a-description-another-one)
- [Take the new description](#take-the-new-description)
- [Several devices](#several-devices)
- [When something is missing](#when-something-is-missing)

## By name or with types

| | By name | With types |
| --- | --- | --- |
| Good for | a program for other people, for devices with different firmware | your own bench, or a program that travels together with one firmware |
| Another firmware | works, but for the values it does not have | is refused as a whole, before anything is read or written |
| A misspelt name | said in the log when it is used | does not compile |
| A limit that is in kelvin now | nobody notices: 25 is 25 K | the device is refused, and the program says what changed |

One changed range is enough to refuse a device. If you give such a program to somebody and then change the firmware, the
program has to be built and given again. When in doubt begin by name; types can be added later, and nothing you wrote has
to change.

## Add the types

1. Get the description of the device. It is one file, read from the device:

   ```sh
   python <sdk>/tools/telemetry_codegen fetch --link tcp --host 192.168.1.10 --port 5577 --output device/descriptor.bin
   python <sdk>/tools/telemetry_codegen fetch --link serial --device COM3 --output device/descriptor.bin
   ```

   With an installed SDK the tool is `share/telemetry/tools/telemetry_codegen` in it.
2. Put it into your project as `device/descriptor.bin`, and keep it in version control.
3. Add one line to `CMakeLists.txt`, below the one that makes the program:

   ```cmake
   find_package(Telemetry REQUIRED COMPONENTS qt_connection)
   qt_add_executable(thermostat main.cpp Heating.hpp)
   target_link_libraries(thermostat PRIVATE Telemetry::qt_connection)
   telemetry_device_types(thermostat)
   ```

4. Build. The types are made in the build folder; there is nothing to edit there and nothing to keep. It takes Python 3.10
   or newer, and neither the device nor a network.

The line may stand there before the file does. Without `device/descriptor.bin` CMake says that values are used by name, and
goes on. It may also stand there twice, for example beside a command that has it in it already: the same description under
the same name is taken once.

## Use them

The program has the class `thermostat::Device` in `<thermostat/Device.hpp>`, called after the CMake target. It is made from
the connection the program has:

<!-- heating:begin -->
```cpp
class Heating : public QObject {
public:
	Heating(ConnectionSession& session, std::function<void(QString)> say)
	    : device_(session), say_(std::move(say))
	{}

	// Says how warm it is.
	void look()
	{
		device_.room.Temperature.read(this, [this](const auto& now) {
			say_(now ? QString::number(now.value()) + " degC" : now.problem());
		});
	}

	// Reads the limit, adds half a degree and writes it back.
	void warmer()
	{
		device_.room.Limit.read(this, [this](const auto& now) {
			if (!now)
				return say_(now.problem());
			device_.room.Limit.write(this, now.value() + 0.5F, [this](const auto& answer) {
				say_(answer ? "done" : answer.problem());
			});
		});
	}

	// Asks the device to add two numbers: a Service, called with its struct.
	void add(int a, int b)
	{
		device_.system.Add.call(this, {a, b}, [this](const auto& sum) {
			say_(sum ? QString::number(sum.value().value) : sum.problem());
		});
	}

private:
	thermostat::Device device_;
	std::function<void(QString)> say_;
};

```
<!-- heating:end -->

The whole program is [examples/device_types](../../examples/device_types/README.md).

- The three calls, the answer and everything you can rely on are those of a program [by name](QtByName.md#what-an-answer-says):
  the answer comes once, on a turn of its own, not at all once `this` is gone, and nothing is sent twice.
- Make the object once, as a member of your class. It works whenever the session is connected, also after the next connection.
- `now.value()` has the type the device gives: a number, a `bool`, an `enum class`, a struct, a `std::array`. They are in
  `thermostat::types`, and a struct's or an array's value can be written in braces: `write(this, {21.5F, Mode::Heating})`.
- A path copied from a panel works too, looked up by the compiler: `device.read<"room/Limit">(this, done)`.
- Both ways live side by side. `session.endpoint("room/Limit")` in the same program is what it was, and one change at a time
  is one for both.
- Qt gives `signals`, `slots` and `emit` a meaning of its own. A group or a value of that name has an underscore after it:
  `device.signals_.Wave`. Its path stays: `device.read<"signals/Wave">`. For a member of a struct with such a name, build
  your program with `QT_NO_KEYWORDS`.

## What does not compile

| You write | The compiler says |
| --- | --- |
| `device.room.Temprature` | no member named `Temprature`; did you mean `Temperature`? |
| `device.read<"room/Temprature">(...)` | no matching function, with the path |
| `write` to a value the device only lets be read | no member named `write` |
| `21.5` into a whole number | "This Field holds whole numbers, and the value given may have a fraction. Round it first" |
| a `double` into a `float`, an `int` into an `i16` | the value is not usable in a constant expression |
| `300` into a `u8` | `thisFieldCannotHoldThatNumber` |

A number that stands in the program is looked at itself: `25.0` goes into a `float` and `5` into a `u8`. A value that is
known only when the program runs needs a type the Field holds; say that you mean it, `float(box->value())`. An `int` goes into
a `u32` and into a `float`, and is looked at before it is sent: "-5 does not fit this Field". So is a whole number that the `float`
would round.

**What no compiler sees:** that a limit is in kelvin now, or takes another range. The build [names these places](#take-the-new-description)
instead.

## Another firmware is refused

Every connection of the program, the first and each one after it, begins with the device's description held against the one in
the program. When they are not the same, the device is refused as a whole:

- Nothing of its values was read or written, no Command or Service called, nothing subscribed to. The device was asked for its
  list of files, its description, its capability files and its identity, and was given the session's number.
- `ready()` stays false. The session does not try again by itself, and there is no switch to go on all the same.
- `lastError()` says it: "This program was built for another firmware. Connected: Thermostat, kitchen, firmware 1.2". When
  fewer than half of the names are there it is another product: "This is another device: Pump 3, firmware 1.5".
- `refusedDevice()` has the device's name, model and firmware, and its description.
- [`descriptionChanges()`](../../lib/integration/qt/DescriptionChanges.hpp) says what is otherwise, in rows and as lines:

<!-- refused:begin -->
```cpp
// The device is not the one this program was built for: what is otherwise in it.
void sayWhatChanged(const ConnectionSession& session)
{
	const auto device = session.refusedDevice();
	if (!device || device->otherDevice)
		return;
	for (const auto& types : qt::deviceTypes())
		if (types.name == session.types())
			for (const auto& line :
			     qt::descriptionChanges(types.descriptor, device->descriptor).lines())
				say("  " + line);
}

```
<!-- refused:end -->

```text
This program was built for another firmware. Connected: Thermostat, kitchen, firmware 2.0
  room/Temperature is gone
  room/Limit is in K now, was in degC
  room/Limit has the range 278 to 303 now, was 5 to 30
  room/AirTemperature is new
```

A program that connects again after an error looks at `refusedDevice()` first: while it has a value, the same device would only
be refused again. Once the right firmware is back, press Connect.

This is no protection against anybody. It keeps a program from misunderstanding a device, not a person from doing harm.

## What makes a description another one

| Changes it | Does not |
| --- | --- |
| a value, a Command, a Service or a group added, taken away, renamed or moved | the values themselves |
| a type, a list of names, a member of a struct, the order of its members | the device's name, its id and its firmware version |
| whether a value can be written | code that leaves the description as it was |
| a unit, a range, a step, a default | the address, the port, how it is connected |

## Take the new description

Read the description from the device again ([above](#add-the-types)), over the old `device/descriptor.bin`, and build. The build makes
the types anew, and then tells you what to look at:

- **C++ with types** does not compile where a value is gone or has another type.
- **A name in QML, or by name in C++,** that the new description lacks is a warning with its file and line:

  ```
  Main.qml:12: warning: the device has nothing at "room/Temperature"
  ```

- **A place that uses a value whose unit, range, type or access is another now** is a warning too, in QML and in C++, by name and
  with types; also where a whole struct is used and one member of it changed, or its members stand in another order:

  ```
  Heating.cpp:20: warning: room/Limit is in K now, was in °C
  Heating.cpp:31: warning: room/Settings has its members in the order Ki, Kp, Kd now, was Kp, Ki, Kd
  ```

  Look at the second kind where you write a struct in braces: `write(this, {2, 0.5F, 0})` still compiles, and gives its numbers to
  other members. So it does when a member of it is gone or new, and typed C++ that has the struct whole is told of that too:
  "room/Settings.Tf is new and stands before Kd". That is its place. One member more or less there moves `Kd` and all after it, and
  one at the end, with which no other is named, moves none. Nor does a member that only has another name now: it is told as one that
  is gone and one that is new, both before `Kd`, and `Kd` is where it was. Of a struct with many members only the place is shown where
  the two orders differ: "..., Ki, Kp, ... (12 members)".

  These are repeated at every build until one succeeds. After that the new description is the one the next is compared with.
  What is compared is the last program built in the same build folder: in a new one, after `git clone` for example, only the names the
  description lacks are told. So take a new description, build where you built before, and look at the places, before you commit it.

They are warnings, and the build goes on. The build does not find a name that is put together while the program runs
(`"room/" + name`), nor what your code does with a value it has read.

## Several devices

A folder for each, and the types are called after the folder:

```
device/kitchen/descriptor.bin     kitchen::Device  in <kitchen/Device.hpp>
device/hall/descriptor.bin        hall::Device     in <hall/Device.hpp>
```

One line of CMake finds both; a line for each, `telemetry_device_types(house FOLDER device/hall)`, does the same. Now, and only now,
each connection has to say whose it is, before it connects:

```cpp
kitchen.setTypes("kitchen");
hall.setTypes("hall");
pump.setTypes("");          // a device without types beside them, used by name
```

Forget it, and connecting is refused with both names. `NAME` calls one set otherwise:
`telemetry_device_types(app FOLDER device NAME thermostat)`.

## When something is missing

| | What happens |
| --- | --- |
| `device/descriptor.bin` | values are used by name; only C++ that includes a `Device.hpp` does not build |
| Python 3.10 | CMake stops, names the file that needs it, and says where to get it or how to go on by name |
| the project's folder on another computer | nothing: the types are in the program |
| the types in the program: they are in a library, and it was linked by its file, or is a shared one | typed C++ does not link, or every connection is refused and says why. Link the library by its CMake target, or write the line for the program too |
| a description in the device | it is refused too: there is nothing to compare |

The path of the project's `descriptor.bin` is in a Debug build of the program, as `DeviceTypes::source`, so that the program can put a
refused device's description there itself. It is in no other build.

Without CMake: `generate device/descriptor.bin --targets cpp --qt-session --namespace thermostat --output <folder>` makes the same files.
Compile its `Description.cpp` into the program. Do not leave it out: it is what every connection is compared with.

# Your own values on a NUCLEO-H7S3L8

You write a line, the board serves it, the client shows it. Everything you add goes into one
file, [MyDevice.hpp](MyDevice.hpp). It already holds one of each kind:

| In the client | What it is |
| --- | --- |
| `board/ChipTemperature` | a value to read: the chip's own thermometer, through the ADC |
| `board/BlinkPeriod` | a setting, 100 to 5000 ms: how fast the green lamp (LD1) blinks |
| `board/ToggleLamp` | a Command: the yellow lamp (LD2) on, and off the next time |
| `board/BlinkPeriodWrites`, `board/ToggleLampRuns` | how many times the setting and the Command really ran |

## Once: what to install

- **STM32CubeIDE** in its usual place, `C:\ST`. The compiler, CMake, Ninja and the programmer
  come with it.
- **The STM32CubeH7RS package**, version 1.3.0: in STM32CubeMX, *Help*, *Manage embedded
  software packages*, *STM32H7RS*.
- **Git for Windows**. The first build uses it to get the
  [serial-frame library](https://github.com/shpegun60/cobs), once.

## Build, flash, look

1. Plug the board in by its ST-LINK connector.
2. Double-click `FlashMyDevice.bat`. It builds, says how much flash and RAM are left, finds the
   board and asks once. Press **S** and Enter the first time: it saves what is in the flash now,
   then writes. It writes to no other kind of board.
3. The green lamp blinks once every half second.
4. In the client choose **Serial**, the port it named, baud rate **115200**, and connect.
   Read `ChipTemperature`; put a finger on the chip and read again. Write 100 to `BlinkPeriod`.
   Write 50: the device refuses it and keeps 100.

To put the old flash back, drop the saved file on `FlashMyDevice.bat`.

## Add a line

Every kind is two lines: one with your values, one in the list at the end of the file. The places
are marked `// >>>`. The checks put the lines below into `MyDevice.hpp` as they stand here, build
it and read them over the link.

### A value to read

<!-- lines: values -->
```cpp
inline std::uint32_t uptimeSeconds() { return HAL_GetTick() / 1000; }
```
<!-- lines: list -->
```cpp
	ts::field<&uptimeSeconds>("Uptime").unit("s"),
```

A plain variable needs no function: `ts::field("Speed", std::cref(speed))`. With `std::cref` the
client only reads it. A variable that an interrupt writes needs a guard, see
[Fields bound to variables](../../../doc/user/FieldsBoundToVariables.md#live-or-a-snapshot).

### An ADC pin

Pin A1 of the Arduino connector is PC0, channel 10 of ADC1. That is ST's own ADC example for this
board, `Projects/NUCLEO-H7S3L8/Examples/ADC/ADC_SingleConversion_TriggerSW` in the package.

<!-- lines: values -->
```cpp
inline AdcInput light{GPIOC, GPIO_PIN_0, ADC_CHANNEL_10}; // A1
```
<!-- lines: list -->
```cpp
	ts::field<&AdcInput::volts>("Light", light).unit("V"),
```

There is nothing to start and nothing to wait for: `AdcInput` sets the pin up and converts in the
background. Until the first conversion the value is *nan*. For another pin take the port, the pin
and the channel from CubeMX: it must say **ADC1**. Keep the pin between 0 and 3.3 V.

### A setting

Here with what it does: the red lamp (LD3) lights while the chip is warmer than `WarnAbove`.

<!-- lines: values -->
```cpp
inline float warnAbove = 40;
```
<!-- lines: list -->
```cpp
	setting<0, 100>("WarnAbove", warnAbove).unit("°C").defaultValue(40),
```
<!-- lines: begin -->
```cpp
	__HAL_RCC_GPIOB_CLK_ENABLE();
	lamps.Pin = GPIO_PIN_7; // LD3 red
	HAL_GPIO_Init(GPIOB, &lamps);
```
<!-- lines: poll -->
```cpp
	const bool warm = chip.celsius() > warnAbove;
	HAL_GPIO_WritePin(GPIOB, GPIO_PIN_7, warm ? GPIO_PIN_SET : GPIO_PIN_RESET);
```

The two numbers after `setting` are the range. The client shows it, and the device itself refuses
what is outside.

### A Command

<!-- lines: values -->
```cpp
inline void clearCounts() { blinkPeriodWrites = toggleLampRuns = 0; }
```
<!-- lines: list -->
```cpp
	ts::command<&clearCounts>("ClearCounts"),
```

A Command may take values and may refuse: [Commands](../../../doc/user/Commands.md).

### More than these

Numbers that belong together, groups, a Service, a file that may be written, and values that the board sends by itself instead
of being asked for each: the second example, [showcase](../showcase/README.md), has them, and its page says what each takes.

## When it does not compile

`FlashMyDevice.bat` shows the first errors and writes nothing. Look for these words in them:

| The compiler says | What it means |
| --- | --- |
| `expected ')' before 'ts'` or `before 'setting'` | the line above has no comma at its end |
| `was not declared in this scope` | a misspelt name, or the line in the list stands but the one with the values does not |
| `boundDoesNotFitType` | the range does not fit the variable: `setting<-10, 10>` needs a signed one |
| `defaultOutsideRange` | the default value lies outside the range |
| `duplicateGroupTreeName` | two lines in the list have the same name in quotes |
| `requires an unambiguous function signature` | the variable is `volatile`; copy it in a function and give that |
| `overflowed by` | it no longer fits in 64 KiB of flash |

## Pulling the cable during a write

A build for that has a setter that waits. Open a terminal in this folder:

```bat
.\FlashMyDevice.bat -SlowSetterMs 1000
```

Now a write to `BlinkPeriod` is answered a second later. Break the link in that second, connect
again and read `BlinkPeriodWrites`: one more means that the write was carried out, once, although
nobody got the answer.

The ST-LINK cable also feeds the board. Without it the board stops, and after that it starts with
the counters at 0 and 500 ms. To break only the link, disable the port in Windows' Device Manager
(*Ports*, *STLink Virtual COM Port*, *Disable device*) and enable it again; or feed the board
another way (jumper for the 5 V source, ST's manual UM3276) and pull the cable.

## Good to know

- **Which board it is.** The board says its chip's own number as its ID, so what you typed for one
  board never stands in another. Keep it so in a device of your own:
  [which device it is](../../../doc/user/GettingStarted.md#step-11-say-which-device-it-is). Its name in
  the client, `NUCLEO-H7S3L8`, stands in [Protocol.hpp](../Protocol.hpp).
- **Room.** Of 65,536 bytes of flash the build takes 39,168 and leaves 26,368; of
  466,944 bytes of RAM it takes 29,524. The
  four lines of this page cost 952 bytes of flash together.
- **Taken pins.** PD8 and PD9 are the serial port, PD10 and PD13 the two lamps, PB7 the red one.
  Lamps and the button (PC13, low while pressed) are named in ST's `Drivers/BSP/STM32H7RSxx_Nucleo`.
- **Nothing is kept.** A setting is back at its first value after a reset.
- **The rest** - the serial link, its buffers, the main loop - is the [example](../README.md) this
  folder belongs to. `Build.ps1 -MyDevice` builds without a board.
- `FlashMyDevice.bat` works in `%LOCALAPPDATA%\telemetry-nucleo`: the last build, the programmer's
  words and every saved flash are there.

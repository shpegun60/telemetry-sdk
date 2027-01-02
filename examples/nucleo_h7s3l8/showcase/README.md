# A device with something to show

The second example for a NUCLEO-H7S3L8. In the first five minutes you see a sine run over the Plot, a signal and its
spectrum side by side, and a motor that speeds up when you tell it to. Nothing has to be connected to the board.

To put values of your own on the board, begin with the first example, [my_device](../my_device/README.md): one file, a few
lines. Come here to see what a device can have beside that, and take from it what you need:
[below](#into-a-device-of-your-own) is what each thing takes.

## The first five minutes

What to install and what the script asks is on [the page of the first example](../my_device/README.md#once-what-to-install).

1. Plug the board in by its ST-LINK connector and close whatever has its port open. Double-click `FlashShowcase.bat`. It
   builds, says how much flash is left, and asks. Press **S** and Enter: it saves what is in the flash now, then writes. The
   green lamp blinks.
2. In the client choose **Serial**, the port the script named, baud rate **115200**, and connect. Six groups stand in the Device
   tree: `board`, `waves`, `grid`, `scope`, `motor`, `types`.
3. Put `waves/Sine`, `Triangle`, `Square` and `Noisy` on the Plot, choose **100 ms** and press **Start**. Four curves grow, ten
   points a second, and above them stands *4 pushed*: the board sends them by itself, nobody asks for each.
4. Show `scope/Frame.Samples` as a picture (the row's menu): 256 numbers, four turns of a 50 Hz signal that is not quite a sine. Then
   `scope/spectrum/Lines.Amplitudes`: why it is none. A tall line of 325 V, and small ones at 3, 5, 7 and 11 times its place.
5. Allow changes, put `motor/Speed` and `motor/Load` on the Plot and run `motor/Start`. The speed climbs to 1500 rpm in three
   seconds; the load passes 100 %, more than its declared range, and falls once the motor runs.

To put the old flash back, drop the saved file on `FlashShowcase.bat`.

## What is in it

| Group | What it shows |
| --- | --- |
| `board` | the first example's thermometer, lamp and blink period, and `Uptime` |
| `waves` | `Sine`, `Triangle`, `Square`, `Sawtooth`, a noisy sine and a random walk; `Period` sets their length |
| `grid` | three phases with voltage, current and angle, the power and the frequency; they drift a little |
| `scope` | `Frame`, five times a second 256 samples with their number and rate; `Signal` and `Harmonics` are what it draws |
| `scope/spectrum` | `Lines`, the frame's 128 lines and how far apart they are, and its `Distortion` |
| `motor` | `Start`, `Stop`, `Trip`, `Reset`; speed, load, temperature; the Service `SpeedWindow` |
| `types` | a bool, integers of each size, a 64-bit one past what a double holds, an array, a matrix, an array of structs, a *nan* |

And two things beside the list: up to 64 values are sent by themselves, and the file `/cfg/settings.csv` holds ten of the settings.

## More to try

**The spectrum.** One line is `Lines.Spacing` wide, 12.5 Hz at first, so line 4 is the 50 Hz of the signal. Change one member of
`scope/Signal`:

| `Form` | Line 4, 50 Hz | Line 12, 150 Hz | Line 20, 250 Hz | `Distortion` |
| --- | --- | --- | --- | --- |
| `Sine`, as it starts | 325 V | 26 V | 16.3 V | 9.9 % |
| `Square`, with all of `Harmonics` at 0 | 414 V | 138 V | 84 V | 48 % |

A square of 325 V has a first line of 325 × 4 / π, and its third is a third of that. Then write 100 to `Frequency`:
the lines stay where they are, and `Lines.Spacing` becomes 25 Hz. The harmonics as they start are 8, 5, 3 and 1 % of
the 3rd, 5th, 7th and 11th.

**The settings as a file.** Open `/cfg/settings.csv`: ten settings as a table. Type `0900.00` over the `1500.00` of `motor/Setpoint`, save,
and write the file to the device: `motor/Setpoint` is 900 at once. Type `4000.00` there and write again: the board refuses the
file, and every setting stays as it was, those that were right too. A number keeps its seven places, for a write cannot change how long
a file is. It says hundredths; where a setting has more digits than that, it keeps them for as long as you leave its line alone. After a
reset everything is back at its first value, and your copy brings all ten back in one go.

**A trip.** Call `Trip` with `Overload` and 3 seconds. Its description has a question in it for the window to ask first, "The motor
stops. It starts again only after a reset."; a client made with SDK 1.7.0 or an older one does not know of it and calls at once. `Start` is refused now, as busy. `Reset` within the 3 seconds changes
nothing; after them the motor is `Stopped` and starts again. `SpeedWindow` with 10 seconds answers with the lowest, the
highest and the mean speed.

**Defaults and refusals.** `motor/Setpoint` declares 0 to 3000 rpm and a default of 1500, `scope/Signal` a range,
a unit and a default for its members. Write 3001 or a frequency of 5 in a way that passes the client's own check, from
a script for example: the device refuses it and keeps what it had.

## Into a device of your own

Each is in [MyDevice.hpp](MyDevice.hpp) or beside it, and works in the `MyDevice.hpp` of the first example in the same way. Flash as
measured there or here, with STM32CubeIDE's GCC 14.3:

| What | Where to look | Flash |
| --- | --- | ---: |
| Values that the board sends by itself | the one line `pushFields = 64`: how many at the most, members and elements too. All the rest is in the loop already | 4,080 |
| A file that may be written | [SettingsFile.hpp](SettingsFile.hpp) and the line `files`. What comes is collected piece after piece, and counts once its last one is there and all of it makes sense | 1,496 |
| Numbers that belong together | `struct Frame`: who reads it gets a rate that belongs to these samples. The unit of `Samples` is said in the struct and takes 12 bytes, on an array of its own 1,100 | |
| A Command that takes values and may refuse, a Service that answers | `Motor::trip()`, `Motor::window()` | |
| A question before a Command that is not meant to slip | `.ask("...")` of `motor/Trip`. [It is no lock](../../../doc/user/Commands.md#ask-before-it-runs): what the board must refuse, its code does | the sentence twice and 7 |
| How many decimals are shown | `.decimals(1)` of `board/ChipTemperature`, and of `Voltage` in the `Phase` struct | about 10, in a struct about 7 once |
| Work in steps | `poll()`: a frame in one pass and its spectrum in the next, so that the port is served in between | |
| A large array beside the object it belongs to, and not in it | `Motor::history_`, `inline static`. The motor begins with a setpoint of 1500, so all of it is kept in flash, and 600 zeros were, too | 2,400 less |
| A sine without the library's | `sine()`: 256 steps and straight lines between them; `std::sin()` would bring 1.7 KB | |

## A bad line

`FlashShowcase.bat -DamageOneIn 100000` builds the same device on a line that damages one byte in 100,000, each way, as a
cable beside a drive does: what it sends is changed before the UART has it, and what it gets before the COBS endpoint does.
`-Baud 9600` takes another rate. It takes 600 bytes of flash more.

With an SDK since 1.7.0 nothing is to be seen of it: the values come, some of them a third of a second late, and
`ConnectionSession::lostAnswers()` counts. Whether that is all true is tried with a device made for it, every value of which
says whose it is, and a program that reads it for an hour: [on a board](../../../tests/lost_answers/README.md#on-a-board).

## Good to know

- **Room.** 59,552 of the 65,536 bytes of flash, so 5,984 are left (STM32CubeIDE's GCC 14.3), and 38,416 of 466,944 bytes of RAM. For
  more than a few things of your own there is [my_device](../my_device/README.md), or take something out here first. The check
  of the images fails once less than 2 KB is left.
- **Up to SDK 1.6.0** this device was called `bench` and had no pushes and no file; `scope/Samples` is `scope/Frame.Samples` now,
  and `scope/spectrum/Lines` a struct.
- The figures of this page are checked on a computer, without a board:
  [tests](../README.md#host-contract-checks).

# A device to try a client with

A NUCLEO-H7S3L8 that has something to show: waves, a scope with its spectrum, a motor that starts,
trips and stops, and one value of every type. Nothing has to be connected to the board. To put values of
your own on the board, begin with the simple example, [my_device](../my_device/README.md); this one is for
looking at a client, or at a program of yours, with a device that moves.

## Build, flash, look

What to install and what the script asks is on [the page of the simple example](../my_device/README.md#once-what-to-install).

1. Plug the board in by its ST-LINK connector and close whatever has its port open.
2. Double-click `FlashBench.bat`. It builds, says how much flash is left, and asks. Press **S** and Enter: it
   saves what is in the flash now, then writes.
3. In the client choose **Serial**, the port it named, baud rate **115200**, and connect.

To put the old flash back, drop the saved file on `FlashBench.bat`.

## What is in it

| Group | What it shows |
| --- | --- |
| `board` | the simple example's thermometer, lamp and blink period, and `Uptime` |
| `waves` | `Sine`, `Triangle`, `Square`, `Sawtooth`, a noisy sine and a random walk; `Period` sets their length |
| `grid` | three phases with voltage, current and angle, the power and the frequency; they drift a little |
| `scope` | `Samples`, a frame of 256 numbers five times a second; `Signal` and `Harmonics` are what it draws |
| `scope/spectrum` | `Lines`, the frame's 128 spectrum lines, and its `Distortion` |
| `motor` | `Start`, `Stop`, `Trip`, `Reset`; speed, load, temperature; the Service `SpeedWindow` |
| `types` | a bool, integers of each size, a 64-bit one past what a double holds, an array, a matrix, an array of structs, a *nan* |

## What to try

**Waves on the Plot.** Put `waves/Sine`, `Triangle`, `Square` and `Noisy` on the Plot. Write 2 to
`waves/Period`: they become five times as fast.

**The spectrum.** Open `scope/Samples` and `scope/spectrum/Lines`. One line is `LineSpacing` wide, 12.5 Hz at
first, so line 4 is the 50 Hz of the signal. Now change one member of `scope/Signal`:

| `Form` | Line 4, 50 Hz | Line 12, 150 Hz | Line 20, 250 Hz | `Distortion` |
| --- | --- | --- | --- | --- |
| `Sine`, as it starts | 325 V | 26 V | 16.3 V | 9.9 % |
| `Square`, with all of `Harmonics` at 0 | 414 V | 138 V | 84 V | 48 % |

A square of 325 V has a first line of 325 × 4 / π, and its third is a third of that. Then write 100 to `Frequency`:
the lines stay where they are, and `LineSpacing` becomes 25 Hz. The harmonics as they start are 8, 5, 3 and 1 % of
the 3rd, 5th, 7th and 11th.

**The motor.** Call `motor/Start`. `State` is `Starting` for three seconds, `Load` passes 100 %, its declared range,
and falls once `State` is `Running`. Call `Trip` with `Overload` and 3 seconds. `Start` is refused now, as busy. `Reset`
within the 3 seconds changes nothing; after them the motor is `Stopped` and starts again. `SpeedWindow` with
10 seconds answers with the lowest, the highest and the mean speed.

**Defaults and refusals.** `motor/Setpoint` declares 0 to 3000 rpm and a default of 1500, `scope/Signal` a range,
a unit and a default for its members. Write 3001 or a frequency of 5 in a way that passes the client's own check, from
a script for example: the device refuses it and keeps what it had.

## A bad line

`FlashBench.bat -DamageOneIn 100000` builds the same device on a line that damages one byte in 100,000, each way, as a
cable beside a drive does: what it sends is changed before the UART has it, and what it gets before the COBS endpoint does.
`-Baud 9600` takes another rate. The device then has a group `line`: `DamagedBytes` counts them, and `TimesRead` how often it
was itself read, so a client that reads something twice without need is found out. It takes 600 bytes of flash more.

With an SDK since 1.7.0 nothing is to be seen of it: the values come, some of them a third of a second late, and
`ConnectionSession::lostAnswers()` counts. `lost_answers --port COM6 --minutes 60`
([the program](../../../tests/lost_answers/README.md#on-a-board)) reads for an hour and holds the two counts together.

## Good to know

- **Room.** 59,802 of the 65,536 bytes of flash, so 5,734 are left (STM32CubeIDE's GCC 14.3). It is nearly full: add
  a thing of your own to [my_device](../my_device/README.md), or take something out here first. The check of the
  images fails once less than 1 KB is left.
- **Nothing is kept.** After a reset every setting is back at its first value.
- The figures of this page are checked on a computer, without a board:
  [tests](../README.md#host-contract-checks).

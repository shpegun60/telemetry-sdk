# Answers that a serial line loses

`ConnectionSession` asks again for what the line lost
([what, and how](../../doc/client/QtConnectionSession.md#an-answer-that-the-serial-line-lost)). This suite loses it:
the real client and a real `DeviceServer` stand at the two ends of a serial port in memory, and the line between them
loses, damages or doubles the frames it is told to ([Line.hpp](Line.hpp)). The device counts what it was made to do, so
"never twice" is its word and not the client's.

```
python tests/lost_answers/run.py --build-dir <empty folder> --cobs-root <cobs> --qt-prefix <Qt>
```

| Part | What it holds |
| --- | --- |
| `field`, `many`, `batch`, `list`, `size`, `piece` | one reading each, of a value or of a file. The request lost, the answer, the probe, the probe's answer; the end of each damaged, so that it runs into the next frame; the answer lost twice; the answer twice. How often the request and the probes went, how often the getter ran, and how long it took. Late and not lost: the getter ran once. A probe of the reading before proves nothing for this one. Lost three times: `Timeout`, and the connection ends. A program's own limit before the first doubt: as it was. 1.5 s late over TCP: no probe |
| `files` | a hundred files of 64 KiB over a line that damages one byte in 100,000, each with another seed, on one connection, compared byte by byte |
| `rates` | the doubt begins later on a slower line |
| `silence` | a device that is off in the middle, with pushes and without, and a getter of 15 s: given up after ten seconds, and said so. With a limit of the program's own the getter ends well, run once, and the silent device is waited for as long |
| `retries` | a program with its own loop on the transport that gives a packet again under the number it had: a write, a Command, a Service, a reading, over serial, behind a lost answer, and over TCP: done once. And 200 writes by `RetryingEncodedBackend`, each line, its answers due when it sends again and some of them lost: no write is done twice |
| `slow` | a getter of two seconds, a hundred times: no reading runs twice |
| `changes` | a write, a Command, a Service, a Batch with a write in it, a piece written to a file, SAVE, each with its answer lost, its request lost, and both: sent once, done once or never, no probe, the outcome unknown |
| `lease` | the write that begins a subscription and the one that renews it, each lost one way and the other: the pushes go on |
| `enduring` | the program for the board, below: twelve seconds over a line in memory that loses one frame in some fifteen, and four on a good one. Then three faults that it has to find: answers asked for again of which the line lost none, a value under its neighbour's name, a byte of a file |

Each of these was seen to fail with its repair taken away.

What a device does with a probe while it works on a request was tried apart, on 1 January 2027: `DeviceServer` of 1.6.0 and
of 1.0.0 over COBS and TCP, the NUCLEO's loop on its real UART driver, the loops of the examples, buffers down to 32 bytes.
The first answer was the same to the byte each time, and the probes were answered behind it or dropped.

## On a board

By hand, never in CI. [A device of its own](board/MyDevice.hpp) for a NUCLEO-H7S3L8 stands behind
[a line that damages its bytes](../../examples/nucleo_h7s3l8/BadLine.hpp), and this program reads it for an hour. In PowerShell:

```powershell
examples\nucleo_h7s3l8\Build.ps1 -CobsRoot <cobs> -OutputDirectory <new folder> `
  -MyDevice -MyDeviceDirectory tests\lost_answers\board -DamageOneIn 100000
# Write <new folder>\build\telemetry-nucleo-h7s3.bin to 0x08000000 with STM32CubeProgrammer, then
lost_answers --port COM3 --baud 115200 --minutes 60
```

`-Baud 9600` and `--baud 9600` for a slow line. What came is held against the device's own word, not against the session's:

| What the device says | What has to be true |
| --- | --- |
| `line/DamagedBytes`, both ways, since it started | no more answers were asked for again than bytes were damaged: each loss has one at least. A program that repeats without need is over it soon, for `line/TimesRead` takes longer than the doubt at each fiftieth reading, and two seconds at each five hundredth |
| `line/TimesRead`, how often it was itself read | no number comes twice, and no more are left out than answers were lost |
| `places/P01` to `P32`: each value is the number of its Field and how often that was read | no value stands under another name, and none is older than the one before. They are read with ReadMany, a Batch and one by one, in another order each time, and twelve of them are pushed where the loop of the example has pushes |
| the description | each time byte for byte the one that the connection began with |

And no connection ends. Each minute it says how it goes, at the end "Good", or what is not as it should be.

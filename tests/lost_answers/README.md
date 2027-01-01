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
| `silence` | a device that is off in the middle, with pushes and without: given up after ten seconds, and said so |
| `slow` | a getter of two seconds, a hundred times: no reading runs twice |
| `changes` | a write, a Command, a Service, a Batch with a write in it, a piece written to a file, SAVE, each with its answer lost, its request lost, and both: sent once, done once or never, no probe, the outcome unknown |
| `lease` | the write that begins a subscription and the one that renews it, each lost one way and the other: the pushes go on |

Each of these was seen to fail with its repair taken away.

What a device does with a probe while it works on a request was tried apart, on 1 January 2027: `DeviceServer` of 1.6.0 and
of 1.0.0 over COBS and TCP, the NUCLEO's loop on its real UART driver, the loops of the examples, buffers down to 32 bytes.
The first answer was the same to the byte each time, and the probes were answered behind it or dropped.

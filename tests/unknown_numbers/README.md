# Numbers that this program does not know

A device says why it does not do something with a number: the status of a file, the router's `dispatch`, what the application answers to
a write, a Command or a Service, and why one of several values is not there. A device made later than the program may give one that
the program has no name for. That request failed, and nothing else did.

```
python tests/unknown_numbers/run.py --build-dir <empty folder> --cobs-root <cobs> --qt-prefix <Qt>
```

The device and its two lines, TCP and a serial port in memory, are those of [lost_answers](../lost_answers/README.md); what leaves the device is changed on
its way to say the number. Seventeen requests, each with 12 and with 255 (no version gives either), over both lines: a piece of a
file written and read, its size, SAVE and the list; a value, a write, a Command and a Service, by the router and by the application;
one of three values read together, and of a push; what is to be pushed; a write in a Batch. A push of a list has two bits for how a
value is, so its number is 3, the only one without a name. Each has to end with its number, in words where there are some,
the connection has to stand 100 ms later, and the next value is read.

## What an older program makes of them

`--sdk <folder>` builds the same program with the sources of another version, and then it only tells. On 2 January 2027, the
number 9 from a device, which is `NoRoom` since 1.8.0:

| | `v1.6.0` and `v1.7.0`, over TCP | over a serial port |
| --- | --- | --- |
| an answer about a file | **the connection ends** | that request fails, its answer cannot be read |
| a write, a Command or a Service, by the application | **the connection ends** | **the connection ends** |
| one of three values, a step of a Batch | none of the three is read | the same |
| one of three values of a push | the push is dropped | the same |

The two versions say the same of every one. What follows for a device: [no room, and not now](../../doc/user/Resources.md#no-room-and-not-now).

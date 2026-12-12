# DeviceServer over UART on the NUCLEO, 2026-12-12

This run used the physical NUCLEO-H7S3L8 board, ST-LINK
`002A001F3033510135393935`, on COM6 at 115200 baud, 8N1.

The firmware is the board's [example](../../../examples/nucleo_h7s3l8/README.md)
since #90. It is a thin `Protocol` around the SDK's `DeviceServer`, fed whole
frames through `receiveFrame()`. It serves the profile that TCP devices serve:
descriptor, `session.bin`, `read-many.bin`, `batch.bin`, then the demo's
`version.bin`. The run used the clean source commit
`77096029c208921483090f2ba81d0fa50411edf6`. The firmware was built with
`Build.ps1 -ReadMany` (CubeIDE GCC 14.3, `-Os`, LTO, 37,824 bytes of code). The
checker was the [UART console checker](../../../examples/read_many_uart/README.md)
on Qt 6.12.0, opening the board through
`SerialTransport::connectToWithEncoded()`.

The guarded [hardware runner](../../../tests/nucleo_h7s3l8/README.md) (`-ReadManyExe`)
did the following, all in one run:
- backed up all 65,544 bytes of internal Flash;
- programmed and verified the test image;
- ran the checker;
- restored the original image;
- compared a separate complete readback.

The backup and the restored readback both have SHA-256
`a5903024dba85fab5121150ca8ad13482f97384aa450aab67413881991fb9456`. This is
the same original image as in the November runs, and it is running again. The
backup, the binaries and the complete receipt stay outside Git.
[qualification.json](qualification.json) records their identities.

## What the run established

**Bootstrap.** The host wrote session 1 to `/telemetry/session.bin` before any
read. After the reconnect it wrote session 2, and the board's `read-many.bin`
carried each session back. FieldRead and ReadMany ran only after the full
transcript and fingerprint validation.

**Batch reads.** One observed exchange per batch size:

| Fields | End-to-end time | Request payload | Reply payload |
| --- | ---: | ---: | ---: |
| 8 | 25 ms | 34 B | 96 B |
| 12 | 34 ms | 50 B | 143 B |
| 16 | 41 ms | 66 B | 190 B |
| 32 | 61 ms | 130 B | 384 B |

Thirty-two individual FieldReads took 542 ms in the same run. 39 Encoded
requests crossed the wire in total. Every value matched both the fixture's exact
wire bits and an individually read baseline. A mixed batch returned two values
and one Unavailable, as the fixture serves them.

**Lifecycle.**
- A timeout before handoff left nothing to recover.
- A timeout after a physical request was recovered.
- Each callback ran once, and the withheld late reply was rejected.
- Nothing was replayed.
- Local TX was released.
- A same-peer reconnect bootstrapped a newer session, and the old binding was
  refused.

These are the same eleven flags that the November run proved for the older
epoch profile, now proved over `DeviceServer` and its session profile.

These are single observations, not averages or worst-case bounds. The run does
not inject a physical unplug, a reset mid-DMA, or sustained DMA/cache load. The
[30-minute load run](../read-many-uart-load-2026-11-02/README.md) remains the
sustained-load record, made on the older profile.

## Offline checks

[report.json](report.json) is the checker's report and
[verification.json](verification.json) is the report verifier's result. Recheck
them without the board:

```sh
python3 -B tests/nucleo_h7s3l8/VerifyReadManyEvidence.py \
  --report doc/evidence/read-many-uart-2026-12-12/report.json --port COM6
```

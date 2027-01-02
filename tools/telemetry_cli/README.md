# telemetry-cli

`telemetry-cli` lists, reads, writes, calls and watches a device from a shell or
a script. It connects over the TCP reference profile through
`Telemetry::qt_connection`, runs one command and disconnects. Values go to
stdout as JSON; `read` and `watch` can write CSV instead.

```sh
telemetry-cli --tcp 192.168.1.20:5000 list
telemetry-cli --tcp 192.168.1.20:5000 read device/Setpoint device/Config.Gain
telemetry-cli --tcp 192.168.1.20:5000 --allow-changes write device/Setpoint=42 device/Config.Operating=Run
telemetry-cli --tcp 192.168.1.20:5000 --allow-changes call control/Scale low=1 high=4
telemetry-cli --tcp 192.168.1.20:5000 --csv watch measure/Voltage --interval 100 --count 0 > voltage.csv
```

## Commands

| Command | What it does |
| --- | --- |
| `list` | Every Field, Command and Service: `path`, `kind`, `type`, and `access` (`rw` or `r`) for a Field or `response` for a Service. |
| `read PATH...` | Each value as JSON, keyed by its path. `.member` and `[i]` after a Field read part of it. |
| `write PATH=VALUE...` | Writes each value and reads it back; a member is written through its Field. A value that the device holds already is not sent: a line on stderr says so, and it is no failure. Needs `--allow-changes`. |
| `call PATH [NAME=VALUE...]` | Runs a Command (`executed`, or `accepted` when the device took it on without finishing) or calls a Service (its `response`). The request's values are set by name, `limits.high=5` for a member. Needs `--allow-changes`. |
| `watch PATH...` | Reads the values every `--interval` ms (1000), `--count` times (10; 0 until stopped): one JSON line a turn, `{"time_ms": ..., "values": {...}}`, or with `--csv` a header and a row a turn. |

Paths are the descriptor's `group/.../Field`, then `.member` and `[i]`. A value
is typed as the Watchlist takes it: a number in decimal or in hex as its bits
at its width (`0xFF` is -1 for an s8, `0x3F800000` is 1 for an f32), a bool as
`true`, `false`, `1` or `0`, an enum by its name or its code.

## JSON

A number is a JSON number while a double holds it exactly; a 64-bit integer past
2^53 is its digits as a string, so nothing is rounded. A float's NaN and
infinities are `"nan"`, `"inf"` and `"-inf"`. An enum is its name, or its code
when the descriptor has no name for it. A struct is an object and an array an
array. An object's keys - a struct's members, `read`'s paths - come in
alphabetical order. In CSV a struct or an array is its compact JSON, quoted;
`read --csv` keeps the paths in the order given.

## Exit codes and errors

A failure is one line on stderr, `telemetry-cli: ...`, and an exit code:

| Code | Meaning |
| --- | --- |
| 0 | Done. |
| 1 | The device or the request refused it: an unknown path, a read-only Field, a value the device does not take, no answer in time. Of a write or a call the line says "was not written" only where that is certain; "it may have been done" means that it is not, so read the device before you send it again. A Command or a Service that ran and failed there "failed on the device". |
| 2 | The command line is wrong, or a write or call lacks `--allow-changes`. |
| 3 | No connection: the device did not answer, offers its files only, or its descriptor is not available. |

`--timeout` (10000 ms) bounds each request and the connection.

## Build

Over an installed SDK with the `qt_connection` component and Qt 6.12 Core and
Network:

```sh
cmake -S tools/telemetry_cli -B /tmp/telemetry-cli -DCMAKE_PREFIX_PATH="/path/to/telemetry-install;/path/to/Qt/6.12.0/gcc_64"
cmake --build /tmp/telemetry-cli
```

[tests/telemetry_cli](../../tests/telemetry_cli/README.md) builds it against a
relocated installation and checks every command against a real device served
over TCP. A Python package is planned later (S7-A).

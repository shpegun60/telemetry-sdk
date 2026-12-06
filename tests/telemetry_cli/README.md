# telemetry-cli checks

`run.py` installs and relocates the `qt_connection` and `tcp_server`
components, builds [telemetry-cli](../../tools/telemetry_cli/README.md) and
[Peer.cpp](Peer.cpp) as ordinary installed consumers, starts the device on an
ephemeral localhost port and runs every command against it:

- `list` with kinds, types and access;
- `read` of whole Fields, a u64 past 2^53 as its digits, an enum by name, a
  member and an element, and the CSV form;
- the refusals and their exit codes: no `--allow-changes`, an unknown path or
  member, a read-only Field, text that is no value, a value the device refuses;
- `write` of a scalar, an enum by name and an element in hex, each read back, and
  read again by a later run;
- `call` of a void Command, a Command with arguments and a Service's response;
- `watch` as JSON lines and as CSV;
- a missing address, an unknown command and no device (exit 3).

The tool and the device are console programs; no window opens.

```powershell
python -B tests/telemetry_cli/run.py --build-dir C:/temp/telemetry-cli-check `
  --qt-prefix C:/Qt/6.12.0/mingw_64 `
  --cxx C:/Qt/Tools/mingw1510_64/bin/g++.exe `
  --cmake C:/Qt/Tools/CMake_64/bin/cmake.exe `
  --ninja C:/Qt/Tools/Ninja/ninja.exe
```

Use a fresh external directory; nothing is deleted or overwritten.
`summary.json` records source hashes before and after, the exact commands, log
hashes and the check count; `transcript.json` every run of the tool with its
output.

@AGENTS.md

# Repository guidance

This is the standalone `shpegun60/telemetry-sdk` repository, checked out inside
the power analyzer workspace. Its changes do not update analyzer firmware
automatically. The public API is one C++20 `telemetry` library; `ts` may be
an application alias. See [README.md](README.md), [API](lib/telemetry/README.md)
and [migration guide](doc/StructuredTelemetryV3MigrationGuide.md).

- `lib/telemetry`: native Fields/Commands/Services, reflection/type registry,
  canonical LE codec, bounded encoded Model dispatch and slots.
- `lib/resource`: independent flat filesystem and generic packet protocol;
  the CMake component `resource_adapter` selects Descriptor/Values; the
  independent `rpc_server` selects RpcMailbox (`rpc_client` is the outgoing side).
  Each pulls in the Telemetry and Resource dependencies it needs.
- `examples/structured_protocol`: optional transport-owned Bind/Exchange.
- `examples`: SDK usage and device-integration examples; the standalone desktop
  application lives in `telemetry-qt-client`. `web/telemetry.js` is the v3 JS codec.
- `lib/delegate`, `lib/boost_pfr`, `lib/magic_enum`: pinned vendor trees.
  Preserve original tracked bytes and licenses.

Generate objects/logs under an explicit ignored `build/...` directory.
On Windows put the selected Qt MinGW bin first in PATH; resolve installed
kit/compiler paths rather than treating a recorded version path as current.
Run from the repository root:

```sh
python tests/core/ids_and_slots/run.py --build-dir build/checks
python tests/resources/run.py --build-dir build/resource-core
python tests/core/endpoints/run.py --build-dir build/endpoints
python tests/core/qualification/run.py --build-dir build/qualification
python tests/structured_client/run.py --node node --build-dir build/client
```

For sanitizers use Linux Clang18 `--cxx clang++-18 --sanitize`. For ARM use
the actual CubeIDE compiler with `--arm --cxx <arm-none-eabi-g++>`. ARM
compile/link/objdump/size and individual `.su` frames are offline evidence,
not MCU execution. The [test index](tests/README.md) and CI workflow define
the maintained host/sanitizer/null-check/ARM/Qt matrix. C++17, old Scalar,
old JSON/v2 providers and no_json configurations are retired. qmake support ended on 2026-12-20: a project without CMake uses the list CMake generates ([doc](doc/ManualIntegration.md)).

Negative tests must fail for their intended diagnostic. Keep nonempty header
coverage, exact runtime counts, codegen/literal/relocation comparisons,
wire goldens, retained-symbol controls and source/provenance checks.
Native known-target codegen and runtime cycles are different evidence.

For a hardware run follow [the H7S contract](tests/core/mcu/h7s/README.md).
Only the root coordinator accesses the explicitly selected adapter/COM port.
Build and bound every image before access; back up/restore the complete
internal Flash and verify a fresh readback. No implicit device selection.
Preserve historical receipts without changing their measured source identity.
Current receipts must match their captured inputs; CI success must refer to
the exact published SHA.

Names, callable/owner lvalues, slots and views borrow external lifetimes;
nonmoving tables and LIFO Workspace leases retain their documented contracts.
Application synchronization, validation and transport state remain external.
The descriptor format is v3.1, the only version: every decoder refuses a
v3.0 descriptor (minor 0) and nothing converts one, and `TELEMETRY_TYPE_NAMES
0` still emits v3.1, without names. The structural type model adds one label
to the shape: an optional, unique type name on an enum or struct. The
descriptor's attribute area carries the declared value limits: Range, Unit,
Default and Step, tags 0x01-0x04. A Field declares them with `.range()`,
`.unit()`, `.defaultValue()` and `.step()`; the members of a struct, and so
the arguments of a Command or Service, with `TypeReflection<T>::limits`. They
are advice to a client and the device's setter still decides; only
`setting<low, high>` both declares the range and refuses what is outside it.
Any other tag enters only through its own reviewed contract. The format is in
`doc/WireV3.md`, the use in `doc/user/ValueLimits.md`.

Retired review transcripts, Scalar probes and superseded implementation plans
are archived outside this checkout; current contracts are in `doc/Architecture.md`
and `doc/WireV3.md`. See `doc/RepositoryMaintenance.md` for the verified manifest.
The exploratory `tests/review-2026-09-26` tree was archived externally on
2026-10-04 after full inventory and per-file hash verification; see
`doc/RepositoryMaintenance.md`. Preserve that archive and original reports;
do not recreate the retired probes as active tests without a current contract.
Never clear ignored build/evidence directories merely because they are ignored.

The API is frozen at 1.0.0 (`doc/ReleaseNotes.md`). `api/listing.txt` is its listing:
regenerate it with `python tools/api_listing/check.py --write` after a header, `.d.ts` or
`Status` change. Adding lines is allowed; removing or changing a listed line needs a
higher major `VERSION` and a `doc/ReleaseNotes.md` change in the same pull request, and CI
fails otherwise. Wire formats keep their own versions.
What is so new that nobody has worked with it may stay unfrozen: its comment says "May still
change.", and a pattern in `api/unfrozen.txt` covers its lines. What is frozen cannot be put
there later. The rules are in `api/README.md`.

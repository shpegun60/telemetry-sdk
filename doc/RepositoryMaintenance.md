<a id="структура-репозиторію-та-локальні-artifacts"></a>

# Repository structure and local artifacts

The current user guide is in [doc/user](user/README.md), the complete runnable
examples in [examples/user_guide](../examples/user_guide/README.md). Every
library has a short README of its own; the tests have [one index](../tests/README.md).
Reviews and transcripts keep their original revision-specific claims.

<a id="прибирання-2026-10-04"></a>

## Cleanup of 2026-10-04

`build/` was moved out of the checkout into a local archive:

```text
C:/Users/admin/Documents/telemetry-artifacts/2026-10-04-cleanup-98b945f/
  generated-builds/
  retired-id-ranges/
  retired-qmake-targets/
  manifest.json
  README.md
```

The archive holds 99,712 ordinary files, 14,749,061,496 bytes (13.74 GiB).
The SHA-256 of 14,584 selected source/config/receipt files was verified before and after
the move. This is a cleanup of the working tree; it **did not free** the space taken by
the archive. Four directory link nodes inside the candidate builds were detached;
their targets are kept, and the original paths/targets are recorded in the manifest.

The four unconnected `archive/id_ranges` fixtures belonged to the old model:
they were moved to `retired-id-ranges` and are available in the Git history. Python caches
and empty folders, including the old `resource/structured` and
`resource/telemetry/detail`, were deleted. Tracked hardware receipts, vendor
sources/licenses, review transcripts and `.qtcreator` settings were kept.
The uncommitted edit of `app/demo/DemoCatalog.h` and the 92 files of
`tests/review-2026-09-26` were verified by hashes and left unchanged.

[Current image equivalence](../tests/resources/evidence/README.md) documents the
check of the archived images through an explicit `--path-map`. The old receipts were not
rewritten and not turned into a claim about a new hardware run.

<a id="фінальний-прохід"></a>

## The final pass

Separately, 14 old `tests/telemetry_*check.pro` files were removed: all of them referred to
already deleted legacy `.cpp` files and were not used by the current runners. Before
deletion the files were copied to `retired-qmake-targets`, compared byte by byte
and their SHA-256 recorded in its own `manifest.json`. The active qmake projects of
`tests/structured/` were kept.

The final pass also checked the separate inclusion of all 50 public headers
and 132 local links in the main guide and README. Fixed: a UTF-8 identifier
in the reflection probe, the privacy of the internal `FileEntry` data and the classification of
`const` catalogs in explicitly given `Model`/`Descriptor`. The ARM32 layout of the descriptor
stayed 16 bytes with alignment 4 and offsets 0/8/12; the layout checks
are kept inside a friend class. In that pass the JS runner checked the full report
`3057 checks / 0 failures / cppInterop=true`, including the types and the uniqueness of
fields. New checks of the report are not added to the number of interoperability checks.
After the audit of 2026-10-11 the current strict report has
`8889 checks / 0 failures / cppInterop=true`; float representation and
bounded descriptor/Values input corpora were added. The current contract and the exact arithmetic of
the checks are described in the [client README](../tests/structured_client/README.md).

Further generated outputs of this pass are kept outside the checkout.
The rebuild of the twelve historical H7S images is an offline compile/link check
of their firmware bytes. It does not mean a new run on a board and does not change the
original hardware receipts. A full CI is needed on the SHA of the follow-up commit:
the earlier CI `418a3fa` stopped the release/ARM structured checks because of an encoding
error in the reflection probe.

<a id="завершення-незакомічених-матеріалів"></a>

## Closing the uncommitted materials

After a separate review of all 92 files of `tests/review-2026-09-26` they were moved
to an external archive:

```text
C:/Users/admin/Documents/telemetry-artifacts/2026-10-04-remaining-review-a199bd9/
  review-2026-09-26/
  original-DemoCatalog.h
  manifest.json
```

These are historical repros for Scalar/C++17/the old JSON API and local comparison
scripts with dependencies on old extracted trees and specific tool paths.
92 files, 315,793 bytes were kept; the SHA-256 of every file was verified before and after
copying. The original uncommitted version of `DemoCatalog.h` was also kept.
The old texts and results were not rewritten as evidence of the current library.

Three reviewers compared the corresponding scenarios with the active ID, slot, lifetime,
null-check, weak-target and resource checks. No new confirmed defect and no
necessary unique regression test was established in these materials.
The archive stays local; these files are not connected to the current CI.

The useful part of the demo, a read-only Field with a nested structure, was completed
in `app/demo/DemoCatalog.h`: readable names, an explicit `std::int32_t` and 32 canonical
wire bytes. The Qt smoke checks the native/encoded values, the read-only status and the
display of the nested members. The UI rows are checked by ID; adding a field
must not break the check of the exact U64/S64 text through old row numbers.

<a id="наступні-збірки"></a>

## Next builds

- Pass the test runner a separate output folder through `--build-dir` / `--output`.
  It may be outside the checkout. The current results of this pass are
  in `C:/Users/admin/Documents/telemetry-validation/20261004-final`.
- After the cleanup, Qt Creator must run qmake again for its build
  directory; the compilation database and the generated UI headers will be restored.
  The global editor settings and unsaved source buffers were not changed.
- Do not delete an ignored directory only because Git ignores it: it
  may hold the only hardware artifacts, flash backups or helper scripts.
  First an inventory, then saving the evidence that is needed.
- Treat directory links as links; a recursive cleanup must not enter
  their targets. Source, licenses, fixtures and historical reviews are not build
  outputs.

## Retired experiments (2026-12-20)

The experiments made before ReadMany was chosen, and two superseded roadmaps,
left the checkout (AC-1h decisions 2 and 8). Their measured results are kept in
[ReadManyEvidence.md](client/ReadManyEvidence.md); everything else is in Git history
(SDK `1443176`) and in a local archive:

```text
C:/Users/admin/Documents/telemetry-artifacts/2026-12-20-ac1h-experiments-1443176/
  originals/                  21 verified source copies, 201,707 bytes
  manifest.json               paths, bytes and SHA-256
```

Retired: `examples/read_many_mapping`, `tests/read_many_mapping`,
`doc/ReadManyMapping.md`, `examples/read_comparison`, `tests/read_comparison`,
`doc/ReadComparison.md`, `doc/ReadMany.md` (its limits table moved into
[ReadManyEncoded.md](client/ReadManyEncoded.md#workload-and-limits)),
`doc/SdkUxRoadmap.md` and `doc/HostApiRoadmap.md`. Their CI steps were removed.
One file stays: the 32-value data model of the comparison is the fixture of
`tests/read_many` and now lives there as `tests/read_many/DataModel.hpp`.
The local archive is not part of a distribution.

## Documentation and source style refresh (2026-10-04)

The current manual is organized by endpoint family, tables/catalogs, Model,
codec/Workspace, resource files, Descriptor/Values, transport and COBS. The
current implementation and wire contracts live in `Architecture.md` and
`WireV3.md`; obsolete implementation drafts are not the user manual.

Superseded plans, the 2026-09-25 review/transcripts and retired Scalar probes
were archived outside the checkout at:

```text
C:/Users/admin/Documents/telemetry-artifacts/2026-10-04-documentation-refresh-a516440/
  originals/                  143 verified source copies
  moved-originals/            142 retired tracked originals
  manifest.json               source paths, bytes and SHA-256
  retired-capture/             retired Scalar log helper + separate manifest
```

The migration guide's original is one of the 143 copies; its active path now
contains the current migration guide. Every moved original was verified
against its copied SHA-256. Original receipts and measured-source snapshots
retain their bytes and source identity. Git history also retains the removed
tracked material. The external archive is local, not part of a distribution.

The style refresh adds file-purpose and class/public-method summaries,
consistent formatting, and dual include guards/`#pragma once` to authored
headers. Original vendor sources and sealed measurement inputs are excluded.
The source-style checker and `.clang-format` make these conventions explicit.
The production serializer algorithm remains unchanged; actual little/big
endian execution compares complete wire files. COBS is an optional example
integration, not a new dependency of telemetry or resource core.

Current host/compiler/codegen checks qualify the refreshed source. Historical
board receipts qualify their recorded source snapshots; changing comments or
include guards does not make them fresh measurements of this commit.

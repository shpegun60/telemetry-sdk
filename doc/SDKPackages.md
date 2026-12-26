# Installed SDK packages

The SDK version is `1.4.0`, and its API is frozen since `1.0.0` (see [Release notes](ReleaseNotes.md#100-the-api-frozen)). C++ modules, the private ESM package and
the offline Python generator can be installed independently. These are local
package workflows; no npm/PyPI release or repository rename is implied.

SDK `1.4.0`, structural metadata format `1`, Descriptor wire `3.1` and Encoded
wire `1` are separate version domains. Changing package metadata does not change
the wire protocol. The metadata's `descriptorWireVersion` is `[3, 1]`, the one minor
the decoders read; `tests/sdk_packages` holds it equal to them.

## Compatibility policy (1.0.0)

Source compatibility is frozen: the installed headers of the 38 components outside
`detail/`, the CMake package `Telemetry` with its component and target names, the ESM
exports and their `.d.ts`, and the numbers of `Status` and `ValueStatus`. Every library
is header-only or static, so no ABI is promised. `api/` lists the surface; a line
removed or changed needs a major version and a release note. Wire formats keep their
own versions. See [Release notes](ReleaseNotes.md#100-the-api-frozen).

## C++ modules

Select the modules needed by the application and install into an external prefix:

```sh
cmake -S /path/to/telemetry-sdk -B /external/sdk-build -G Ninja \
  '-DTELEMETRY_COMPONENTS=client;encoded_backend' \
  -DCMAKE_INSTALL_PREFIX=/external/sdk-prefix
cmake --build /external/sdk-build --target install
```

The consumer uses only the installed prefix:

```cmake
find_package(Telemetry 1.0.0 CONFIG REQUIRED COMPONENTS
    client encoded_backend)
target_link_libraries(my_app PRIVATE Telemetry::client Telemetry::encoded_backend)
```

Pass `-DCMAKE_PREFIX_PATH=/external/sdk-prefix` when configuring the consumer.
The components, what each brings and the old names of those folded into others are
in the one table in [Independent modules](Modules.md#components).
Include paths, `Telemetry::` targets and C++ namespaces retain their existing
names. Package selection (`SameMajorVersion`) accepts an installed package of the same
major version that is not older than the requested one. For example, an installed
`1.1.7` accepts a request for `1.0.0` and for `1.1.0`, but refuses `1.1.8`, `1.2.0`,
`2.0.0` and `0.9.0`. Use `find_package(Telemetry 1.4.0 EXACT CONFIG REQUIRED ...)` when
the application requires that exact package version. A major version is the only
one that may remove or change what the API lists (see the policy below). The prefix can be relocated.
An installation containing only interface/header modules is architecture
independent. A prefix containing compiled libraries retains the architecture
check, so build it with the intended target toolchain.

`SDKMetadata.json` under the installed data directory records the package and
wire versions. A controlled packager may set `TELEMETRY_SOURCE_REVISION` to a
40-digit Git revision. The default is empty; that optional string does not by
itself certify a clean source tree or a successful qualification run.

## Headless JavaScript and TypeScript

Create a local tarball, then install it into the application:

```sh
npm pack /path/to/telemetry-sdk --pack-destination /external/packages
cd /path/to/my-app
npm install --offline --ignore-scripts --no-audit --no-fund \
  /external/packages/telemetry-sdk-0.1.0.tgz
```

The package is private and has no third-party runtime dependencies. Its public
entrypoints contain the canonical SDK implementation and matching declarations:

```ts
import {DeviceClient, EncodedBackend, Batch} from 'telemetry-sdk';
import {parseDescriptor} from 'telemetry-sdk/runtime';
import {DynamicClient} from 'telemetry-sdk/dynamic';
import {connectStatic, connectDynamic, demoWebSocket} from 'telemetry-sdk';
```

`telemetry-sdk/client` retains the low-level client exports. The optional
[connection Session](client/ConnectionSession.md) coordinates bootstrap, admission and
local cleanup over the same FIFO, with `telemetry-sdk/session` and
`telemetry-sdk/transports/websocket` as explicit subpaths.
The runtime modules need no Qt or `document`/UI framework. They use standard
JavaScript APIs such as Promise, AbortController and BigInt. Existing source-tree
imports remain supported; new applications need not copy SDK files into their UI.

The [typed Batch](../tests/client_batch_web/README.md) and
[runtime client](../tests/client_dynamic_web/README.md) consumers demonstrate the
two client styles. Use a separate backend instance for each independently owned
client/session. One client owns its FIFO.

## Offline Python generator

Install a locally built wheel into an application environment:

```sh
python3 -m venv /external/codegen-env
/external/codegen-env/bin/python -m pip install --no-index \
  /external/packages/telemetry_codegen_core-0.1.0-py3-none-any.whl
/external/codegen-env/bin/telemetry-codegen generate descriptor.bin \
  --targets cpp,js,ts --client-runtime --structural-metadata \
  --output /external/generated-sdk
```

On Windows, use the environment's `Scripts/python.exe` and
`Scripts/telemetry-codegen.exe`. `python -m tools.telemetry_codegen` remains a
compatible module invocation, including from the installed environment.

A C++ installation with `qt_connection` has the generator too, with the client's files and pyserial, under
`share/telemetry/tools`: `python <prefix>/share/telemetry/tools/telemetry_codegen generate ...`. It needs no environment of its
own. [`telemetry_device_types()`](user/DeviceTypes.md) runs that one.

The headless distribution is `telemetry-codegen-core`. It owns the sole
`telemetry-codegen` command and `tools.telemetry_codegen` modules. The generator
defaults to `cpp,ts,js`. `--client-runtime` includes the same
canonical client source/distribution assets packaged in the wheel; an SDK
checkout is not required at generation time. Missing installed assets produce
an error before output publication. `--structural-metadata` is opt-in and leaves
the normal generated files unchanged. `--check` verifies existing owned output
without rewriting it. See [code generation](codegen/CodeGenerator.md) for output ownership.

The QML target, the browser starter and the optional `telemetry-ux-codegen`
extension that emitted them left with the Static GUI (the client's ROADMAP B5),
and with them the module-free `telemetry-codegen` distribution that pinned core
and UX together. Install `telemetry-codegen-core`:

```sh
/external/codegen-env/bin/python -m pip install --no-index \
  --find-links /external/packages telemetry-codegen-core==0.1.0
```

An environment holding the older monolithic or full `telemetry-codegen` package
uninstalls it **before** installing core: they own the same module paths and
command, and uninstalling the old owner afterwards could remove core's files.

Maintainers build wheels from an external prepared source copy so setuptools
build output does not enter the SDK checkout. The
[package qualification runner](../tests/sdk_packages/README.md) builds through
a source archive and then tests installed consumers with that source unavailable.

## Qualification boundary

The maintained package suite checks relocated CMake consumption, same-minor patch
selection, explicit `EXACT` requests and incompatible-version refusal, a
packed/installed ESM consumer and strict TypeScript imports,
and a core wheel-installed CLI with canonical runtime resources; it refuses the
QML target before publishing anything. The package suite performs no
registry publication, hardware access or physical transport qualification.

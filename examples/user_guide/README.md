<a id="повні-приклади-посібника"></a>

# Complete guide programs

The programs use the current C++20 API without Qt, a network or a device. They
contain ready declarations and check the results of the calls.

Start with [OrdinaryClass.cpp](OrdinaryClass.cpp): a class that knows nothing of
telemetry and the binding beside it. Then [QuickStart.cpp](QuickStart.cpp): a Field,
a Command and a Service in one group `ts::group("device", ...)`, named handles (`config.read()`,
`reset.call()`) and a member path `ts::read<model, "device/Config.voltage">()`.
A model made of several branch files is shown by [group_tree](../group_tree/README.md).
Native, Encoded, Ergonomics and FlatNative also build a `Model{...}` from groups:
typed access goes through paths and handles, and the runtime-ID calls (`readAs`,
`visit`, `callRaw`) go through `model.fields()`, `model.commands()` and
`model.services()` with an ID from `idOf<model, "path">()` or `handle.id`.

| Program | What it shows | Compiled sources |
| --- | --- | --- |
| [NativeOnly.cpp](NativeOnly.cpp) | One local Field/Command/Service, static/runtime native calls, checked conversions and exact signatures; without a Model/Workspace | Header-only; no compiled sources |
| [OrdinaryClass.cpp](OrdinaryClass.cpp) | The first program of the front page: a class left as it is, its setter returning nothing and nothing said of `noexcept`; on a PC with `TELEMETRY_REQUIRE_NOEXCEPT 0` in `telemetry_config.hpp` | Header-only; no compiled sources |
| [QuickStart.cpp](QuickStart.cpp) | The minimal Model of one group from the front page: named handles and a member path | `StructuredAbi.cpp`, `Adapter.cpp` |
| [Native.cpp](Native.cpp) | Field/Command/Service; types, all slots, owning/borrowed outputs, typed and erased traversal | `StructuredAbi.cpp`, `Adapter.cpp` |
| [Resources.cpp](Resources.cpp) | A flat filesystem, a lazy FileView, a custom R/W provider, a piecewise LIST/STAT/READ/WRITE | `Protocol.cpp` |
| [Encoded.cpp](Encoded.cpp) | Your own complete-frame adapter without files, business validation, large/borrowed responses | `StructuredAbi.cpp`, `Adapter.cpp` |
| [Ergonomics.cpp](Ergonomics.cpp) | Runtime native callRaw, a borrowed Field, the reasons for refusals and flat/While traversal | `StructuredAbi.cpp` |
| [FlatNative.cpp](FlatNative.cpp) | A Command call and a Service call<Reply>/callBorrowed with one result/status; owning, borrowed, void | `StructuredAbi.cpp` |
| [ResourceClient.cpp](ResourceClient.cpp) | Checked resource request builders and borrowed reply parsers | `Protocol.cpp` |
| [Codec.cpp](Codec.cpp) | A nested DTO and `std::array`; an existing object, an RAII Workspace result and a low-level Lease decode | Header-only; no compiled sources |
| [YourOwnParts.cpp](YourOwnParts.cpp) | Only the parts you want beside your own code: the codec in your own frame, a Service as your own endpoint, settings through telemetry beside a hand-made stream, your transport calling the encoded dispatch ([Using only what you need](../../doc/user/UsingOnlyWhatYouNeed.md)) | `StructuredAbi.cpp`, `Adapter.cpp` |

```sh
python tests/docs/run.py --cxx g++ --build-dir /tmp/telemetry-doc-examples
```

The command runs from the repository root. Give the installed compiler through
`--cxx`; on Windows it may be the full path to the Qt MinGW `g++.exe`.
The examples do not disable assertions. For ARM `--arm` builds them without running on
a device; this is a compiler/linker check, not a hardware measurement.

`Encoded.cpp` uses a simple **application** envelope to show the
link between operation/ID/payload and the library adapter. This envelope does not declare
a new wire protocol of the library. UART/TCP framing, timeouts, retries and
synchronization stay in the application's transport.

Start with the [API Map](../../doc/user/APIOverview.md) to choose the program you need.
Read [Native API](../../doc/user/NativeApi.md) and
[Transport and Resources](../../doc/user/TransportAndResources.md) in parallel
with these programs. The commands and the CI integration are described in the
[documentation checks](../../tests/docs/README.md).
Standalone encoding/decoding without a Model or endpoint declarations is described in
[Codec and Workspace](../../doc/user/CodecAndWorkspace.md).

The next step after the single-file programs is
[device integration](../device_integration/README.md). It spreads the business
class, the metadata/facade and the receive loop over different files and shows the receipt of
split/coalesced frames for telemetry and files. It is also checked by the docs runner.

# Maintained host tools

The [Telemetry code generator](../doc/CodeGenerator.md) runs directly from the
repository root with Python 3.10 or newer:

```sh
python3 -m tools.telemetry_codegen inspect descriptor.bin
python3 -m tools.telemetry_codegen generate descriptor.bin --targets cpp,ts,js --output /tmp/device-sdk
python3 -m tools.telemetry_codegen generate descriptor.bin --targets cpp,ts,js --output /tmp/device-sdk --check
```

It requires no third-party Python package. Fetching is optional and separate
from offline generation. Generated outputs and build artifacts belong outside
the source tree. See [qualification](../tests/codegen/README.md).

The optional `--targets qml` emits a Qt 6 QML module over the unchanged C++ SDK.
It includes `cpp` automatically and supports application Encoded transports and
the existing `RpcClient`; see [QML API](../doc/GeneratedQmlApi.md) and its
[runnable example](https://github.com/shpegun60/telemetry-ux/blob/a336b8c2984d5adf235b0791b545a37d3da3cc8b/examples/codegen_qml/README.md).

With the matching UX extension installed, `--targets js --structural-metadata
--ux-starter web` additionally emits a thin browser page importing the shared UX
view. See [installed SDK and UX packages](../doc/SDKPackages.md) for setup and
ownership. The host supplies its existing client and chosen transport.

[telemetry-cli](telemetry_cli/README.md) lists, reads, writes, calls and watches a
device over the TCP reference profile from a shell or a script, JSON on stdout
(CSV for `read` and `watch`), over an installed `qt_connection` component.

[Source style](source_style/check.py) verifies maintained source comments,
guards and pinned clang-format output; [documentation navigation](documentation_navigation/check.py)
validates local Markdown links and heading anchors. They operate on the Git
inventory, including new untracked authored files.

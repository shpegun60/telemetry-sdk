# Maintained host tools

The [Telemetry code generator](../doc/codegen/CodeGenerator.md) runs directly from the
repository root with Python 3.10 or newer:

```sh
python3 -m tools.telemetry_codegen inspect descriptor.bin
python3 -m tools.telemetry_codegen generate descriptor.bin --targets cpp,ts,js --output /tmp/device-sdk
python3 -m tools.telemetry_codegen generate descriptor.bin --targets cpp,ts,js --output /tmp/device-sdk --check
```

It requires no Python package to be installed. Fetching is optional and separate
from offline generation; a device on a serial port is read with [pyserial](pyserial/README.md), which comes with
the repository as one checked file. Generated outputs and build artifacts belong outside
the source tree. See [qualification](../tests/codegen/README.md).

The targets are `cpp`, `ts` and `js`. The Qt/QML target and the UX starters left
with the Static GUI (the client's ROADMAP B5); see
[installed SDK packages](../doc/SDKPackages.md) for setup.

[Create client code](../doc/codegen/CreateClientCode.md) is a window over the generator, started by
`CreateClientCode.bat` in the repository's folder; [how it is built](create_client_code/README.md).

[telemetry-cli](telemetry_cli/README.md) lists, reads, writes, calls and watches a
device over the TCP reference profile from a shell or a script, JSON on stdout
(CSV for `read` and `watch`), over an installed `qt_connection` component.

[Source style](source_style/check.py) verifies maintained source comments,
guards and pinned clang-format output; [documentation navigation](documentation_navigation/check.py)
validates local Markdown links and heading anchors. They operate on the Git
inventory, including new untracked authored files.

[Neutral names](neutral_names/check.py) refuses a tracked file, by its content or
its name, that holds one of the names in the environment variable
`NEUTRAL_NAMES`, one per line. With `--commits origin/main..HEAD` it reads those
commits instead: the people and addresses they are signed with, their messages,
and every file they brought with its name, also one that a later commit took away or renamed. In CI
the names come from a repository secret of the same name, and
[one workflow](../.github/workflows/names.yml) does both for this repository and
for those that call it. A find is printed as a file and a line number, never the
name; without the variable, as in a pull request from a fork, the check says that
it was skipped and passes. `--self-test` runs it with invented names.

# pyserial, as it is published

[pyserial 3.5](https://pypi.org/project/pyserial/3.5/), the unchanged wheel from PyPI, so that a device on a serial
port can be read without installing anything. Python loads it straight from the file.
[The generator](../telemetry_codegen) checks its SHA-256 each time before it does; nothing else in the SDK uses it.

| | |
|---|---|
| File | `pyserial-3.5-py2.py3-none-any.whl`, 90,585 bytes |
| SHA-256 | `c4451db6ba391ca6ca299fb3ec7bae67a5c55dde170964c7a14ceefec02f2cf0` |
| Licence | BSD-3-Clause, [LICENSE.txt](LICENSE.txt) from the source package of the same version |

For another version replace the file and this table, and the name and the sum in
[streams.py](../telemetry_codegen/streams.py).

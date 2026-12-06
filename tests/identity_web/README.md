# The identity file in the web client

`run.py` runs [Check.mjs](Check.mjs) under Node over
[web/telemetry.js](../../web/telemetry.js): `decodeIdentity` reads the bytes in
[tests/device_files/IdentityGolden.hpp](../device_files/IdentityGolden.hpp) - the
bytes the C++ writer is checked to make there - to the same id, name, model and
firmware; skips a later version's fifth text; and refuses an empty file, a short
one, another magic, version or flags, a size that does not match, fewer than four
texts, an id with a character a folder name cannot hold, a name with a control
character or bytes that are not UTF-8, and a text that runs past the file, each
in the C++ reader's words (`identity::describe`) with its refusal's name.

```sh
python3 -B tests/identity_web/run.py --node node
```

Node alone; nothing is built and nothing is written.

# Shared serial profile

Author: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.

[`Profile.hpp`](Profile.hpp) selects the existing bounded COBS/CRC16 framing
and absolute baud-aware budget shared by the Qt UART transport, NUCLEO firmware
and host checks. There is one profile implementation and no Qt dependency here.

[`CobsFramer.hpp`](CobsFramer.hpp) frames packets by it for a host, and
[`LineFramer.hpp`](LineFramer.hpp) adds one rule: the files are listed from the
start once a connection. A firmware with an SDK before 1.1.0 takes such a list for
the next host and drops the session it has.

These implementation headers require the external COBS checkout and are not part
of the installed Qt public headers. Applications using the installed transport
query its limits through `SerialTransport`, without including COBS. See
[Qt transport](../../../doc/client/QtTransport.md).
